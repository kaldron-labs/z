//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifdef _WIN32
#include <process.h>
#else
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <zof/ZuArray.hh>
#include <zof/ZuAssert.hh>
#include <zof/ZuBox.hh>
#include <zof/ZuPtr.hh>
#include <zof/ZuString.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmHeap.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmRef.hh>
#include <zof/ZmStackAvail.hh>
#include <zof/ZmVHeap.hh>
#include <zof/ZtcHeap.hh>

#include <zof/ZtEnum.hh>
#include <zof/ZtString.hh>

#include <zof/ZePlatform.hh>

#include <zof/ZfJSON.hh>
#include <zof/ZfTuple.hh>
#include <zof/ZfYAML.hh>

using namespace ZuTestUtil;

using TestText = ZtString<ZtStringHeapID<"ZfTupleTest.Text">>;

struct ZfTupleTest {
  template <typename Init>
  static void construct(void *p, ZfFactory &schema, Init init) {
    ::new (p) ZfVTuple{&schema, init};
  }
  static void init(void *p, const ZfVFieldType *type) { ZfFactory::init(p, type); }
};

ZuStructFacet(Summary);

namespace TupleTest {

using namespace ZfFieldTC;
namespace Prop = ZfVFieldProp;

ZuAssert(Prop::Optional() == 0x8000);

template <typename From, typename = void>
struct Assignable : public ZuFalse { };
template <typename From>
struct Assignable<From, decltype(ZuDeclVal<ZfVTuple &>() = ZuDeclVal<From>(), void())> :
  public ZuTrue { };

ZuAssert((!ZuIsConstructible<const ZfVTuple &, ZfVTuple>{}));
ZuAssert((!ZuIsConstructible<ZfVTuple &&, ZfVTuple>{}));
ZuAssert(Assignable<const ZfVTuple &>{});
ZuAssert(Assignable<ZfVTuple &&>{});

struct Row {
  int32_t	id;
  uint64_t	count;
  TestText	name;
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
  ZuAssert((ZuIsSame<ZuFields<Tuple, ZuFacet::Summary>, Tuple::Fields>{}));
  ZuAssert((!ZuFields<Tuple, ZuFacet::Core>::N));
  ZuAssert((ZuIsSame<ZfSchema<Tuple>, Tuple::Schema>{}));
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
  auto schema = ZfSchema<Tuple, ZuFacet::Summary>::instance();
  ZuCheck(tuple.schema == schema);
  ZuCheck(schema->fields.length() == 2 && schema->lookup("id") == 1);
  ZuCheck(schema->keyFields[0][0]->id == "id");
  ZuCheck(schema->keyFields[0].data() == ZfVFields<ZuStructKeyT<Tuple>>().data());
  ZuCheck(schema->fields[0]->get.get<String>(&tuple, 0) == "source");
  ZuCheck(tuple.p<1>() == 17);

  Tuple copy{tuple};
  schema->fields[0]->set.set<String>(&tuple, 0, "original");
  schema->fields[1]->set.set<Int32>(&tuple, 1, 42);
  ZuCheck(tuple.p<1>() == 42);
  ZuCheck(copy.schema == schema && copy.p<1>() == 17);
  ZuCheck(schema->fields[0]->get.get<String>(&copy, 0) == "source");
  Tuple moved{ZuMv(copy)};
  ZuCheck(copy.schema == schema && moved.schema == schema && moved.p<1>() == 17);
  ZuCheck(schema->fields[0]->get.get<String>(&moved, 0) == "source");

  auto allocated = static_cast<Tuple *>(schema->alloc());
  *allocated = tuple;
  ZuCheck(allocated->schema == schema && tuple.schema == schema && allocated->p<1>() == 42);
  *allocated = ZuMv(moved);
  ZuCheck(allocated->schema == schema && moved.schema == schema);
  TestText text;
  schema->print(text, allocated, ZtVFmt{});
  ZuCheck(text == "{name: \"source\", id: 17}");
  schema->free(allocated);

  ZfVTuple &base = tuple;
  auto erasedCopy = base.copy();
  ZuCheck(erasedCopy && erasedCopy->schema == schema);
  auto erasedMove = erasedCopy->move();
  ZuCheck(erasedMove && erasedMove->schema == schema && erasedCopy->schema == schema);
  auto copyDst = ZuMv(erasedCopy).release();
  erasedCopy = ZuPtr<ZfVTuple>{&(*copyDst = base)};
  base = ZuMv(*erasedMove);
  ZuCheck(tuple.p<0>() == "original" && tuple.p<1>() == 42);
  ZuCheck(static_cast<Tuple *>(erasedCopy.ptr_())->p<0>() == "original");
}

using SummaryTuple = ZfTuple<Row, ZuFacet::Summary>;

struct alignas(64) ScratchRow {
  static inline unsigned finals = 0;

  TestText	name;

  ScratchRow() = default;
  ScratchRow(const ScratchRow &) = default;
  ScratchRow(ScratchRow &&) = default;
  ScratchRow &operator =(const ScratchRow &) = delete;
  ScratchRow &operator =(ScratchRow &&) = delete;
  ~ScratchRow() { ++finals; }
};
ZfStruct(, ScratchRow, (name,, String));

static void scratch()
{
  ZuTestScope(scratch);
  auto aligned = [](const void *p) {
    return !(reinterpret_cast<uintptr_t>(p) % alignof(ScratchRow));
  };
  auto native = ZfSchema<ScratchRow>::instance();
  auto value = ZfLocal(native);
  ScratchRow *row = value;
  ZuCheck(aligned(row));
  value->name = "overaligned native row";
  auto copied = ZfLocalCp(native, value);
  auto moved = ZfLocalMv(native, copied);
  ZuCheck(aligned(copied) && aligned(moved));
  auto heapCopy = native->copy(value);
  auto heapMove = native->move(heapCopy);
  ZuCheck((*moved).name == row->name);
  ZuCheck(static_cast<ScratchRow *>(heapMove)->name == row->name);
  native->free(heapCopy);
  native->free(heapMove);

  auto finals = ScratchRow::finals;
  {
    ZfVSchema *erased = native;
    auto src = ZfLocal(erased);
    void *p = src;
    ZuCheck(aligned(p));
    static_cast<ScratchRow *>(p)->name = "guarded scratch value";
    auto copy = ZfLocalCp(erased, src);
    auto move = ZfLocalMv(erased, copy);
    ZuCheck(aligned(copy) && aligned(move));
    ZuCheck(static_cast<ScratchRow *>(move.ptr())->name == "guarded scratch value");
    ZuCheck(ScratchRow::finals == finals);
  }
  ZuCheck(ScratchRow::finals == finals + 3);

  auto typed = SummaryTuple::Schema::instance();
  SummaryTuple tuple{"typed value", 42};
  auto typedCopy = ZfLocalCp(typed, &tuple);
  auto typedStorage = ZfLocalMv(typed, typedCopy.ptr());
  ZuCheck(typedStorage->schema == typed && typedStorage->p<0>() == "typed value");
  ZuCheck((*typedStorage).p<1>() == 42);

  ZfFactory runtime;
  runtime.addField(runtime.addType(String), "name");
  runtime.finish();
  auto schema = &runtime;
  auto field = schema->fields[0];
  auto src = ZfLocal(schema);
  ZuCheck(src->schema == schema && &*src == src.ptr());
  field->set.set<String>(src, 0, "runtime field with owned storage");
  ZfVTuple *p = src;
  auto cp = ZfLocalTupleCp(p);
  auto mv = ZfLocalTupleMv(p);
  ZuCheck(!field->get.get<String>(p, 0));
  auto name = field->get.get<String>(mv.ptr(), 0);
  ZuCheck(name == "runtime field with owned storage");
  ZuCheck(field->get.get<String>(cp.ptr(), 0) == name);
  ZuCheck(field->get.get<String>(cp.ptr(), 0).data() != name.data());
}

struct Envelope {
  bool		enabled;
  SummaryTuple	summary;
};

ZfStruct(, (Envelope, Summary),
  (enabled,,	Bool),
  (summary,,	UDT));

static void typedNested()
{
  ZuTestScope(typedNested);
  ZfTuple<Envelope, ZuFacet::Summary> tuple{true, SummaryTuple{"initial", 17}};
  auto field = tuple.schema->fields[1];
  auto &summary = tuple.p<1>();
  ZuCheck(field->get.get<UDT>(&tuple, 1) == &summary);
  ZuCheck(summary.schema == SummaryTuple::Schema::instance());
  ZuCheck(summary.p<1>() == 17);
  TestText text;
  tuple.schema->print(text, &tuple);
  ZuCheck(text == "{enabled: 1, summary: {name: \"initial\", id: 17}}", log_(text));

  SummaryTuple src{"replacement", 42};
  field->set.set<UDT>(&tuple, 1, &src);
  src.p<0>() = "changed";
  src.p<1>() = 99;
  ZuCheck(tuple.p<0>());
  ZuCheck(summary.p<0>() == "replacement");
  ZuCheck(summary.p<1>() == 42);
}

struct Point {
  static inline unsigned copies = 0, sets = 0, finals = 0;
  int32_t	value = 1;
  int32_t	b = 2;
  int32_t	hidden = 3;

  Point() = default;
  Point(const Point &r) : value{r.value}, b{r.b}, hidden{r.hidden} { ++copies; }
  Point &operator =(const Point &r) {
    ++copies;
    value = r.value;
    b = r.b;
    hidden = r.hidden;
    return *this;
  }
  ~Point() { ++finals; }

  int32_t a() const { return value; }
  void a(int32_t v) { ++sets; value = v; }
};

inline ZuCSpan ZfVFieldTypeID(Point *) { return "Point"; }

ZfStruct(, Point,
  ((a, Fn),,		Int32),
  (b,,			Int32),
  (hidden, (Hidden),	Int32));
ZfStructRender(, Point, Summary, (b, (Name<"shown">)));

struct Marker {
  static inline unsigned sets = 0;
  Point	value;

  const Point &point() const { return value; }
  Point &point() { return value; }
  void point(const Point &v) { ++sets; value = v; }
};

ZfStruct(, (Marker, Summary), ((point, Fn), (Mutable), UDT));

ZuDerive(Points, (ZtArray<Point, ZtArrayHeapID<"ZfTupleTest.Points">>));

struct Path {
  Points	points;
};

ZfStruct(, Path, (points, (Mutable), UDTVec));

struct Drawing {
  Marker	marker;
  Points	points;
};

ZfStruct(, (Drawing, Summary),
  (marker,,		UDT),
  (points, (Mutable),	UDTVec));

static void nestedFacet()
{
  ZuTestScopeRT(nestedFacet);
  using Facet = ZuFacet::Summary;
  auto verify = [](auto &obj, auto &marker, auto &points) {
    auto schema = ZfSchema<ZuDecay<decltype(obj)>, Facet>::instance();
    auto vector = schema->fields[1];
    auto point = ZfSchema<Point, Facet>::instance();
    auto markerSchema = schema->fields[0]->type->info.udt->schema;
    ZuCheckRT((markerSchema == ZfSchema<Marker, Facet>::instance()));
    ZuCheckRT(markerSchema->fields[0]->type->info.udt->schema == point);
    ZuCheckRT(vector->type->info.udt->schema == point);
    ZuCSpan input = "{marker:{point:{a:9,shown:7}},points:[{a:8,shown:6}]}";
    ZuCheckRT(schema->scan(&obj, input) == int(input.length()));
    ZuCheckRT(marker.point().a() == 1 && marker.point().b == 7);
    ZuCheckRT(points.length() == 1 && points[0].a() == 1 && points[0].b == 6);
    TestText text, direct;
    schema->print(text, &obj);
    ZfStructPrint::print<ZtFmt::Default, Facet>(direct, obj);
    ZuCheckRT(text == "{marker: {point: {shown: 7}}, points: [{shown: 6}]}", log_(text));
    ZuCheckRT(direct == text, log_(direct));
  };
  Drawing native;
  verify(native, native.marker, native.points);
  ZfTuple<Drawing, Facet> tuple;
  verify(tuple, tuple.p<0>(), tuple.p<1>());
  TestText core;
  ZfSchema<Drawing>::instance()->print(core, &native);
  ZuCheckRT(core == "{marker: {point: {a: 1, b: 7}}, points: [{a: 1, b: 6}]}", log_(core));
}

struct Item {
  int32_t	id;
  TestText	note;
};

ZfStruct(, Item,
  (id, (Deflt<23>, (Range<1, 100>)),			Int32),
  (note, (Opt, Name<"text">, Deflt<"memo"_z>),		String));

static void mkFactory()
{
  ZuTestScope(mkFactory);
  auto coreResult = ZfMkFactory<Item>();
  ZuCheck(!coreResult.type());
  auto &core = coreResult.p<0>();
  core.finish();
  ZuCheck(core.fields.length() == 2 && core.lookupName("text") == 1);
  auto deflt = ZfVField::cget(ZfVFieldConstant::Deflt);
  ZuCheck(core.fields[0]->constant.get<Int32>(deflt, 0) == 23);
  auto item = ZfLocal(&core);
  core.fields[0]->set.set<Int32>(item.ptr(), 0, 12);
  TestText text;
  core.print(text, item.ptr());
  ZuCheck(text == "{id: 12, text: \"\"}", log_(text));
  core.fields[1]->set.set<String>(item.ptr(), 1, "memo");
  text.null();
  core.print(text, item.ptr());
  ZuCheck(text == "{id: 12}", log_(text));
  core.fields[1]->set.set<String>(item.ptr(), 1, "ok");
  text.null();
  core.print(text, item.ptr());
  ZuCheck(text == "{id: 12, text: \"ok\"}", log_(text));

  auto seedResult = ZfMkFactory<Row, ZuFacet::Summary>();
  ZuCheck(!seedResult.type());
  auto &seed = seedResult.p<0>();
  auto schema = ZuMv(seed);
  auto extra = schema.addType(UInt64);
  ZuCheck(!schema.addField(extra, "id"));
  ZuCheck(schema.addField(extra, "extra"));
  schema.finish();
  ZuCheck(schema.fields.length() == 3 && schema.lookup("extra") == 2);
  ZuCheck(schema.lookup("name") == 0 && schema.lookup("id") == 1);
  ZuCheck(schema.lookup("count") == -1);
  ZuCheck(schema.keyFields.length() == 1 && schema.keyFields[0][0] == schema.fields[1]);
  auto row = ZfLocal(&schema);
  schema.fields[0]->set.set<String>(row.ptr(), 0, "test");
  schema.fields[1]->set.set<Int32>(row.ptr(), 1, 42);
  schema.fields[2]->set.set<UInt64>(row.ptr(), 2, 17);
  text.null();
  schema.print(text, row.ptr());
  ZuCheck(text == "{name: \"test\", id: 42, extra: 17}", log_(text));

  auto drawingResult = ZfMkFactory<Drawing, ZuFacet::Summary>();
  ZuCheck(!drawingResult.type());
  auto &drawing = drawingResult.p<0>();
  drawing.finish();
  auto marker = drawing.fields[0]->type->info.udt->schema;
  ZuCheck(marker->fields[0]->type->info.udt->schema == drawing.fields[1]->type->info.udt->schema);
  auto obj = ZfLocal(&drawing);
  ZuCSpan input = "{marker:{point:{shown:7}},points:[{shown:6}]}";
  ZuCheck(drawing.scan(obj.ptr(), input) == int(input.length()));
  auto copy = obj->copy();
  text.null();
  drawing.print(text, copy.ptr_());
  ZuCheck(text == "{marker: {point: {shown: 7}}, points: [{shown: 6}]}", log_(text));
}

template <typename T, typename = void>
struct FactorySource : public ZuFalse { };
template <typename T>
struct FactorySource<T, decltype(ZfMkFactory(ZuDeclVal<T>()), void())> : public ZuTrue { };

ZuAssert(!FactorySource<ZfVFieldSpan>{});
ZuAssert(!FactorySource<const ZfVSchema &>{});
ZuAssert(!FactorySource<const ZfFactory &>{});

struct Opaque { };
struct Unresolved { Opaque value; };
ZfStruct(, Unresolved, (value,, UDT));

static void invalidSchema()
{
  ZuTestScope(invalidSchema);
  ZuCheck(ZfMkFactory<Unresolved>().is<ZeException>());
  auto rejects = [](const ZfVSchema &source) {
    ZfVSchema data;
    ZfFactory factory;
    TestText text;
    return data.assign(source).type() && factory.assign(source).type() &&
      source.printSchema(text).type() && !text;
  };
  ZfFactory recursive;
  ZfFactory::Borrowed self{&recursive};
  recursive.addField(recursive.addType(UDTVec, 0, {.udt = &self}), "items");
  recursive.finish();
  ZuCheck(rejects(recursive));
  self.schema = nullptr;
  ZuCheck(rejects(recursive));
}

static void scalarUpdate()
{
  ZuTestScopeRT(scalarUpdate);
  auto verify = [](auto &obj) {
    ZfVSchema *schema = ZfSchema<ZuDecay<decltype(obj)>>::instance();
    auto field = schema->fields[0];
    auto point = static_cast<const Point *>(field->get.get<UDT>(&obj, 0));
    auto copies = Point::copies;
    auto pointSets = Point::sets;
    auto markerSets = Marker::sets;
    ZuCSpan text = "{point:{a:7}}";
    ZuCheckRT(schema->scan(&obj, text, ZtVFmt{}) == int(text.length()));
    ZuCheckRT(field->get.get<UDT>(&obj, 0) == point);
    ZuCheckRT(point->a() == 7 && point->b == 2 && point->hidden == 3);
    ZuCheckRT(Point::sets == pointSets + 1);
    text = "{point:{}}";
    ZuCheckRT(schema->scan(&obj, text, ZtVFmt{}) == int(text.length()));
    ZuCheckRT(point->a() == 7 && point->b == 2 && point->hidden == 3);
    ZuCheckRT(Point::sets == pointSets + 1);
    ZuCheckRT(Point::copies == copies && Marker::sets == markerSets);
  };
  Marker native;
  verify(native);
  ZfTuple<Marker> typed;
  verify(typed);
}

static void typedLifetime()
{
  ZuTestScope(typedLifetime);
  using Tuple = ZfTuple<Marker>;
  auto schema = ZfSchema<Tuple>::instance();
  auto finals = Point::finals;
  {
    Tuple stack;
    auto heap = static_cast<Tuple *>(schema->alloc());
    ZuCheck(stack.schema == schema && heap->schema == schema);
    schema->free(heap);
    ZuCheck(Point::finals == finals + 1);
    ZuPtr<ZfVTuple> owned{static_cast<Tuple *>(schema->alloc())};
    ZuCheck(owned->schema == schema);
  }
  ZuCheck(Point::finals == finals + 3);
}

static void scalars()
{
  ZuTestScopeRT(scalars);
  ZfFactory schema;
  for (unsigned i = 0; i < UDT; ++i)
    schema.addField(schema.addType(i), ZfFieldTC::name(i));
  schema.finish();
  ZuCheckRT(schema.fields.length() == UDT);
  auto row = static_cast<ZfVTuple *>(schema.alloc());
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
  ZfFactory schema;
  auto sideMap = schema.addEnum(ZfVFieldEnum_<Side::Map>{});
  auto accessMap = schema.addFlags(ZfVFieldFlags_<Access::Map>{});
  ZuCheck(!schema.data->types.length() && !schema.data->fields.length());
  schema.addField(schema.addType(Int32, Prop::Enum(), {.enum_ = sideMap}), "side");
  schema.addField(schema.addType(UInt64, Prop::Flags(), {.flags = accessMap}), "access");
  schema.addField(schema.addType(Int32Vec, Prop::Enum(), {.enum_ = sideMap}), "sides");
  schema.addField(schema.addType(UInt64Vec, Prop::Flags(), {.flags = accessMap}), "accesses");
  for (unsigned i = 0; i < 64; ++i) {
    schema.addEnum(ZfVFieldEnum_<Side::Map>{});
    schema.addFlags(ZfVFieldFlags_<Access::Map>{});
    TestText id;
    id << "hidden" << ZuBox<unsigned>{i};
    schema.addField(schema.addType(UInt64), id, Prop::Hidden());
  }
  schema.finish();
  auto side = schema.fields[0];
  auto access = schema.fields[1];
  auto sides = schema.fields[2];
  auto accesses = schema.fields[3];
  ZuCheck(side->props & Prop::Enum());
  ZuCheck(access->props & Prop::Flags());
  ZuCheck(side->type->info.enum_ == sideMap && sides->type->info.enum_ == sideMap);
  ZuCheck(access->type->info.flags == accessMap && accesses->type->info.flags == accessMap);
  ZuCheck(schema.lookup("sides") == 2 && schema.lookup("hidden63") == 67);
  ZtVFmt fmt;
  fmt.flagsDelim = "+";
  fmt.vecDelim = "|";
  auto row = schema.alloc();
  side->set.scan<Int32>(row, 0, "Sell", side, fmt);
  access->set.scan<UInt64>(row, 1, "Read+Admin", access, fmt);
  ZuCheck(side->get.get<Int32>(row, 0) == Side::Sell);
  ZuCheck(access->get.get<UInt64>(row, 1) == (Access::Read() | Access::Admin()));
  TestText text;
  schema.print(text, row, fmt);
  ZuCheck(text == "{side: Sell, access: Read+Admin, sides: [], accesses: []}", log_(text));
  ZuPtr<ZfVTuple> copy{static_cast<ZfVTuple *>(schema.alloc())};
  ZuCSpan original = "{side:Sell,access:Read+Admin}";
  ZuCheck(schema.scan(copy.ptr_(), original, fmt) == int(original.length()));
  ZuCheck(schema.scan(copy.ptr_(), text, fmt) == int(text.length()));
  ZuCheck(side->get.get<Int32>(copy.ptr_(), 0) == Side::Sell);
  ZuCheck(access->get.get<UInt64>(copy.ptr_(), 1) == (Access::Read() | Access::Admin()));
  sides->set.scan<Int32Vec>(row, 2, "[Buy|Sell]", sides, fmt);
  accesses->set.scan<UInt64Vec>(row, 3, "[Read+Admin| Write]", accesses, fmt);
  text.null();
  schema.print(text, row, fmt);
  ZuCheck(text == "{side: Sell, access: Read+Admin, sides: [Buy| Sell], "
    "accesses: [Read+Admin| Write]}");
  ZuCheck(schema.scan(copy.ptr_(), text, fmt) == int(text.length()));
  auto sideValues = sides->get.get<Int32Vec>(copy.ptr_(), 2);
  auto accessValues = accesses->get.get<UInt64Vec>(copy.ptr_(), 3);
  ZuCheck(sideValues.length() == 2 && sideValues[0] == Side::Buy && sideValues[1] == Side::Sell);
  ZuCheck(accessValues.length() == 2 &&
    accessValues[0] == (Access::Read() | Access::Admin()) && accessValues[1] == Access::Write());
  TestText restored;
  schema.print(restored, copy.ptr_(), fmt);
  ZuCheck(restored == text);
  schema.free(row);
}

static void builder()
{
  ZuTestScopeRT(builder);
  ZfFactory empty;
  empty.finish();
  ZuCheckRT(!empty.fields.length() && !empty.keyFields.length());
  ZuCheckRT(empty.lookup("missing") == -1);
  auto obj = static_cast<ZfVTuple *>(empty.alloc());
  ZuCheckRT(obj->schema == &empty);
  TestText text;
  empty.print(text, obj, ZtVFmt{});
  ZuCheckRT(text == "{}");
  ZuCheckRT(empty.scan(obj, text, ZtVFmt{}) == 2);
  empty.free(obj);
  empty.free(nullptr);

  ZfFactory schema;
  ZuCheckRT(!schema.addType(-1));
  ZuCheckRT(!schema.addType(ZfFieldTC::N));
  ZuCheckRT(!schema.addField(nullptr, "null"));
  auto type = ZfSchema<Row>::instance()->fields[0]->type;
  ZuCheckRT(schema.addField(type, "id") != nullptr);
  ZuCheckRT(!schema.addField(type, "id"));
  auto size = schema.size;
  auto types = schema.data->types.length();
  auto fieldsBefore = schema.data->fields.length();
  auto offsets = schema.offsets.length();
  auto rejectNative = [&schema, size, types, fieldsBefore, offsets](ZfVFieldType *native) {
    ZuCheckRT(!schema.addType(native->code, native->props, native->info));
    ZuCheckRT(!schema.addField(native, "native"));
    ZuCheckRT(schema.data->types.length() == types &&
      schema.data->fields.length() == fieldsBefore);
    ZuCheckRT(schema.size == size && schema.offsets.length() == offsets);
    ZuCheckRT(!schema.data->ids->find("native") && schema.data->ids->find("id"));
  };
  rejectNative(ZfSchema<Envelope>::instance()->fields[1]->type);
  rejectNative(ZfSchema<Path>::instance()->fields[0]->type);
  schema.finish();
  auto fields = schema.fields.data();
  ZuCheckRT(!schema.addType(UInt64));
  ZuCheckRT(!schema.addEnum(ZfVFieldEnum_<Side::Map>{}));
  ZuCheckRT(!schema.addFlags(ZfVFieldFlags_<Access::Map>{}));
  ZuCheckRT(!schema.addUDT(&empty));
  ZuCheckRT(!schema.addField(type, "late"));
  schema.finish();
  ZuCheckRT(schema.fields.data() == fields && schema.fields.length() == 1);
  ZuCheckRT(schema.lookup("id") == 0 && schema.lookup("late") == -1);
}

// Count the outer tuple blocks separately from buffers owned by their fields.
template <ZuString ID>
struct Heap {
  using Base = ZmVHeap<ID>;
  static inline unsigned allocs = 0, frees = 0;
  static inline size_t allocated = 0, freed = 0;
  static inline const void *firstFreed = nullptr, *lastFreed = nullptr;

  static void *alloc(size_t n) {
    ++allocs;
    allocated += n;
    return Base::alloc(n);
  }
  static void free(const void *p, size_t n) {
    if (!firstFreed) firstFreed = p;
    lastFreed = p;
    ++frees;
    freed += n;
    Base::free(p, n);
  }
};

using RootHeap = Heap<"ZfTupleTest.Root">;
using NestedHeap = Heap<"ZfTupleTest.Nested">;

struct Order {
  int32_t	side;
  uint64_t	access;
};

ZfStruct(, Order,
  (side, (Enum<Side::Map>, Deflt<Side::Sell>),		Int32),
  (access, (Flags<Access::Map>, Deflt<Access::Read()>),	UInt64));

struct Quote {
  Order	order;
};

ZfStruct(, Quote, (order, (Opt, (Deflt<Order{Side::Sell, Access::Read()}>)), UDT));

struct Orders { VArray<Order> orders; };
static constexpr ZuArray<Order, 2> defaultOrders{
  {Side::Buy, Access::Write()}, {Side::Sell, Access::Read()}};
ZfStruct(, Orders, (orders, (Deflt<defaultOrders>), UDTVec));

struct Book {
  Quote	quote;
};

ZfStruct(, Book, (quote,, UDT));

struct Formatted {
  ZuDecimal		price;
  ZuTime		time;
  VArray<uint8_t>	bytes;
  uint64_t		access;
  uint32_t		count;
};

static constexpr ZuCSpan flagsPlus() { return "+"; }

ZfStruct(, (Formatted, JSON),
  (price, (Series, NDP<2>, JSON::String<ZuFmt::FP<4>>),			Decimal),
  (time, (Series, Index, (JSON::Unix<ZfJSON::MSec, 2>)),		Time),
  (bytes, (Opt, BytesFmt<ZfFieldFmt::Base64URL>),			Bytes),
  (access, (Flags<Access::Map>, JSON::Number<ZtFmt::Flags<flagsPlus>>),	UInt64),
  (count, (JSON::Number<>),						UInt32));

ZuAssert((ZuIsConvertible<ZfSchemaData::UDT *, ZfVFieldUDT *>{}));
ZuAssert((ZuIsConvertible<ZfSchemaData::Enum *, ZfVFieldEnum *>{}));
ZuAssert((ZuIsConvertible<ZfSchemaData::Flags *, ZfVFieldFlags *>{}));
ZuAssert((ZuIsConvertible<ZfSchemaData::Type *, ZfVFieldType *>{}));
ZuAssert((ZuIsConvertible<ZfSchemaData::Field *, ZfVField *>{}));

struct TimeDefaults {
  ZuTime	historical;
  ZuTime	frame;
  ZuTime	absent;
  ZuTime	zero;
};
ZfStruct(, TimeDefaults,
  (historical, (Deflt<"2019/01/01"_z>),	Time),
  (frame, (Deflt<"2020/01/01"_z>),	Time),
  (absent, (Opt),			Time),
  (zero, (Deflt<0>),			Time));

static void timeDefaults()
{
  ZuTestScope(timeDefaults);
  auto native = ZfSchema<TimeDefaults>::instance();
  ZfFactory direct, restored;
  ZuCheck(!direct.assign(*native).type());
  TestText text;
  ZuCheck(!native->printSchema(text).type());
  ZuCheck(!restored.scanSchema(text).type());
  auto check = [](const ZfVSchema &schema) {
    ZuTestScope(check);
    auto value = [&schema](unsigned i) {
      return schema.fields[i]->constant.get<Time>(ZfVField::cget(ZfVFieldConstant::Deflt), i);
    };
    ZuCheck(value(0) == ZuTime{1546300800});
    ZuCheck(value(1) == ZuTime{1577836800});
    ZuCheck(!*value(2));
    ZuCheck(value(3) == ZuTime{0});
  };
  ZuTestCall(check, *native);
  ZuTestCall(check, direct);
  ZuTestCall(check, restored);
}

static ZfSchemaResult saveJSON(TestText &json, const ZfVSchema &schema)
{
  ZmRef<ZfSchemaData> data;
  auto result = schema.saveSchema(data);
  if (!result.type()) ZfJSON::save<>(json, *data);
  return result;
}

template <typename Handler>
static ZfSchemaResult loadSchema(Handler &&handler, ZfVSchema &schema)
{
  ZmRef<ZfSchemaData> data = new ZfSchemaData{};
  handler.load(*data);
  return schema.loadSchema(ZuMv(data));
}

ZuAssert(UInt8Vec == 23 && UDTVec == 36 && BoolVec == 37);
ZuAssert(Elem<BoolVec>{} == UInt8);

struct Defaults {
  VArray<uint8_t>	flags;
  VArray<uint8_t>	bytes;
};
static constexpr ZuArray<uint8_t, 4> defaultBytes{0, 2, 254, 255};
ZfStruct(, Defaults,
  (flags, (Deflt<defaultBytes>),	BoolVec),
  (bytes, (Deflt<defaultBytes>),	UInt8Vec));

static void booleanDefaults()
{
  ZuTestScopeRT(booleanDefaults);
  auto schema = ZfSchema<Defaults>::instance();
  auto deflt = ZfVField::cget(ZfVFieldConstant::Deflt);
  auto flags = schema->fields[0]->constant.get<BoolVec>(deflt, 0);
  ZuCheckRT(flags.length() == 4 && !flags[0].get() && flags[1].get() == 2 &&
    flags[2].get() == 254 && flags[3].get() == 255);
  TestText saved;
  ZuCheckRT(!saveJSON(saved, *schema).type());
  auto parsed = ZfJSON::scan(saved);
  ZuCheckRT(parsed.p<1>());
  auto handler = ZfJSON::handler<ZfSchemaData>((*parsed.p<1>())[0]);
  ZfFactory loaded;
  ZuCheckRT(handler.valid && !loadSchema(handler, loaded).type() && loaded.data);
  auto field = loaded.fields[0];
  ZuCheckRT(field->type->code == BoolVec && loaded.fields[1]->type->code == UInt8Vec);
  auto restored = field->constant.get<BoolVec>(deflt, 0);
  auto bytes = loaded.fields[1]->constant.get<UInt8Vec>(deflt, 1);
  ZuCheckRT(restored.length() == 4 && !restored[0].get() && restored[1].get() == 1 &&
    restored[2].get() == 1 && restored[3].get() == 255);
  ZuCheckRT(bytes.length() == 4 && !bytes[0].get() && bytes[1].get() == 2 &&
    bytes[2].get() == 254 && bytes[3].get() == 255);
  auto row = ZfLocal(&loaded);
  field->set.set<BoolVec>(row.ptr(), 0, restored);
  auto copy = row->copy();
  field->set.set<BoolVec>(row.ptr(), 0, {});
  auto values = field->get.get<BoolVec>(copy.ptr_(), 0);
  ZuCheckRT(values.length() == 4 && values[1].get() == 1 && values[3].get() == 255);
}

static void schemaData()
{
  ZuTestScope(schemaData);
  auto row = ZfSchema<Row>::instance();
  auto tuple = ZfSchema<ZfTuple<Row>>::instance();
  auto seedResult = ZfMkFactory<Item>();
  ZuCheck(!seedResult.type());
  auto &seed = seedResult.p<0>();
  auto backing = seed.data.ptr_();
  ZfVSchema snapshot = ZuMv(seed);
  ZuCheck(snapshot.data.ptr_() == backing);
  ZuCheck(!snapshot.data->finished && snapshot.data->fields.length() == 2);
  ZfFactory resumed;
  ZuCheck(!resumed.assign(snapshot).type());
  ZuCheck(!resumed.allocFn && resumed.data->fields.length() == 2);
  ZfVSchema native;
  ZuCheck(!native.assign(*row).type());
  ZuCheck(!row->data && !tuple->data && !native.data);
  ZuCheck(!native.fields[0]->writable && native.keyFields.data() == row->keyFields.data());
  ZfVSchema restored;
  TestText text;
  ZuCheck(!row->printSchema(text).type());
  ZuCheck(!restored.scanSchema(text).type());
  ZuCheck(!restored.fields[0]->writable && restored.keyFields[0][0] == restored.fields[0]);
  ZuCheck(restored.lookup("count") == 1 && native.lookup("id") == 0);
  TestText input;
  ZuCheck(!snapshot.printSchema(input).type());
  ZuCheck(row->scanSchema(input).is<ZeException>() && row->lookup("count") == 1);
  ZfVSchema &compiled = *row;
  ZuCheck(compiled.assign(snapshot).type() && row->lookup("count") == 1);
  ZuCheck(tuple->fields[0]->writable);

  ZfFactory direct, scanned;
  ZfVSchema &destination = direct;
  ZuCheck(!destination.assign(native).type());
  ZuCheck(!scanned.scanSchema(text).type());
  auto writable = [](ZfFactory *factory) {
    ZuTestScope(writable);
    auto obj = ZfLocal(factory);
    auto field = factory->fields[0];
    ZuCheck(field->writable);
    field->set.set<Int32>(obj.ptr(), 0, 42);
    ZuCheck(field->get.get<Int32>(obj.ptr(), 0) == 42);
    field->set.scan<Int32>(obj.ptr(), 0, "73", field, ZtVFmt{});
    ZuCheck(field->get.get<Int32>(obj.ptr(), 0) == 73);
  };
  ZuTestCall(writable, &direct);
  ZuTestCall(writable, &scanned);
  ZuCheck(!native.fields[0]->writable && !row->fields[0]->writable);
  Row value{7, 9, "native"};
  ZfVSchema view = *row;
  ZuCheck(view.fields.data() == row->fields.data() && view.lookup("id") == 0);
  TestText viewJSON, baseJSON;
  ZuCheck(!saveJSON(viewJSON, view).type());
  ZuCheck(!saveJSON(baseJSON, native).type());
  ZuCheck(viewJSON == baseJSON && viewJSON.find("\"schema\"") < 0, log_(viewJSON));
  ZuCheck(viewJSON.find("\"fields\":[") >= 0 && viewJSON.find("\"types\":[") >= 0);
  ZuCheck(text.find("schema:") < 0 && text.find("fields:") >= 0);
  auto viewDoc = ZfJSON::scan(viewJSON);
  ZuCheck(viewDoc.p<1>());
  auto viewHandler = ZfJSON::handler<ZfSchemaData>((*viewDoc.p<1>())[0]);
  ZuCheck(viewHandler.valid);
  auto previous = direct.data;
  ZmRef<ZfSchemaData> decoded = new ZfSchemaData{};
  viewHandler.load(*decoded);
  auto owner = decoded.ptr_();
  ZuCheck(direct.data.ptr_() == previous.ptr_());
  ZuCheck(!direct.loadSchema(ZuMv(decoded)).type());
  ZuCheck(direct.data.ptr_() == owner && direct.lookup("count") == 1);
  ZuCheck(loadSchema(viewHandler, view).is<ZeException>());
  ZuCheck(view.fields.data() == row->fields.data() && view.lookup("count") == 1);
  TestText yaml;
  ZmRef<ZfSchemaData> yamlData;
  ZuCheck(!view.saveSchema(yamlData).type());
  ZfYAML::save<ZuFacet::JSON>(yaml, *yamlData);
  auto yamlDoc = ZfYAML::scan(yaml);
  ZuCheck(yamlDoc.p<1>());
  ZfFactory fromYAML;
  auto yamlHandler = ZfYAML::handler<ZfSchemaData, ZuFacet::JSON>(yamlDoc.p<1>());
  ZuCheck(!loadSchema(yamlHandler, fromYAML).type() && fromYAML.lookup("count") == 1);
  ZuCheck(ZuNull(fromYAML.fields[1]->ndp));

  view = *row;
  ZuCheck(view.fields[1]->get.get<UInt64>(&value, 1) == 9);
  row->fields[0]->set.set<Int32>(&value, 0, 11);
  ZuCheck(value.id == 7 && row->fields[1]->get.get<UInt64>(&value, 1) == 9);

  const ZfVSchema &source = *ZfSchema<Drawing, ZuFacet::Summary>::instance();
  TestText saved;
  ZuCheck(!saveJSON(saved, source).type());
  ZfVSchema loaded;
  {
    TestText input{saved};
    auto parsed = ZfJSON::scan(input);
    ZuCheck(parsed.p<1>());
    auto handler = ZfJSON::handler<ZfSchemaData>((*parsed.p<1>())[0]);
    ZuCheck(handler.valid);
    ZuCheck(!loadSchema(handler, loaded).type() && loaded.data);
  }
  TestText again;
  ZuCheck(!saveJSON(again, loaded).type());
  ZuCheck(again == saved, log_(again));
  ZuCheck(loaded.fields[0] == &loaded.data->fields[0]);
  ZfVSchema shared = loaded;
  ZuCheck(shared.data == loaded.data && shared.fields.data() == loaded.fields.data());
  auto marker = loaded.fields[0]->type->info.udt->schema;
  auto point = loaded.fields[1]->type->info.udt->schema;
  ZuCheck(!point->allocFn && marker->fields[0]->type->info.udt->schema == point);
  ZuCheck(point->fields[0]->name == "shown");
  TestText printed;
  ZuCheck(!loaded.printSchema(printed).type());
  ZfVSchema copy;
  ZuCheck(!copy.scanSchema(printed).type(), log_(printed));
  ZuCheck(copy.fields[1]->type->info.udt->schema ==
    copy.fields[0]->type->info.udt->schema->fields[0]->type->info.udt->schema);
  auto pos = saved.rfind("Point");
  ZuCheck(pos >= 0);
  saved.splice(pos, 5, "Vertex");
  auto parsed = ZfJSON::scan(saved);
  ZuCheck(parsed.p<1>());
  auto handler = ZfJSON::handler<ZfSchemaData>((*parsed.p<1>())[0]);
  ZuCheck(handler.valid);
  ZuCheck(!loadSchema(handler, loaded).type());
  ZuCheck(loaded.fields[1]->type->info.udt->id == "Vertex");
  ZuCheck(copy.fields[1]->type->info.udt->id == "Point");
  ZuCheck(shared.fields[1]->type->info.udt->id == "Point" && shared.data != loaded.data);
  auto single = loaded.fields[0]->type->info.udt->schema->fields[0]->type->info.udt;
  auto vector = loaded.fields[1]->type->info.udt;
  ZuCheck(single->schema == vector->schema && single->id == "Point" && vector->id == "Vertex");
}

static void formats()
{
  ZuTestScopeRT(formats);
  auto source = ZfSchema<Formatted, ZuFacet::JSON>::instance();
  Formatted row{ZuDecimal{"12.3456"}, ZuTime{-1, 998750000}, {},
    Access::Read() | Access::Write(), 9};
  row.bytes.push(0xff);
  TestText expected;
  source->print(expected, &row);
  ZuCheckRT(expected == "{price: \"12.3456\", time: -1.25, bytes: _w, "
    "access: Read+Write, count: 9}", log_(expected));

  ZfFactory loaded, restored, fromData;
  TestText text;
  {
    auto factoryResult = ZfMkFactory<Formatted, ZuFacet::JSON>();
    ZuCheckRT(!factoryResult.type());
    auto &factory = factoryResult.p<0>();
    factory.finish();
    ZuPtr<ZfVTuple> tuple{static_cast<ZfVTuple *>(factory.alloc())};
    ZuCheckRT(factory.scan(tuple.ptr_(), expected) == int(expected.length()));
    factory.print(text, tuple.ptr_());
    ZuCheckRT(text == expected, log_(text));

    TestText saved;
    ZuCheckRT(!saveJSON(saved, factory).type());
    ZuCheckRT(saved.find("\"fmt\":{\"ndp\":4,\"numberString\":true}") >= 0, log_(saved));
    ZuCheckRT(saved.find("\"width\"") < 0 && saved.find("\"optional\"") < 0);
    auto parsed = ZfJSON::scan(saved);
    ZuCheckRT(parsed.p<1>());
    auto handler = ZfJSON::handler<ZfSchemaData>((*parsed.p<1>())[0]);
    ZuCheckRT(handler.valid);
    ZuCheckRT(!loadSchema(handler, loaded).type() && loaded.data);

    TestText printed;
    ZuCheckRT(!source->printSchema(printed).type());
    ZuCheckRT(!restored.scanSchema(printed).type(), log_(printed));

    ZfVSchema data;
    ZuCheckRT(!data.assign(*source).type());
    ZuCheckRT(!fromData.assign(data).type());
  }
  for (auto factory : {&loaded, &restored, &fromData}) {
    auto fields = factory->fields;
    ZuCheckRT(fields[0]->fmt->number.ndp() == 4);
    ZuCheckRT(fields[0]->ndp == 2 && (fields[0]->props & Prop::Series()));
    ZuCheckRT(fields[1]->fmt->timeFmt == ZfFieldFmt::Unix &&
      (fields[1]->props & Prop::Index()));
    ZuCheckRT(fields[2]->props & Prop::Optional());
    ZuCheckRT(fields[2]->fmt->bytesFmt == ZfFieldFmt::Base64URL && !fields[2]->fmt->omit);
    ZuCheckRT(fields[3]->fmt->flagsDelim == "+");
    ZuCheckRT(fields[4]->fmt->isDefault());
    ZuPtr<ZfVTuple> tuple{static_cast<ZfVTuple *>(factory->alloc())};
    ZuCheckRT(factory->scan(tuple.ptr_(), text) == int(text.length()));
    TestText again;
    factory->print(again, tuple.ptr_());
    ZuCheckRT(again == expected, log_(again));
  }
}

static void fieldTypeIndex()
{
  ZuTestScope(fieldTypeIndex);
  ZfFactory source;
  source.addField(source.addType(UInt32), "count");
  source.addField(source.addType(Int32), "delta");
  source.finish();
  TestText saved;
  ZuCheck(!source.printSchema(saved).type());
  auto pos = saved.find("type: 1,");
  ZuCheck(pos >= 0, log_(saved));
  if (pos < 0) return;
  TestText missing{saved}, misspelled{saved}, extended{saved};
  missing.splice(pos, 8, "");
  misspelled.splice(pos, 1, "x");
  extended.splice(pos, 0, "extra: 42, ");

  auto check = [&saved, &missing, &misspelled, &extended](ZfVSchema &dst) {
    ZuTestScope(check);
    auto valid = [&dst] {
      return dst.fields.length() == 2 &&
	dst.fields[0]->type->code == UInt32 && dst.fields[1]->type->code == Int32;
    };
    ZuCheck(!dst.scanSchema(saved).type() && valid());
    auto storage = dst.data.ptr_();
    auto rejected = [&dst, storage, &valid](ZuCSpan input) {
      return dst.scanSchema(input).is<ZeException>() &&
	dst.data.ptr_() == storage && valid();
    };
    ZuCheck(rejected(missing));
    ZuCheck(rejected(misspelled));
    ZuCheck(!dst.scanSchema(extended).type() && valid());
  };
  ZfVSchema data;
  ZfFactory factory;
  ZuTestCall(check, data);
  ZuTestCall(check, factory);
}

static void schemaErrors()
{
  ZuTestScope(schemaErrors);
  ZfFactory dst;
  ZuCheck(!dst.assign(*ZfSchema<Item>::instance()).type());
  auto storage = dst.data.ptr_();
  auto unchanged = [&dst, storage] {
    return dst.data.ptr_() == storage && dst.lookup("note") == 1;
  };
  ZfFactory empty;
  ZuCheck(!empty.scanSchema("{fields: []}").type() && !empty.fields.length());
  ZuCheck(dst.scanSchema("{}").is<ZeException>() && unchanged());
  ZuCheck(dst.scanSchema("{fields: []} trailing").is<ZeException>() && unchanged());

  char badJSON[] = R"({"fields":[{"id":"bad","type":1}],"types":[],"finished":true})";
  auto parsed = ZfJSON::scan(badJSON);
  ZuCheck(parsed.p<1>());
  auto handler = ZfJSON::handler<ZfSchemaData>((*parsed.p<1>())[0]);
  ZuCheck(handler.valid);
  ZuCheck(loadSchema(handler, dst).is<ZeException>() && unchanged());

  auto corrupt = [&dst, &unchanged](const ZfVSchema &src, auto change) {
    ZmRef<ZfSchemaData> data;
    if (src.saveSchema(data).type()) return false;
    change(*data);
    return dst.loadSchema(ZuMv(data)).is<ZeException>() && unchanged();
  };
  auto quote = ZfSchema<Quote>::instance();
  ZuCheck(corrupt(*quote, [](auto &root) {
    root.definitions[0].definition->fields[0].typeIndex = UINT_MAX;
  }));
  ZuCheck(corrupt(*quote, [](auto &root) { root.definitions[0].schemaIndex = 5; }));
  ZuCheck(corrupt(*quote, [](auto &root) { root.fields[0].text->deflt = "bad"; }));
  ZuCheck(corrupt(*ZfSchema<Orders>::instance(), [](auto &root) {
    root.fields[0].text->deflt = "[bad]";
  }));
  auto order = ZfSchema<Order>::instance();
  ZuCheck(corrupt(*order, [](auto &root) { root.types[0].infoIndex = UINT_MAX; }));
  ZuCheck(corrupt(*order, [](auto &root) {
    auto it = root.enums.citer();
    auto &map = it()->map;
    auto entries = map.entries();
    entries[1].value = entries[0].value;
    map.entries(entries);
  }));
}

static void persist()
{
  ZuTestScope(persist);
  using LoadHeap = Heap<"ZfTupleTest.Load">;
  ZfFactory loaded{LoadHeap::alloc, LoadHeap::free};
  TestText saved;
  {
    auto nestedResult = ZfMkFactory<Row, ZuFacet::Summary>();
    ZuCheck(!nestedResult.type());
    auto &nested = nestedResult.p<0>();
    nested.finish();
    auto srcResult = ZfMkFactory<Item>();
    ZuCheck(!srcResult.type());
    auto &src = srcResult.p<0>();
    auto map = src.addEnum(ZfVFieldEnum_<Side::Map>{});
    auto flags = src.addFlags(ZfVFieldFlags_<Access::Map>{});
    src.addField(src.addType(Int32, Prop::Enum(), {.enum_ = map}), "side");
    src.addField(src.addType(UInt64, Prop::Flags(), {.flags = flags}), "access");
    auto udt = src.addUDT(&nested);
    src.addField(src.addType(UDT, 0, {.udt = udt}), "row")->keys = uint64_t(1)<<63;
    src.addField(src.addType(UDTVec, 0, {.udt = udt}), "rows");
    src.finish();
    ZuCheck(!saveJSON(saved, src).type());
    ZuCheck(saved.find("\"fmt\"") < 0 && saved.find("hasNumberFmt") < 0 &&
      saved.find("hasTimeFmt") < 0);
    TestText input{saved};
    auto parsed = ZfJSON::scan(input);
    ZuCheck(parsed.p<1>());
    auto handler = ZfJSON::handler<ZfSchemaData>((*parsed.p<1>())[0]);
    ZuCheck(handler.valid);
    ZuCheck(!loadSchema(handler, loaded).type() && loaded.data);
  }
  ZuCheck(loaded.fields.length() == 6 && loaded.lookup("note") == 1);
  ZuCheck(loaded.lookupName("text") == 1 && loaded.lookup("rows") == 5);
  ZuCheck(loaded.keyFields.length() == 64 && loaded.keyFields[63][0] == loaded.fields[4]);
  ZuCheck(loaded.fields[4]->type->info.udt == loaded.fields[5]->type->info.udt);
  TestText savedAgain;
  ZuCheck(!saveJSON(savedAgain, loaded).type());
  ZuCheck(saved == savedAgain, log_(savedAgain));
  {
    ZuPtr<ZfVTuple> obj{static_cast<ZfVTuple *>(loaded.alloc())};
    ZuCSpan input = "{id:8,side:Sell,access:Read|Write,row:{name:\"A\",id:7},"
      "rows:[{name:\"B\",id:9}]}";
    ZuCheck(loaded.scan(obj.ptr_(), input) == int(input.length()));
    TestText text;
    loaded.print(text, obj.ptr_());
    ZuCheck(text == "{id: 8, text: \"\", side: Sell, access: Read|Write, "
      "row: {name: \"A\", id: 7}, "
      "rows: [{name: \"B\", id: 9}]}", log_(text));
  }
  ZuCheck(LoadHeap::allocs == 2 && LoadHeap::frees == 2);
  TestText printed;
  ZuCheck(!loaded.printSchema(printed).type());
  ZuCheck(printed.find("fmt:") < 0 && printed.find("hasNumberFmt") < 0 &&
    printed.find("hasTimeFmt") < 0);
  ZfFactory restored;
  ZuCheck(!restored.scanSchema(printed).type());
  ZuCheck(restored.fields.length() == 6);
  for (auto factory : {&loaded, &restored}) {
    auto deflt = ZfVField::cget(ZfVFieldConstant::Deflt);
    ZuCheck(factory->fields[1]->constant.get<String>(deflt, 1) == "memo");
    auto &value = factory->fields[0]->constant;
    ZuCheck(value.get<Int32>(ZfVField::cget(ZfVFieldConstant::Deflt), 0) == 23);
    ZuCheck(value.get<Int32>(ZfVField::cget(ZfVFieldConstant::Minimum), 0) == 1);
    ZuCheck(value.get<Int32>(ZfVField::cget(ZfVFieldConstant::Maximum), 0) == 100);
  }
  ZuCheck(restored.fields[2]->type->info.enum_->scan("Buy") == Side::Buy);
  ZuCheck(restored.fields[3]->type->info.flags->scan("Admin", ZtVFmt{}) == Access::Admin());

  ZfFactory builder;
  {
    auto srcResult = ZfMkFactory<Row>();
    ZuCheck(!srcResult.type());
    auto &src = srcResult.p<0>();
    TestText bytes;
    ZuCheck(!src.printSchema(bytes).type());
    ZuCheck(!builder.scanSchema(bytes).type());
  }
  ZuCheck(!builder.allocFn && builder.data->fields.length() == 3);
  ZuCheck(builder.addField(builder.addType(Bool), "extra"));
  builder.finish();
  ZuCheck(builder.lookup("id") == 0 && builder.lookup("extra") == 3);
  TestText bad;
  ZuCheck(!builder.printSchema(bad).type());
  auto pos = bad.find("type: 0");
  ZuCheck(pos >= 0);
  bad.splice(pos, 7, "type: 99");
  ZuCheck(builder.scanSchema(bad).is<ZeException>() && builder.lookup("id") == 0);

  auto orderResult = ZfMkFactory<Order>();
  ZuCheck(!orderResult.type());
  auto &order = orderResult.p<0>();
  order.finish();
  ZfVSchema maps;
  ZuCheck(!maps.assign(order).type());
  ZuCheck(maps.data->enums.count_() == 1 && maps.data->flags.count_() == 1);
  ZuCheck(!builder.assign(maps).type());
  auto deflt = ZfVField::cget(ZfVFieldConstant::Deflt);
  ZuCheck(builder.fields[0]->constant.get<Int32>(deflt, 0) == Side::Sell);
  ZuCheck(builder.fields[1]->constant.get<UInt64>(deflt, 1) == Access::Read());
  ZfVSchema badMap;
  ZuCheck(!badMap.assign(builder).type());
  badMap.data->fields[0].props |= Prop::Flags();
  ZuCheck(builder.assign(badMap).type() && builder.lookup("side") == 0);

  // Replacing the loaded book destroys Quote's default Order before its schema.
  auto bookResult = ZfMkFactory<Book>();
  ZuCheck(!bookResult.type());
  auto &book = bookResult.p<0>();
  book.finish();
  ZuCheck(!builder.assign(book).type());
  ZuCheck(builder.lookup("quote") == 0);

  auto quoteResult = ZfMkFactory<Quote>();
  ZuCheck(!quoteResult.type());
  auto &quote = quoteResult.p<0>();
  quote.finish();
  ZfVSchema metadata;
  ZuCheck(!metadata.assign(quote).type());
  auto orderData = metadata.fields[0]->type->info.udt->schema;
  ZuCheck(!orderData->allocFn && orderData->lookup("side") == 0);
  ZuCheck(orderData->fields[0]->type->info.enum_->scan("Buy") == Side::Buy);
  ZuCheck(orderData->fields[0]->constant.get<Int32>(deflt, 0) == Side::Sell);
  ZuCheck(!builder.assign(metadata).type());
  auto nested = static_cast<const ZfVTuple *>(builder.fields[0]->constant.get<UDT>(deflt, 0));
  ZuCheck(nested && nested->schema->fields[0]->get.get<Int32>(nested, 0) == Side::Sell);
  ZuCheck(nested && nested->schema->fields[1]->get.get<UInt64>(nested, 1) == Access::Read());
  {
    Quote value{{Side::Sell, Access::Read()}};
    TestText native, runtime;
    ZfSchema<Quote>::instance()->print(native, &value);
    auto row = ZfLocal(&builder);
    builder.fields[0]->set.set<UDT>(row.ptr(), 0, nested);
    builder.print(runtime, row.ptr());
    ZuCheck(native == "{}" && runtime == native, log_(runtime));
    nested->schema->fields[0]->set.set<Int32>(builder.ptr(row.ptr(), 0), 0, Side::Buy);
    runtime.null();
    builder.print(runtime, row.ptr());
    ZuCheck(runtime == "{order: {side: Buy, access: Read}}", log_(runtime));
  }
  auto ordersResult = ZfMkFactory<Orders>();
  ZuCheck(!ordersResult.type());
  auto &orders = ordersResult.p<0>();
  orders.finish();
  ZfVSchema vector;
  ZuCheck(!vector.assign(orders).type());
  ZuCheck(!builder.assign(vector).type());
  const auto items = builder.fields[0]->constant.get<UDTVec>(deflt, 0);
  ZuCheck(items.length() == 2);
  auto first = static_cast<const ZfVTuple *>(static_cast<const void *>(items[0]));
  ZuCheck(first->schema->fields[0]->get.get<Int32>(first, 0) == Side::Buy);
  ZuCheck(!builder.assign(order).type());
  ZuCheck(builder.lookup("side") == 0);
}

static void sharedSchema()
{
  ZuTestScope(sharedSchema);
  auto extraResult = ZfMkFactory<Row>();
  ZuCheck(!extraResult.type());
  auto &extra = extraResult.p<0>();
  extra.finish();
  ZfFactory loaded;
  {
    auto leafResult = ZfMkFactory<Item>();
    ZuCheck(!leafResult.type());
    auto &leaf = leafResult.p<0>();
    leaf.finish();
    ZfFactory branch;
    auto item = branch.addUDT(&leaf);
    branch.addField(branch.addType(UDT, 0, {.udt = item}), "item");
    branch.finish();
    ZfFactory root;
    root.addField(root.addType(UDT, 0, {.udt = root.addUDT(&branch)}), "branch");
    root.addField(root.addType(UDT, 0, {.udt = root.addUDT(&leaf)}), "leaf");
    ZuCheck(!loaded.assign(root).type());
  }
  ZuCheck(loaded.data->udts.length() == 2);
  auto &viaBranch = loaded.data->udts[0]->schema->data->udts[0];
  auto &direct = loaded.data->udts[1];
  ZuCheck(viaBranch.ptr_() == direct.ptr_());
  ZuCheck(direct->schema->lookupName("text") == 1);
  auto meta = direct.ptr_();
  for (unsigned i = 0; i < 64; ++i) loaded.addUDT(&extra);
  loaded.finish();
  ZuCheck(loaded.fields[1]->type->info.udt == meta);
  auto tuple = ZfLocal(&loaded);
  ZuCSpan input = R"({branch:{item:{id:3,text:"A"}},leaf:{id:5,text:"B"}})";
  ZuCheck(loaded.scan(tuple.ptr(), input) == int(input.length()));
  TestText output;
  loaded.print(output, tuple.ptr());
  ZuCheck(output == R"({branch: {item: {id: 3, text: "A"}}, leaf: {id: 5, text: "B"}})",
    log_(output));
}

static void scratchFallback()
{
  ZuTestScope(scratchFallback);
  using ScratchHeap = Heap<"ZfTupleTest.Scratch">;
  ZfFactory runtime{static_cast<ScratchHeap *>(nullptr)};
  auto schema = &runtime;
  schema->addField(schema->addType(String), "name");
  schema->finish();
  auto field = schema->fields[0];
  {
    auto value = ZfLocal(schema);
    ZuCheck(value->schema == schema && !ScratchHeap::allocs);
  }

  // Add trailing storage so the tuple exceeds the stack budget.
  schema->size += ZmStackAvail()>>1;
  {
    auto value = ZfLocal(schema);
    field->set.set<String>(value, 0, "heap scratch value");
    const ZfVTuple *src = value;
    auto copy = ZfLocalTupleCp(src);
    auto move = ZfLocalTupleMv(value.ptr());
    ZuCheck(field->get.get<String>(move.ptr(), 0) == "heap scratch value");
    ZuCheck(field->get.get<String>(copy.ptr(), 0) == "heap scratch value");
    ZuCheck(!field->get.get<String>(src, 0));
    ZuCheck(ScratchHeap::allocs == 3 && ScratchHeap::allocated == 3 * schema->size);
    ZuCheck(!ScratchHeap::frees);
  }
  ZuCheck(ScratchHeap::frees == 3 && ScratchHeap::freed == ScratchHeap::allocated);
}

static uint64_t fieldBuffers(bool total = false)
{
  uint64_t count = 0;
  Ztc::HeapMgr::all([&count, total](Ztc::Heap *heap) {
    if (heap->telKey().p<0>() != "ZfStruct.VArray") return;
    Ztc::HeapTelemetry data;
    heap->telemetry(data);
    count += total ? data.cacheAllocs + data.heapAllocs : data.allocated();
  });
  return count;
}

static void nested()
{
  ZuTestScope(nested);
  RootHeap rootHeap;
  NestedHeap branchFieldHeap;
  ZfFactory leaf{&branchFieldHeap}, branch{&branchFieldHeap}, root{&rootHeap};
  leaf.addField(leaf.addType(String), "text");
  leaf.addField(leaf.addType(UInt128), "id");
  leaf.finish();
  branch.addField(branch.addType(Bool), "enabled");
  branch.addField(branch.addType(UDT, 0, {.udt = branch.addUDT(&leaf)}), "leaf");
  branch.finish();
  root.addField(root.addType(UDT, 0, {.udt = root.addUDT(&branch)}), "branch");
  root.finish();

  auto before = fieldBuffers();
  auto src = static_cast<ZfVTuple *>(root.alloc());
  ZuPtr<ZfVTuple> dst{static_cast<ZfVTuple *>(root.alloc())};
  ZuCheck(RootHeap::allocs == 2 && RootHeap::allocated == 2 * root.size);
  auto b = static_cast<ZfVTuple *>(root.ptr(src, 0));
  auto l = static_cast<ZfVTuple *>(branch.ptr(b, 1));
  ZuCheck(b->schema == &branch && l->schema == &leaf);
  branch.fields[0]->set.set<Bool>(b, 0, true);
  leaf.fields[0]->set.set<String>(l, 0, "nested buffer owned by the leaf");
  leaf.fields[1]->set.set<UInt128>(l, 1, 42);
  auto branchField = root.fields[0];
  branchField->set.set<UDT>(dst.ptr_(), 0, b);
  leaf.fields[0]->set.set<String>(l, 0, "changed");
  root.free(src);
  ZuCheck(RootHeap::frees == 1 && RootHeap::freed == root.size);
  ZuCheck(fieldBuffers() > before);

  auto copy = static_cast<const ZfVTuple *>(branchField->get.get<UDT>(dst.ptr_(), 0));
  auto nested = static_cast<const ZfVTuple *>(branch.fields[1]->get.get<UDT>(copy, 1));
  ZuCheck(copy == root.ptr(dst.ptr_(), 0) && nested == branch.ptr(copy, 1));
  ZuCheck(leaf.fields[0]->get.get<String>(nested, 0) == "nested buffer owned by the leaf");
  ZuCheck(leaf.fields[1]->get.get<UInt128>(nested, 1) == 42);
  TestText text;
  root.print(text, dst.ptr_(), ZtVFmt{});
  auto restored = static_cast<ZfVTuple *>(root.alloc());
  ZuCheck(root.scan(restored, text, ZtVFmt{}) == int(text.length()));
  TestText roundTrip;
  root.print(roundTrip, restored, ZtVFmt{});
  ZuCheck(roundTrip == text);
  auto restoredBranch = branchField->get.get<UDT>(restored, 0);
  auto restoredLeaf = branch.fields[1]->get.get<UDT>(restoredBranch, 1);
  ZuCheck(branch.fields[0]->get.get<Bool>(restoredBranch, 0));
  ZuCheck(leaf.fields[0]->get.get<String>(restoredLeaf, 0) == "nested buffer owned by the leaf");
  ZuCheck(leaf.fields[1]->get.get<UInt128>(restoredLeaf, 1) == 42);
  ZuCheck(!NestedHeap::allocs && !NestedHeap::frees);
  root.free(restored);
  auto live = fieldBuffers();
  {
    auto local = ZfLocalCp(&root, dst.ptr_());
    ZuCheck(local.ptr() != dst.ptr_() && fieldBuffers() > live);
  }
  ZuCheck(fieldBuffers() == live && !NestedHeap::frees);
  dst = ZuPtr<ZfVTuple>{};
  ZuCheck(RootHeap::allocs == RootHeap::frees && RootHeap::allocated == RootHeap::freed);
  ZuCheck(fieldBuffers() == before);
}

static void ownedElements()
{
  ZuTestScopeRT(ownedElements);
  RootHeap rootHeap;
  NestedHeap nestedHeap;
  ZfFactory leaf{&nestedHeap}, point{&nestedHeap}, drawing{&rootHeap};
  leaf.addField(leaf.addType(String), "text");
  leaf.finish();
  point.addField(point.addType(Int32), "a");
  point.addField(point.addType(Int32), "b");
  point.addField(point.addType(Int32), "hidden", Prop::Hidden());
  point.addField(point.addType(UDT, 0, {.udt = point.addUDT(&leaf)}), "leaf");
  point.finish();
  auto meta = drawing.addUDT(&point);
  ZuCheckRT(!drawing.data->types.length() && !drawing.data->fields.length());
  drawing.addField(drawing.addType(UDT, 0, {.udt = meta}), "point");
  drawing.addField(drawing.addType(UDTVec, 0, {.udt = meta}), "points");
  for (unsigned i = 0; i < 64; ++i) {
    drawing.addUDT(&leaf);
    TestText id;
    id << "hidden" << ZuBox<unsigned>{i};
    drawing.addField(drawing.addType(UInt64), id, Prop::Hidden());
  }
  drawing.finish();
  auto scalar = drawing.fields[0];
  auto vector = drawing.fields[1];
  ZuCheckRT(scalar->type->info.udt == meta && vector->type->info.udt == meta);
  ZuCheckRT(drawing.lookup("point") == 0 && drawing.lookup("points") == 1);
  auto buffers = fieldBuffers();
  ZuPtr<ZfVTuple> src{static_cast<ZfVTuple *>(drawing.alloc())};
  ZuPtr<ZfVTuple> dst{static_cast<ZfVTuple *>(drawing.alloc())};
  auto inlinePoint = static_cast<ZfVTuple *>(drawing.ptr(src.ptr_(), 0));
  auto inlineLeaf = static_cast<ZfVTuple *>(point.ptr(inlinePoint, 3));
  auto value = [&point](const void *o, unsigned i) {
    return point.fields[i]->get.get<Int32>(o, i);
  };
  auto offset = drawing.offsets[1];
  auto storage = drawing.ptr(src.ptr_(), 1);
  auto a = point.fields[0];
  auto b = point.fields[1];
  auto hidden = point.fields[2];
  a->set.set<Int32>(inlinePoint, 0, 1);
  b->set.set<Int32>(inlinePoint, 1, 2);
  hidden->set.set<Int32>(inlinePoint, 2, 3);
  leaf.fields[0]->set.set<String>(inlineLeaf, 0, "owned nested payload");

  auto allocated = NestedHeap::allocs;
  auto freed = NestedHeap::frees;
  auto text = ZuCSpan{"{point:{a:7}}"};
  ZuCheckRT(drawing.scan(src.ptr_(), text, ZtVFmt{}) == int(text.length()));
  text = "{point:{}}";
  ZuCheckRT(drawing.scan(src.ptr_(), text, ZtVFmt{}) == int(text.length()));
  ZuCheckRT(drawing.ptr(src.ptr_(), 0) == inlinePoint && point.ptr(inlinePoint, 3) == inlineLeaf);
  ZuCheckRT(value(inlinePoint, 0) == 7 && value(inlinePoint, 1) == 2 &&
    value(inlinePoint, 2) == 3);
  ZuCheckRT(NestedHeap::allocs == allocated && NestedHeap::frees == freed);

  auto view = vector->get.get<UDTVec>(src.ptr_(), 1);
  ZuCheckRT(view.writable());
  view[0] = inlinePoint;
  auto first = static_cast<const void *>(view[0]);
  ZuCheckRT(first != inlinePoint && value(first, 0) == 7);
  ZuCheckRT(NestedHeap::allocs == allocated + 1);
  auto copiedView = view;
  copiedView[3] = first;
  ZuCheckRT(copiedView.length() == 4 && drawing.offsets[1] == offset);
  ZuCheckRT(drawing.ptr(src.ptr_(), 0) == inlinePoint && drawing.ptr(src.ptr_(), 1) == storage);
  auto tail = static_cast<const void *>(copiedView[3]);
  ZuCheckRT(tail != first && value(tail, 0) == 7);
  auto gap1 = static_cast<const ZfVTuple *>(static_cast<const void *>(copiedView[1]));
  auto gap2 = static_cast<const ZfVTuple *>(static_cast<const void *>(copiedView[2]));
  ZuCheckRT(gap1 != gap2 && gap1->schema == &point && gap2->schema == &point);
  ZuCheckRT(value(gap1, 0) == 0 && value(gap2, 0) == 0);
  ZuCheckRT(NestedHeap::allocs == allocated + 4);

  auto bufferAllocs = fieldBuffers(true);
  auto ro = vector->get.get<UDTVec>(static_cast<const ZfVTuple *>(src.ptr_()), 1);
  auto owners = static_cast<const ZfFactory::Owners *>(drawing.ptr(src.ptr_(), 1));
  ZuCheckRT(!ro.writable() && ro.length() == owners->length());
  for (unsigned i = 0; i < ro.length(); ++i)
    ZuCheckRT(ro[i] == (*owners)[i].ptr_());
  ZuCheckRT(NestedHeap::allocs == allocated + 4 && fieldBuffers(true) == bufferAllocs);
  vector->set.scan<UDTVec>(src.ptr_(), 1, "[{a:11}]", vector, ZtVFmt{});
  ZuCheckRT(ro[0] == first && ro[3] == tail && value(first, 0) == 11);
  ZuCheckRT(value(first, 1) == 2 && value(first, 2) == 3 && value(tail, 0) == 7);
  ZuCheckRT(NestedHeap::allocs == allocated + 4 && NestedHeap::frees == freed);
  vector->set.scan<UDTVec>(src.ptr_(), 1, "[{a:11},{},{},{},{a:5}]", vector, ZtVFmt{});
  ro = vector->get.get<UDTVec>(static_cast<const ZfVTuple *>(src.ptr_()), 1);
  ZuCheckRT(ro.length() == 5 && ro[0] == first && ro[3] == tail && value(ro[4], 0) == 5);
  ZuCheckRT(NestedHeap::allocs == allocated + 5);
  vector->set.scan<UDTVec>(src.ptr_(), 1, "[{a:99}, {a:5]]", vector, ZtVFmt{});
  ZuCheckRT(value(first, 0) == 11 && NestedHeap::allocs == allocated + 5);

  vector->set.set<UDTVec>(dst.ptr_(), 1, ro);
  auto clone = src->copy();
  *dst = *clone;
  auto destView = vector->get.get<UDTVec>(dst.ptr_(), 1);
  ZuCheckRT(destView.length() == 5 && destView[0] != first);
  auto beforeMove = NestedHeap::allocs;
  auto movedPoint = static_cast<const void *>(destView[0]);
  auto moved = dst->move();
  ZuCheckRT(dst->schema == &drawing && moved->schema == &drawing);
  ZuCheckRT(!vector->get.get<UDTVec>(dst.ptr_(), 1).length());
  *dst = ZuMv(*moved);
  destView = vector->get.get<UDTVec>(dst.ptr_(), 1);
  ZuCheckRT(destView[0] == movedPoint && NestedHeap::allocs == beforeMove);
  ZuCheckRT(!vector->get.get<UDTVec>(moved.ptr_(), 1).length());
  moved = nullptr;
  clone = nullptr;
  src = ZuPtr<ZfVTuple>{};
  ZuCheckRT(value(destView[0], 0) == 11 && value(destView[4], 0) == 5);
  auto copiedLeaf = point.fields[3]->get.get<UDT>(static_cast<const void *>(destView[0]), 3);
  ZuCheckRT(leaf.fields[0]->get.get<String>(copiedLeaf, 0) == "owned nested payload");
  ZfVTuple::assign(dst.ptr_(), dst.ptr_());
  destView = vector->get.get<UDTVec>(dst.ptr_(), 1);
  ZuCheckRT(destView.length() == 5 && value(destView[0], 0) == 11);
  text = "{points:[{b:17}]}";
  ZuCheckRT(drawing.scan(dst.ptr_(), text, ZtVFmt{}) == int(text.length()));
  ZuCheckRT(value(destView[0], 0) == 11 && value(destView[0], 1) == 17);
  vector->set.set<UDTVec>(dst.ptr_(), 1, {});
  ZuCheckRT(!vector->get.get<UDTVec>(dst.ptr_(), 1).length());
  ZtVFmt fmt;
  fmt.udtOpen = "<";
  fmt.udtClose = ">";
  fmt.keyDelim = "=";
  fmt.kvDelim = ";;";
  fmt.vecOpen = "(";
  fmt.vecClose = ")";
  fmt.vecDelim = "|";
  text = "<points=(<a=7;;leaf=<text=\"nested\">>)>";
  ZuCheckRT(drawing.scan(dst.ptr_(), text, fmt) == int(text.length()));
  destView = vector->get.get<UDTVec>(dst.ptr_(), 1);
  ZuCheckRT(destView.length() == 1 && value(destView[0], 0) == 7);
  copiedLeaf = point.fields[3]->get.get<UDT>(static_cast<const void *>(destView[0]), 3);
  ZuCheckRT(leaf.fields[0]->get.get<String>(copiedLeaf, 0) == "nested");
  TestText rendered;
  drawing.print(rendered, dst.ptr_(), fmt);
  ZuCheckRT(rendered ==
    "<point= <a= 7;; b= 2;; leaf= <text= \"owned nested payload\">>;; "
    "points= (<a= 7;; b= 0;; leaf= <text= \"nested\">>)>");
  dst = ZuPtr<ZfVTuple>{};
  ZuCheckRT(RootHeap::allocs == RootHeap::frees &&
    RootHeap::allocated == RootHeap::freed);
  ZuCheckRT(NestedHeap::allocs == NestedHeap::frees &&
    NestedHeap::allocated == NestedHeap::freed);
  ZuCheckRT(fieldBuffers() == buffers);
}

static void failedInit()
{
  ZuTestScope(failedInit);
  Heap<"ZfTupleTest.InitRoot"> rootHeap;
  Heap<"ZfTupleTest.InitNested"> nestedHeap;
  using RHeap = decltype(rootHeap);
  using NHeap = decltype(nestedHeap);
  ZfFactory nested{&nestedHeap}, root{&rootHeap};
  nested.addField(nested.addType(String), "name");
  nested.finish();
  auto meta = root.addUDT(&nested);
  auto type = root.addType(UDTVec, 0, {.udt = meta});
  root.addField(type, "first");
  root.addField(type, "second");
  root.addField(type, "third");
  root.finish();
  auto buffers = fieldBuffers();
  auto block = RHeap::alloc(root.size);
  const void *created[2]{};
  unsigned calls = 0;
  struct Failure { };
  bool caught = false;
  try {
    ZfTupleTest::construct(block, root, [&nested, &calls, &created](void *p, const auto *type) {
      auto i = calls++;
      if (i == 2) throw Failure{};
      ZfTupleTest::init(p, type);
      ZuPtr<ZfVTuple> obj{static_cast<ZfVTuple *>(nested.alloc())};
      nested.fields[0]->set.set<String>(obj.ptr_(), 0, "buffer owned by completed field");
      created[i] = obj.ptr_();
      static_cast<ZfFactory::Owners *>(p)->push(ZuMv(obj));
    });
  } catch (const Failure &) {
    caught = true;
  }
  RHeap::free(block, root.size);
  ZuCheck(caught && calls == 3);
  ZuCheck(NHeap::allocs == 2 && NHeap::frees == 2 && NHeap::allocated == NHeap::freed);
  ZuCheck(NHeap::firstFreed == created[1] && NHeap::lastFreed == created[0]);
  ZuCheck(RHeap::allocs == RHeap::frees && RHeap::allocated == RHeap::freed);
  ZuCheck(fieldBuffers() == buffers);
}

static constexpr const char *abortModes[] = {
  "--absent-udt", "--absent-udt-vec", "--absent-enum", "--absent-flags", "--both-maps",
  "--noninteger-enum", "--noninteger-flags", "--udt-conflict", "--merged-conflict",
  "--merged-noninteger", "--merged-absent", "--field-absent-udt-vec", "--null-element",
  "--foreign-element", "--foreign-copy", "--foreign-move", "--foreign-scratch"
};

static int abortCase(ZuCSpan mode)
{
  ZfFactory schema;
  if (mode == "--absent-udt") schema.addType(UDT);
  else if (mode == "--absent-udt-vec") schema.addType(UDTVec);
  else if (mode == "--absent-enum") schema.addType(Int32, Prop::Enum());
  else if (mode == "--absent-flags") schema.addType(UInt32Vec, Prop::Flags());
  else if (mode == "--both-maps") schema.addType(Int32, Prop::Enum() | Prop::Flags());
  else if (mode == "--noninteger-enum") {
    auto map = schema.addEnum(ZfVFieldEnum_<Side::Map>{});
    schema.addType(Float, Prop::Enum(), {.enum_ = map});
  } else if (mode == "--noninteger-flags") {
    auto map = schema.addFlags(ZfVFieldFlags_<Access::Map>{});
    schema.addType(StringVec, Prop::Flags(), {.flags = map});
  } else if (mode == "--udt-conflict") {
    ZfFactory nested;
    nested.finish();
    schema.addType(UDT, Prop::Enum(), {.udt = schema.addUDT(&nested)});
  } else if (mode == "--merged-conflict") {
    auto map = schema.addEnum(ZfVFieldEnum_<Side::Map>{});
    auto type = schema.addType(Int32, Prop::Enum(), {.enum_ = map});
    schema.addField(type, "conflict", Prop::Flags());
  } else if (mode == "--merged-noninteger") {
    schema.addField(schema.addType(FloatVec), "invalid", Prop::Enum());
  } else if (mode == "--merged-absent") {
    schema.addField(schema.addType(Int32), "no-map", Prop::Enum());
  } else if (mode == "--field-absent-udt-vec") {
    ZfVFieldType type{UDTVec, 0, {.udt = nullptr}};
    schema.addField(&type, "no-schema");
  } else if (mode == "--foreign-copy" || mode == "--foreign-move" ||
      mode == "--foreign-scratch") {
    ZfFactory other;
    schema.finish();
    other.finish();
    ZuPtr<ZfVTuple> dst{static_cast<ZfVTuple *>(schema.alloc())};
    ZuPtr<ZfVTuple> src{static_cast<ZfVTuple *>(other.alloc())};
    if (mode == "--foreign-copy") *dst = *src;
    else if (mode == "--foreign-move") *dst = ZuMv(*src);
    else {
      auto copy = ZfLocalCp(&schema, src.ptr_());
    }
  } else {
    ZfFactory nested, foreign;
    nested.finish();
    foreign.finish();
    if (!schema.addField(schema.addType(UDTVec, 0, {.udt = schema.addUDT(&nested)}), "items"))
      return 2;
    schema.finish();
    ZuPtr<ZfVTuple> dst{static_cast<ZfVTuple *>(schema.alloc())};
    auto field = schema.fields[0];
    if (mode == "--null-element") {
      const void *invalid[] = {nullptr};
      field->set.set<UDTVec>(dst.ptr_(), 0, ZfStruct_::UDTVec{invalid});
    } else if (mode == "--foreign-element") {
      ZuPtr<ZfVTuple> src{static_cast<ZfVTuple *>(foreign.alloc())};
      auto view = field->get.get<UDTVec>(dst.ptr_(), 0);
      view[0] = src.ptr_();
    } else {
      return 2;
    }
  }
  return 0;
}

static void aborts(const char *exe)
{
  ZuTestScopeRT(aborts);
  for (auto mode : abortModes) {
#ifdef _WIN32
    const char *args[] = {exe, mode, nullptr};
    auto status = _spawnv(_P_WAIT, exe, args);
    ZuCheckRT(status == 3, log_(mode));
#else
    auto pid = fork();
    if (!pid) {
      execl(exe, exe, mode, nullptr);
      _exit(127);
    }
    if (pid < 0) {
      ZuCheckRT(false, log_(mode));
      continue;
    }
    int status = 0;
    pid_t waited;
    do waited = waitpid(pid, &status, 0); while (waited < 0 && errno == EINTR);
    ZuCheckRT(waited == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT, log_(mode));
#endif
  }
}

} // TupleTest

int main(int argc, char **argv)
{
  if (argc == 2)
    for (auto mode : TupleTest::abortModes)
      if (ZuCSpan{argv[1]} == mode) return TupleTest::abortCase(mode);
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(TupleTest::typed);
  ZuTestCall(TupleTest::scratch);
  ZuTestCall(TupleTest::scratchFallback);
  ZuTestCall(TupleTest::typedNested);
  ZuTestCall(TupleTest::nestedFacet);
  ZuTestCall(TupleTest::mkFactory);
  ZuTestCall(TupleTest::invalidSchema);
  ZuTestCall(TupleTest::timeDefaults);
  ZuTestCall(TupleTest::booleanDefaults);
  ZuTestCall(TupleTest::schemaData);
  ZuTestCall(TupleTest::formats);
  ZuTestCall(TupleTest::fieldTypeIndex);
  ZuTestCall(TupleTest::schemaErrors);
  ZuTestCall(TupleTest::persist);
  ZuTestCall(TupleTest::sharedSchema);
  ZuTestCall(TupleTest::scalarUpdate);
  ZuTestCall(TupleTest::typedLifetime);
  ZuTestCall(TupleTest::scalars);
  ZuTestCall(TupleTest::maps);
  ZuTestCall(TupleTest::builder);
  ZuTestCall(TupleTest::nested);
  ZuTestCall(TupleTest::ownedElements);
  ZuTestCall(TupleTest::failedInit);
  ZuTestCall(TupleTest::aborts, argv[0]);
}
