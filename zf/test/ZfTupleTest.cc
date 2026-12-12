//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>

#include <zof/ZmVHeap.hh>
#include <zof/ZtcHeap.hh>

#include <zof/ZtEnum.hh>
#include <zof/ZtString.hh>

#include <zof/ZfTuple.hh>

using namespace ZuTestUtil;

ZuStructFacet(Summary);

namespace TupleTest {

using namespace ZfFieldTC;

struct Row {
  int32_t	id;
  uint64_t	count;
  ZtString<>	name;
};

ZfStruct(, Row,
  ((id, Rd),	(Keys<0>),	Int32),
  (count,,			UInt64),
  (name,,			String));
ZfStructRender(, Row, Summary, name, id);

static void typed()
{
  ZuTestScope(typed);
  using Tuple = ZfTuple<Row, ZuFacet::Summary>;
  auto core = ZfSchema<Row>::instance();
  auto summary = ZfSchema<Row, ZuFacet::Summary>::instance();
  ZuCheck(core->fields.length() == 3 && core->lookup("name") == 2);
  ZuCheck(summary->fields.length() == 2 && summary->lookup("count") == -1);
  ZuCheck(summary->lookup("name") == 0 && summary->lookup("id") == 1);
  ZuCheck(summary->keyFields[0][0]->id == "id");

  Row row{17, 23, "source"};
  auto fields = summary->fields;
  fields[1]->set.set<Int32>(&row, 1, 31);
  ZuCheck(row.id == 17);
  Tuple tuple{fields[0]->get.get<String>(&row, 0), fields[1]->get.get<Int32>(&row, 1)};
  row.name = "changed";
  auto schema = ZfSchema<Tuple>::instance();
  ZuCheck(tuple.schema == schema);
  ZuCheck(schema->fields.length() == 2 && schema->lookup("id") == 1);
  ZuCheck(schema->fields[0]->get.get<String>(&tuple, 0) == "source");
  ZuCheck(tuple.p<1>() == 17);

  Tuple copy{tuple};
  schema->fields[0]->set.set<String>(&tuple, 0, "original");
  schema->fields[1]->set.set<Int32>(&tuple, 1, 42);
  ZuCheck(tuple.p<1>() == 42);
  ZuCheck(copy.schema == schema && copy.p<1>() == 17);
  ZuCheck(schema->fields[0]->get.get<String>(&copy, 0) == "source");
  Tuple moved{ZuMv(copy)};
  ZuCheck(moved.schema == schema && moved.p<1>() == 17);
  ZuCheck(schema->fields[0]->get.get<String>(&moved, 0) == "source");

  auto allocated = static_cast<Tuple *>(schema->alloc());
  *allocated = tuple;
  ZuCheck(allocated->p<1>() == 42);
  *allocated = ZuMv(moved);
  ZtString<> text;
  schema->print(text, allocated, ZtVFmt{});
  ZuCheck(text == "{name:\"source\",id:17}");
  schema->free(allocated);
}

using SummaryTuple = ZfTuple<Row, ZuFacet::Summary>;

struct Envelope {
  bool		enabled;
  SummaryTuple	summary;
};

ZfStruct(, Envelope,
  (enabled,,	Bool),
  (summary,,	UDT));

static void typedNested()
{
  ZuTestScope(typedNested);
  ZfTuple<Envelope> tuple{true, SummaryTuple{"initial", 17}};
  auto field = tuple.schema->fields[1];
  auto &summary = tuple.p<1>();
  ZuCheck(field->get.get<UDT>(&tuple, 1) == &summary);
  ZuCheck(summary.schema == ZfSchema<SummaryTuple>::instance());
  ZuCheck(summary.p<1>() == 17);

  SummaryTuple src{"replacement", 42};
  field->set.set<UDT>(&tuple, 1, &src);
  src.p<0>() = "changed";
  src.p<1>() = 99;
  ZuCheck(tuple.p<0>());
  ZuCheck(summary.p<0>() == "replacement");
  ZuCheck(summary.p<1>() == 42);
}

static void scalars()
{
  ZuTestScopeRT(scalars);
  ZfTupleSchema schema;
  for (unsigned i = 0; i < UDT; ++i)
    schema.addField(schema.addType(i), ZfFieldTC::name(i));
  schema.finish();
  ZuCheckRT(schema.fields.length() == UDT);
  auto row = static_cast<ZfAnyTuple *>(schema.alloc());
  auto check = [&schema, row]<unsigned Code>(Type<Code> value) {
    auto field = schema.fields[Code];
    ZuCheckRT(field->type->code == Code, log_(field->id));
    ZuCheckRT(!(reinterpret_cast<uintptr_t>(schema.ptr(row, Code)) % alignof(VType<Code>)),
      log_(field->id));
    field->set.set<Code>(row, Code, value);
    auto stored = field->get.get<Code>(row, Code);
    if constexpr (Code == CString) {
      ZuCheckRT(stored != value && ZuCSpan{stored} == value);
    } else {
      ZuCheckRT(stored == value, log_(field->id));
    }
  };
  char text[] = "alpha";
  uint8_t bytes[] = {0, 42, 255};
  check.operator ()<CString>(text);
  check.operator ()<String>(text);
  check.operator ()<Bytes>(ZuBSpan{bytes, sizeof(bytes)});
  check.operator ()<Bool>(true);
  check.operator ()<Int8>(-101);
  check.operator ()<UInt8>(241);
  check.operator ()<Int16>(-30000);
  check.operator ()<UInt16>(60000);
  check.operator ()<Int32>(-2000000000);
  check.operator ()<UInt32>(4000000000U);
  check.operator ()<Int64>(-(int64_t(1)<<59));
  check.operator ()<UInt64>((uint64_t(1)<<63) + 1);
  check.operator ()<Int128>(-(int128_t(1)<<100) + 7);
  check.operator ()<UInt128>((uint128_t(1)<<127) + 9);
  check.operator ()<Float>(-3.125);
  check.operator ()<Fixed>(ZuFixed{"13.25"});
  check.operator ()<Decimal>(ZuDecimal{"-27.125"});
  ZuTime time{1710000000, 123456789};
  check.operator ()<Time>(time);
  check.operator ()<DateTime>(ZuDateTime{time});

  text[0] = 'X';
  bytes[1] = 0;
  ZuCheckRT(ZuCSpan{schema.fields[CString]->get.get<CString>(row, CString)} == "alpha");
  ZuCheckRT(schema.fields[String]->get.get<String>(row, String) == "alpha");
  ZuCheckRT(schema.fields[Bytes]->get.get<Bytes>(row, Bytes)[1] == 42);
  schema.free(row);
}

ZtEnumNS(, Side, int8_t, Buy, Sell);
namespace Access {
  ZtFlags(, Access, uint8_t, Read, Write, Admin);
}
ZtEnumImplNS(Side);
ZtEnumImplNS(Access);

static void maps()
{
  ZuTestScope(maps);
  ZfTupleSchema schema;
  schema.addField(schema.addEnum(Int32, ZfVFieldEnum_<Side::Map>{}), "side");
  schema.addField(schema.addFlags(UInt64, ZfVFieldFlags_<Access::Map>{}), "access");
  schema.finish();
  auto side = schema.fields[0];
  auto access = schema.fields[1];
  ZuCheck(side->props & ZfVFieldProp::Enum());
  ZuCheck(access->props & ZfVFieldProp::Flags());
  ZtVFmt fmt;
  fmt.flagsDelim = "+";
  auto row = schema.alloc();
  side->set.scan<Int32>(row, 0, "Sell", side, fmt);
  access->set.scan<UInt64>(row, 1, "Read+Admin", access, fmt);
  ZuCheck(side->get.get<Int32>(row, 0) == Side::Sell);
  ZuCheck(access->get.get<UInt64>(row, 1) == (Access::Read() | Access::Admin()));
  ZtString<> text;
  schema.print(text, row, fmt);
  ZuCheck(text == "{side:Sell,access:Read+Admin}", log_(text));
  schema.free(row);
}

static void builder()
{
  ZuTestScope(builder);
  ZfTupleSchema empty;
  empty.finish();
  ZuCheck(!empty.fields.length() && !empty.keyFields.length());
  ZuCheck(empty.lookup("missing") == -1);
  auto obj = static_cast<ZfAnyTuple *>(empty.alloc());
  ZuCheck(obj->schema == &empty);
  ZtString<> text;
  empty.print(text, obj, ZtVFmt{});
  ZuCheck(text == "{}");
  empty.free(obj);
  empty.free(nullptr);

  ZfTupleSchema schema;
  ZuCheck(!schema.addType(-1));
  ZuCheck(!schema.addType(ZfFieldTC::N));
  ZuCheck(!schema.addType(UDT));
  ZuCheck(!schema.addType(Int32, ZfVFieldProp::Enum()));
  ZuCheck(!schema.addType(UInt32, ZfVFieldProp::Flags()));
  ZuCheck(!schema.addField(nullptr, "null"));
  auto type = ZfSchema<Row>::instance()->fields[0]->type;
  ZuCheck(schema.addField(type, "id") != nullptr);
  ZuCheck(!schema.addField(type, "id"));
  schema.finish();
  auto fields = schema.fields.data();
  ZuCheck(!schema.addType(UInt64));
  ZuCheck(!schema.addEnum(Int32, ZfVFieldEnum_<Side::Map>{}));
  ZuCheck(!schema.addFlags(UInt64, ZfVFieldFlags_<Access::Map>{}));
  ZuCheck(!schema.addUDT(&empty));
  ZuCheck(!schema.addField(type, "late"));
  schema.finish();
  ZuCheck(schema.fields.data() == fields && schema.fields.length() == 1);
  ZuCheck(schema.lookup("id") == 0 && schema.lookup("late") == -1);
}

// Count the outer tuple blocks separately from buffers owned by their fields.
struct Heap {
  using Base = ZmVHeap<"ZfTupleTest">;
  static inline unsigned allocs = 0, frees = 0;
  static inline size_t allocated = 0, freed = 0;

  static void *alloc(size_t n) {
    ++allocs;
    allocated += n;
    return Base::alloc(n);
  }
  static void free(const void *p, size_t n) {
    ++frees;
    freed += n;
    Base::free(p, n);
  }
};

static uint64_t liveBuffers()
{
  uint64_t count = 0;
  Ztc::HeapMgr::all([&count](Ztc::Heap *heap) {
    if (heap->telKey().p<0>() != "ZfStruct.VArray") return;
    Ztc::HeapTelemetry data;
    heap->telemetry(data);
    count += data.allocated();
  });
  return count;
}

static void nested()
{
  ZuTestScope(nested);
  Heap heap;
  ZfTupleSchema leaf{&heap}, branch{&heap}, root{&heap};
  leaf.addField(leaf.addType(String), "text");
  leaf.addField(leaf.addType(UInt128), "id");
  leaf.finish();
  branch.addField(branch.addType(Bool), "enabled");
  branch.addField(branch.addUDT(&leaf), "leaf");
  branch.finish();
  root.addField(root.addUDT(&branch), "branch");
  root.finish();

  auto before = liveBuffers();
  auto src = static_cast<ZfAnyTuple *>(root.alloc());
  auto dst = static_cast<ZfAnyTuple *>(root.alloc());
  ZuCheck(Heap::allocs == 2 && Heap::allocated == 2 * root.size);
  auto b = static_cast<ZfAnyTuple *>(root.ptr(src, 0));
  auto l = static_cast<ZfAnyTuple *>(branch.ptr(b, 1));
  ZuCheck(b->schema == &branch && l->schema == &leaf);
  branch.fields[0]->set.set<Bool>(b, 0, true);
  leaf.fields[0]->set.set<String>(l, 0, "nested buffer owned by the leaf");
  leaf.fields[1]->set.set<UInt128>(l, 1, 42);
  auto child = root.fields[0];
  child->set.set<UDT>(dst, 0, b);
  leaf.fields[0]->set.set<String>(l, 0, "changed");
  root.free(src);
  ZuCheck(Heap::frees == 1 && Heap::freed == root.size);
  ZuCheck(liveBuffers() > before);

  auto copy = static_cast<const ZfAnyTuple *>(child->get.get<UDT>(dst, 0));
  auto nested = static_cast<const ZfAnyTuple *>(branch.fields[1]->get.get<UDT>(copy, 1));
  ZuCheck(copy == root.ptr(dst, 0) && nested == branch.ptr(copy, 1));
  ZuCheck(leaf.fields[0]->get.get<String>(nested, 0) == "nested buffer owned by the leaf");
  ZuCheck(leaf.fields[1]->get.get<UInt128>(nested, 1) == 42);
  root.free(dst);
  ZuCheck(Heap::allocs == Heap::frees && Heap::allocated == Heap::freed);
  ZuCheck(liveBuffers() == before);
}

} // TupleTest

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(TupleTest::typed);
  ZuTestCall(TupleTest::typedNested);
  ZuTestCall(TupleTest::scalars);
  ZuTestCall(TupleTest::maps);
  ZuTestCall(TupleTest::builder);
  ZuTestCall(TupleTest::nested);
}
