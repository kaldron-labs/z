//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>

#include <zof/ZmPlatform.hh>

#include <zof/ZvYAML.hh>

#include <zof/ZiLog.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"

#ifndef _WIN32
#include <sys/stat.h>
#endif

using namespace ZuTestUtil;

struct FileYAML {
  ZtString<>	value;
  int		number = 0;
};

ZfStruct(, (FileYAML, YAML),
  (value,	(Ctor<0>),	String),
  (number,	(Ctor<1>),	Int32));

struct FileQuoted : public ZtString<> {
  FileQuoted() = default;
  FileQuoted(ZuCSpan text) : ZtString<>{text} { }
  using Props = ZfProps<ZuFieldProp::YAML::DoubleQuoted>;
  friend Props ZfStruct_Props(FileQuoted *);
  friend ZfYAML::AsString ZfYAML_Fmt(FileQuoted *);
};
struct FileQuotes { FileQuoted primary, backup; };
ZfStruct(, (FileQuotes, YAML),
  (primary, (Ctor<0>),			UDT),
  (backup, (Ctor<1>, YAML::SingleQuoted),	UDT));

static Zi::Path testDir;

static Zi::Path path(ZuCSpan name)
{
  return ZiFile::append(testDir, Zi::Path{name});
}

static void write(const Zi::Path &path, ZuCSpan data)
{
  ZiFile file;
  if (file.open(path, ZiFile::Write | ZiFile::GC) != Zi::OK) {
    log_("open failed: ", ZeString{path}, ": ", file.error());
    ZiLog::stop();
    Zm::exit(1);
  }
  if (file.write(data.data(), data.length()) != Zi::OK) {
    log_("write failed: ", ZeString{path}, ": ", file.error());
    ZiLog::stop();
    Zm::exit(1);
  }
}

static const ZfYAML::AnyNode *field(
    const ZfYAML::AnyNode *node, ZuCSpan id)
{
  if (!node || !node->has<ZfYAML::AnyNode::Object>()) return nullptr;
  const auto &fields = node->data<ZfYAML::AnyNode::Object>();
  for (unsigned i = fields.length(); i; ) {
    const auto &entry = fields[--i];
    if (entry.p<0>() == id) return entry.p<1>();
  }
  return nullptr;
}

static ZuCSpan string(const ZfYAML::AnyNode *node)
{
  if (!node || !node->has<ZfYAML::AnyNode::String>()) return {};
  return node->data<ZfYAML::AnyNode::String>();
}

static ZtString<> exception(auto &&fn)
{
  try {
    fn();
  } catch (const ZeException &e) {
    ZtString<> text;
    text << e;
    return text;
  }
  return {};
}

static void files()
{
  ZuTestScope(files);
  auto rootPath = path("root.yaml");
  write(rootPath,
    "value: mapped\n"
    "nested:\n"
    "  items: [one, two]\n");
  auto result = ZvYAML::load(rootPath);
  ZuCheck(result.p<0>() == ZiStat{rootPath}.size());
  auto root = ZuMv(result.p<1>());
  ZuCheck(string(field(root, "value")) == "mapped");
  ZuCheck(string(field(field(root, "nested"), "items")
    ->data<ZfYAML::AnyNode::Array>()[1].ptr()) == "two");

#ifndef _WIN32
  ZuCheck(::chmod(rootPath, 0444) == 0);
  result = ZvYAML::load(rootPath);
  ZuCheck(string(field(result.p<1>(), "value")) == "mapped");
  ::chmod(rootPath, 0644);
#endif
  ZiFile::remove(rootPath);
}

static void transforms()
{
  ZuTestScope(transforms);
  auto rootPath = path("schema.yaml");
  write(rootPath,
    "components:\n"
    "  schemas:\n"
    "    Base: {type: object, required: [id]}\n"
    "schema:\n"
    "  allOf:\n"
    "    - {type: object, required: [id]}\n"
    "    - {properties: {id: {type: string}}}\n");
  auto result = ZvYAML::load(rootPath);
  auto root = ZfYAML::flatten(ZuMv(result.p<1>()));
  ZuCheck(string(field(field(root, "schema"), "type")) == "object");
  ZuCheck(string(field(field(root, "schema"), "required")
    ->data<ZfYAML::AnyNode::Array>()[0].ptr()) == "id");
  auto id = field(field(field(root, "schema"), "properties"), "id");
  ZuCheck(string(field(id, "type")) == "string");
  ZeString nodePath;
  id->path(nodePath);
  ZuCheck(nodePath == "schema.properties.id");
  ZiFile::remove(rootPath);
}

static void emptyErrorsSave()
{
  ZuTestScope(emptyErrorsSave);
  auto emptyPath = path("empty.yaml");
  write(emptyPath, {});
  auto result = ZvYAML::load(emptyPath);
  ZuCheck(result.p<0>() == 0);
  ZuCheck(result.p<1>()->has<ZfYAML::AnyNode::Object>());

  auto missingPath = path("missing.yaml");
  auto message = exception([missingPath] { ZvYAML::load(missingPath); });
  ZuCheck(message.find("open(") >= 0);
  ZuCheck(message.find("missing.yaml") >= 0);

  auto badPath = path("bad.yaml");
  write(badPath, "ok: yes\nbad: [1,, 2]\n");
  message = exception([badPath] { ZvYAML::load(badPath); });
  ZuCheck(message.find("bad.yaml\":2:9 syntax error at offset 16") >= 0);

  auto bigPath = path("big.yaml");
  {
    ZiFile file;
    ZuCheck(file.open(bigPath, ZiFile::Write | ZiFile::GC) == Zi::OK);
    ZuCheck(file.truncate(1<<20) == Zi::OK);
  }
  message = exception([bigPath] { ZvYAML::load(bigPath); });
  ZuCheck(message.find("file too big") >= 0);

  FileYAML saved;
  saved.value = "file stream";
  saved.number = 42;
  auto savePath = path("saved.yaml");
  ZvYAML::save(savePath, saved);
  result = ZvYAML::load(savePath);
  auto loaded = ZfYAML::handler<FileYAML>(result.p<1>()).ctor();
  ZuCheck(loaded.value == saved.value);
  ZuCheck(loaded.number == saved.number);

  auto updPath = path("updated.yaml");
  auto delPath = path("deleted.yaml");
  ZvYAML::saveUpd(updPath, saved);
  ZvYAML::saveDel(delPath, saved);
  ZuCheck(ZiStat{updPath}.exists());
  ZuCheck(ZiStat{delPath}.exists());

  auto badSave = ZiFile::append(path("missing"), "saved.yaml");
  message = exception([badSave, &saved] { ZvYAML::save(badSave, saved); });
  ZuCheck(message.find("open(") >= 0);

  ZiFile::remove(delPath);
  ZiFile::remove(updPath);
  ZiFile::remove(savePath);
  ZiFile::remove(bigPath);
  ZiFile::remove(badPath);
  ZiFile::remove(emptyPath);
}

static void fileTypeProps()
{
  ZuTestScope(fileTypeProps);
  auto savePath = path("type-props.yaml");
  ZvYAML::save(savePath,
    FileQuotes{FileQuoted{"it's quoted"}, FileQuoted{"it's quoted"}});
  {
    constexpr char Expected[] = "primary: \"it's quoted\"\nbackup: 'it''s quoted'";
    char bytes[sizeof(Expected) - 1]{};
    ZiFile file;
    ZuCheck(file.open(savePath, ZiFile::ReadOnly | ZiFile::GC) == Zi::OK);
    ZuCheck(file.size() == sizeof(bytes));
    ZuCheck(file.read(bytes, sizeof(bytes)) == int(sizeof(bytes)));
    ZuCheck((ZuCSpan{bytes, sizeof(bytes)} == Expected));
  }
  auto tree = ZvYAML::load(savePath);
  auto loaded = ZfYAML::handler<FileQuotes>(tree.p<1>()).ctor();
  ZuCheck(loaded.primary == "it's quoted" && loaded.backup == loaded.primary);
  ZiFile::remove(savePath);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZiTest::init("ZvYAMLTest");
  ZuTestMain();
  ZiTestDir fixture;
  bool ready = fixture.init("ZvYAMLTest-fixtures") == Zi::OK;
  ZuCheck(ready);
  if (!ready) return 1;
  testDir = fixture.path();

  ZuTestCall(files);
  ZuTestCall(fileTypeProps);
  ZuTestCall(transforms);
  ZuTestCall(emptyErrorsSave);
  ZuCheck(fixture.close() == Zi::OK);
}
