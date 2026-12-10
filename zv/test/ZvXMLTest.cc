//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>

#include <zof/ZfXML.hh>
#include <zof/ZiFile.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"

using namespace ZuTestUtil;

static constexpr auto SyntaxNS = "urn:zof:test:schema"_z;
static constexpr auto FormatNS = "urn:zof:test:formats"_z;

struct SchemaField {
  ZuCSpan	name;
  ZuCSpan	type;
  ZuCSpan	format;
  ZuCSpan	presence;
  ZuCSpan	valueRef;
  unsigned	id = 0;

  friend ZfXML::AsTag<"field"> ZfXML_Fmt(SchemaField *);
};
ZfStruct(, (SchemaField, XML),
  (id,		(Mutable, XML::Attr<"id">),			UInt32),
  (name,	(Mutable, XML::Attr<"name">),			String),
  (type,	(Mutable, XML::Attr<"type">),			String),
  (format,	(Mutable, (XML::Attr<"format", FormatNS>), XML::Opt),	String),
  (presence,	(Mutable, XML::Attr<"presence">, XML::Opt),	String),
  (valueRef,	(Mutable, XML::Attr<"valueRef">, XML::Opt),	String));

struct SchemaFields : public ZtArray<SchemaField> {
  friend ZfXML::AsArray<"fields"> ZfXML_Fmt(SchemaFields *);
};
struct SchemaGroup {
  ZuCSpan	name;
  ZuCSpan	dimensionType;
  SchemaFields	fields;
  unsigned	id = 0;

  friend ZfXML::AsTag<"group"> ZfXML_Fmt(SchemaGroup *);
};
ZfStruct(, (SchemaGroup, XML),
  (id,		(Mutable, XML::Attr<"id">),			UInt32),
  (name,	(Mutable, XML::Attr<"name">),			String),
  (dimensionType,
    (Mutable, XML::Attr<"dimensionType">, XML::Opt),		String),
  (fields,	(Mutable, XML::Text),				UDT));

struct SchemaData {
  ZuCSpan	name;
  ZuCSpan	type;
  unsigned	id = 0;

  friend ZfXML::AsTag<"data"> ZfXML_Fmt(SchemaData *);
};
ZfStruct(, (SchemaData, XML),
  (id,		(Mutable, XML::Attr<"id">),	UInt32),
  (name,	(Mutable, XML::Attr<"name">),	String),
  (type,	(Mutable, XML::Attr<"type">),	String));

using SchemaDecl = ZfXML::Union<SchemaField, SchemaGroup, SchemaData>;
struct SchemaDecls : public ZtArray<SchemaDecl> {
  friend ZfXML::AsArray<"declarations"> ZfXML_Fmt(SchemaDecls *);
};

struct SchemaMessage {
  ZuCSpan	name;
  SchemaDecls	declarations;
  unsigned	id = 0;

  friend ZfXML::AsTag<"message", SyntaxNS> ZfXML_Fmt(SchemaMessage *);
};
ZfStruct(, (SchemaMessage, XML),
  (id,		(Mutable, XML::Attr<"id">),	UInt32),
  (name,	(Mutable, XML::Attr<"name">),	String),
  (declarations, (Mutable, XML::Text),		UDT));

struct SchemaMessages : public ZtArray<SchemaMessage> {
  friend ZfXML::AsArray<"messages"> ZfXML_Fmt(SchemaMessages *);
};
struct SchemaSchema {
  ZuCSpan	package;
  SchemaMessages	messages;
  unsigned	id = 0;
  unsigned	version = 0;

  friend ZfXML::AsTag<"messageSchema", SyntaxNS> ZfXML_Fmt(SchemaSchema *);
};
ZfStruct(, (SchemaSchema, XML),
  (id,		(Mutable, XML::Attr<"id">),	UInt32),
  (version,	(Mutable, XML::Attr<"version">),	UInt32),
  (package,	(Mutable, XML::Attr<"package">),	String),
  (messages,	(Mutable, XML::Text),		UDT));

struct FileSink {
  ZiFile	&file;
  int	status = Zi::OK;

  FileSink &operator <<(ZuCSpan span) {
    if (status == Zi::OK) status = file.write(span.data(), span.length());
    return *this;
  }
};

static bool read(const Zi::Path &path, ZtString<> &input)
{
  ZiFile file{path, ZiFile::ReadOnly | ZiFile::GC};
  if (!file) return false;
  auto size = file.size();
  if (size <= 0 || uint64_t(size) > INT_MAX) return false;
  input.length(unsigned(size));
  return file.read(input.data(), input.length()) == size;
}

static bool load(ZtString<> &input, SchemaSchema &schema)
{
  auto parsed = ZfXML::scan(ZuSpan<char>{input.data(), input.length()});
  if (parsed.p<0>() != input.length() || !parsed.p<1>()) return false;
  auto h = ZfXML::handler<SchemaSchema>(parsed.p<1>().ptr());
  return h && h.load(schema);
}

static void verifyObservations(const SchemaSchema &schema)
{
  ZuTestScopeRT(observations);
  ZuCheckRT(schema.package == "test_observatory" && schema.id == 27 && schema.version == 3);
  ZuCheckRT(schema.messages.length() == 4, return);
  const auto &message = schema.messages[0];
  ZuCheckRT(message.name == "Observations" && message.id == 11);
  const auto &decls = message.declarations;
  ZuCheckRT(decls.length() == 6, return);

  const ZuCSpan names[] = {"observation", "captureTime", "station", "scale"};
  const ZuCSpan types[] = {"observationId", "clockTicks", "sensorId", "scale"};
  for (unsigned i = 0; i < 4; ++i) {
    ZuCheckRT(decls[i].has<SchemaField>(), return);
    const auto &field = decls[i].data<SchemaField>();
    ZuCheckRT(field.id == i + 1 && field.name == names[i]);
    ZuCheckRT(field.type == types[i]);
  }

  ZuCheckRT(decls[4].has<SchemaGroup>(), return);
  const auto &group = decls[4].data<SchemaGroup>();
  ZuCheckRT(group.id == 7 && group.name == "samples" && group.dimensionType == "count8");
  ZuCheckRT(group.fields.length() == 5, return);
  const ZuCSpan fieldNames[] = {"sensor", "temperature", "pressure", "quality", "validated"};
  const ZuCSpan fieldTypes[] = {"sensorId", "reading", "reading", "quality", "quality"};
  for (unsigned i = 0; i < 5; ++i) {
    const auto &field = group.fields[i];
    ZuCheckRT(field.id == i + 1 && field.name == fieldNames[i] && field.type == fieldTypes[i]);
  }
  ZuCheckRT(group.fields[1].format == "celsius");
  ZuCheckRT(group.fields[2].format == "hectopascals");
  ZuCheckRT(group.fields[4].presence == "constant" &&
    group.fields[4].valueRef == "quality.Validated");

  ZuCheckRT(decls[5].has<SchemaData>(), return);
  const auto &data = decls[5].data<SchemaData>();
  ZuCheckRT(data.id == 12 && data.name == "comment" && data.type == "shortText");
}

static void prefixes(ZtString<> &input)
{
  // Use same-width replacements to leave the surrounding source spelling intact.
  for (unsigned i = 0, n = input.length(); i + 3 < n; ++i) {
    auto part = ZuCSpan{input.data() + i, 4};
    if (part == "doc:" || part == "doc=") input.data()[i] = 'a';
    if (part == "fmt:" || part == "fmt=") input.data()[i] = 'b';
  }
}

static void fixture()
{
  ZuTestScope(fixture);
  ZtString<> input;
  const Zi::Path source{Zv_XML_TEST_SRCDIR "/schema-fixture.xml"};
  ZuCheck(read(source, input), return);
  auto alternate = input;
  prefixes(alternate);

  SchemaSchema schema;
  ZuCheck(load(input, schema), return);
  ZuTestCall(verifyObservations, schema);
  ZuCheck(schema.messages.length(), return);
  const auto addr = reinterpret_cast<uintptr_t>(schema.messages[0].name.data());
  const auto start = reinterpret_cast<uintptr_t>(input.data());
  ZuCheck(addr >= start && addr - start < input.length());

  SchemaSchema renamed;
  ZuCheck(load(alternate, renamed), return);
  ZuTestCall(verifyObservations, renamed);

  ZtString<> output;
  ZfXML::save(output, schema);
  ZtString<> alternateOutput;
  ZfXML::save(alternateOutput, renamed);
  ZuCheck(alternateOutput == output);
  ZiTestDir fixture;
  bool ready = fixture.init("ZvXMLTest") == Zi::OK;
  ZuCheck(ready);
  if (!ready) return;
  auto path = ZiFile::append(fixture.path(), "roundtrip.xml");
  {
    ZiFile file{path, ZiFile::Write | ZiFile::GC};
    ZuCheck(bool(file), return);
    FileSink sink{file};
    ZfXML::save(sink, schema);
    ZuCheck(sink.status == Zi::OK, return);
  }

  ZtString<> reloaded;
  ZuCheck(read(path, reloaded), return);
  ZuCheck(reloaded == output);
  SchemaSchema copy;
  ZuCheck(load(reloaded, copy), return);
  ZuTestCall(verifyObservations, copy);

  ZtString<> savedAgain;
  ZfXML::save(savedAgain, copy);
  ZuCheck(savedAgain == output);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZiTest::init("ZvXMLTest");

  ZuTestMain();
  ZuTestCall(fixture);
}
