//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZmHash.hh>
#include <zof/ZfCf.hh>
#include <zof/ZfCLI.hh>
#include <zof/ZfStruct.hh>
#include <zof/ZfTOML.hh>
#include <zof/ZfTuple.hh>
#include <zof/ZfTree.hh>
#include <zof/ZfYAML.hh>

using namespace ZuTestUtil;

using TestText = ZtString<ZtStringHeapID<"ZfConfigTest.Text">>;
template <typename T> using TestArray = ZtArray<T, ZtArrayHeapID<"ZfConfigTest.Array">>;

struct Config {
  enum { Max = 8 };
  unsigned	value = 4;
  unsigned	spin = 0;
  TestText	role{"server"};
};

ZfStruct(, Config,
  (value, (Mutable, CLI::Long<"value">, (Range<0U, Config::Max>)),	UInt32),
  (spin, (Mutable, CLI::Long<"spin">),					UInt32),
  (role, (Mutable, CLI::Long<"role">),					String));

struct ConfigMap : ZmHeap<ConfigMap>, ZmHashKV<TestText, Config> {
  friend inline ZuStringT<"ZfTest.ConfigMap"> ZmHeapID(ConfigMap *);
  inline static unsigned released = 0;
  ~ConfigMap() { released = count_(); }
};

inline ZfCf::AsMap<ZfFieldTC::UDT> ZfCf_Fmt(ConfigMap *);
inline ZfTOML::AsMap<ZfFieldTC::UDT> ZfTOML_Fmt(ConfigMap *);
inline ZfYAML::AsMap<ZfFieldTC::UDT> ZfYAML_Fmt(ConfigMap *);

struct Endpoint {
  int port = 0;
  using Props = ZfProps<ZuFieldProp::TOML::Inline>;
  friend Props ZfStruct_Props(Endpoint *);
};
ZfStruct(, (Endpoint, TOML), (port, (Ctor<0>), Int32));

struct Endpoints { Endpoint primary, backup; };
ZfStruct(, (Endpoints, TOML),
  (primary, (Ctor<0>),				UDT),
  (backup, (Ctor<1>, TOML::InlineTable<false>),	UDT));

struct InlineEndpoints { Endpoints endpoints; };
ZfStruct(, (InlineEndpoints, TOML),
  (endpoints, (Ctor<0>, TOML::Inline),	UDT));

struct EndpointArrays {
  TestArray<Endpoint> list, tables;
};
ZfStruct(, (EndpointArrays, TOML),
  (list, (Ctor<0>),				UDTVec),
  (tables, (Ctor<1>, TOML::InlineTable<false>),	UDTVec));

struct EndpointChoice { ZfTOML::Union<Endpoint, Endpoints> endpoint; };
ZfStruct(, (EndpointChoice, TOML), (endpoint, (Ctor<0>), UDT));

struct Defaults {
  int32_t		port = 8000;
  bool			enabled = true;
  TestText		name = "local";
  TestArray<int32_t>	values;
};

ZfStruct(, (Defaults, JSON, Cf, YAML, TOML),
  (port, (Opt, Deflt<8000>),		Int32),
  (enabled, (Opt, Deflt<true>),		Bool),
  (name, (Opt, Deflt<"local"_z>),	String),
  (values, (Opt),			Int32Vec));

static void optionalDefaults()
{
  ZuTestScope(optionalDefaults);
  Defaults row;
  auto schema = ZfSchema<Defaults>::instance();
  TestText native, typed, json, cf, yaml, toml;
  schema->print(native, &row);
  ZfStructPrint::print<ZtFmt::Default>(typed, row);
  ZuCheck(native == "{}" && typed == native, log_(native));
  ZfJSON::save(json, row);
  ZuCheck(json == "{}", log_(json));
  row.port = 0;
  ZfCf::save(cf, row);
  ZfYAML::save(yaml, row);
  ZfTOML::save(toml, row);
  ZuCheck(cf == "{\"port\":0}", log_(cf));
  ZuCheck(yaml == "port: 0", log_(yaml));
  ZuCheck(toml == "port = 0\n", log_(toml));

  row.port = ZuCmp<int32_t>::null();
  row.enabled = false;
  row.name.null();
  row.values.push(7);
  json.null();
  ZfJSON::save(json, row);
  ZuCheck(json == R"({"port":null,"enabled":false,"name":"","values":[7]})", log_(json));
  auto parsed = ZfJSON::scan(json);
  ZuCheck(parsed.p<1>());
  auto restored = ZfJSON::handler<Defaults>((*parsed.p<1>())[0]).ctor();
  ZuCheck(ZuNull(restored.port) && !restored.enabled && !restored.name);
}

static void inlineTables()
{
  ZuTestScope(inlineTables);
  const Endpoints endpoints{{8000}, {8001}};
  TestText out;
  ZfTOML::save(out, endpoints.primary);
  ZuCheck(out == "port = 8000\n");

  out.null();
  ZfTOML::save(out, endpoints);
  ZuCheck(out == "primary = {port = 8000}\n[backup]\nport = 8001\n");
  auto tree = ZfTOML::scan("primary = {port = 8000}\n[backup]\nport = 8001\n");
  auto value = ZfTOML::handler<Endpoints>(tree.p<1>()).ctor();
  ZuCheck(value.primary.port == 8000 && value.backup.port == 8001);

  out.null();
  ZfTOML::save(out, InlineEndpoints{endpoints});
  ZuCheck(out == "endpoints = {primary = {port = 8000}, backup = {port = 8001}}\n");
  tree = ZfTOML::scan(out);
  auto nested = ZfTOML::handler<InlineEndpoints>(tree.p<1>()).ctor();
  ZuCheck(nested.endpoints.primary.port == 8000 &&
    nested.endpoints.backup.port == 8001);

  EndpointArrays arrays;
  arrays.list.push(Endpoint{8000});
  arrays.tables.push(Endpoint{8001});
  out.null();
  ZfTOML::save(out, arrays);
  ZuCheck(out == "list = [{port = 8000}]\n[[tables]]\nport = 8001\n");
  tree = ZfTOML::scan(out);
  auto round = ZfTOML::handler<EndpointArrays>(tree.p<1>()).ctor();
  ZuCheck(round.list.length() == 1 && round.list[0].port == 8000);
  ZuCheck(round.tables.length() == 1 && round.tables[0].port == 8001);

  auto factoryResult = ZfMkFactory<EndpointArrays, ZuFacet::TOML>();
  ZuCheck(!factoryResult.type());
  auto &factory = factoryResult.p<0>();
  factory.finish();
  auto tuple = ZfLocal(&factory);
  TestText native, restored;
  ZfSchema<EndpointArrays, ZuFacet::TOML>::instance()->print(native, &round);
  ZuCheck(factory.scan(tuple.ptr(), native) == int(native.length()));
  factory.print(restored, tuple.ptr());
  ZuCheck(restored == native, log_(restored));

  EndpointChoice choice;
  choice.endpoint = endpoints.primary;
  out.null();
  ZfTOML::save(out, choice.endpoint);
  ZuCheck(out == "port = 8000\n");
  out.null();
  ZfTOML::save(out, choice);
  ZuCheck(out == "endpoint = {port = 8000}\n");
}

static void paths(const ZfTree::AnyNode *root)
{
  ZuTestScope(paths);
  using Node = ZfTree::AnyNode;
  auto items = root->data<Node::Object>()[1].p<1>().ptr();
  auto item = items->data<Node::Array>()[1].ptr();
  auto port = item->data<Node::Object>()[1].p<1>().ptr();
  ZuCheck(!root->parent && root->index == 0);
  ZuCheck(items->parent == root && items->index == 1);
  ZuCheck(item->parent == items && item->index == 1);
  ZuCheck(port->parent == item && port->index == 1);
  TestText path;
  port->path(path);
  ZuCheck(path == "items[1].port");
}

template <typename Scan, typename Handler>
static void config(Scan scan, Handler handler, ZuCSpan valid, ZuCSpan invalid)
{
  ZuTestScope(config);
  auto parsed = scan(valid);
  Config value;
  value.spin = 17;
  handler(parsed.template p<1>().ptr()).update(value);
  ZuCheck(value.value == Config::Max);
  ZuCheck(value.spin == 17);
  ZuCheck(value.role == "server");

  auto bad = scan(invalid);
  bool rejected = false;
  try {
    handler(bad.template p<1>().ptr()).update(value);
  } catch (const ZeException &e) {
    rejected = true;
  }
  ZuCheck(rejected);
  ZuCheck(value.value == Config::Max);
}

template <typename Scan, typename Handler>
static void mapAlloc(Scan scan, Handler handler, ZuCSpan invalid)
{
  ZuTestScope(mapAlloc);
  auto parsed = scan(invalid);
  ConfigMap::released = 0;
  bool rejected = false;
  try {
    delete handler(parsed.template p<1>().ptr()).alloc();
  } catch (const ZeException &) {
    rejected = true;
  }
  ZuCheck(rejected);
  ZuCHECK(ConfigMap::released == 1, "failed allocation destroys the partially loaded map");
}

static void cli()
{
  ZuTestScope(cli);
  ZfCLI::OutArgv args;
  args.argv.push("config");
  args.argv.push("--value");
  args.argv.push("8");
  args.finish();
  Config value;
  ZuCheck(ZfCLI::load<ZuFacet::Core>(value, args.argv) == 1);
  ZuCheck(value.value == Config::Max);
  ZuCheck(value.spin == 0 && value.role == "server");
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(optionalDefaults);
  ZuTestCall(inlineTables);
  ZuTestCall(paths, ZfCf::scan("id: 1, items: [{}, {id: 2, port: 80}]").p<1>());
  ZuTestCall(paths, ZfTOML::scan("id = 1\n[[items]]\n[[items]]\nid = 2\nport = 80\n").p<1>());
  ZuTestCall(paths, ZfYAML::scan("id: 1\nitems:\n  - {}\n  - {id: 2, port: 80}\n").p<1>());
  ZuTestCall(config,
    [](ZuCSpan s) { return ZfCf::scan(s); },
    [](auto node) { return ZfCf::handler<Config, ZuFacet::Core>(node); },
    "value: 8", "value: 9");
  ZuTestCall(config,
    [](ZuCSpan s) { return ZfTOML::scan(s); },
    [](auto node) { return ZfTOML::handler<Config, ZuFacet::Core>(node); },
    "value = 8\n", "value = 9\n");
  ZuTestCall(config,
    [](ZuCSpan s) { return ZfYAML::scan(s); },
    [](auto node) { return ZfYAML::handler<Config, ZuFacet::Core>(node); },
    "value: 8\n", "value: 9\n");
  ZuTestCall(mapAlloc,
    [](ZuCSpan s) { return ZfCf::scan(s); },
    [](auto node) { return ZfCf::handler<ConfigMap, ZuFacet::Core>(node); },
    "one: {value: 8}, two: {value: 9}");
  ZuTestCall(mapAlloc,
    [](ZuCSpan s) { return ZfTOML::scan(s); },
    [](auto node) { return ZfTOML::handler<ConfigMap, ZuFacet::Core>(node); },
    "one = {value = 8}\ntwo = {value = 9}\n");
  ZuTestCall(mapAlloc,
    [](ZuCSpan s) { return ZfYAML::scan(s); },
    [](auto node) { return ZfYAML::handler<ConfigMap, ZuFacet::Core>(node); },
    "one: {value: 8}\ntwo: {value: 9}\n");
  ZuTestCall(cli);
}
