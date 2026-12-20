//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZfCf.hh>
#include <zof/ZfCSV.hh>
#include <zof/ZfTuple.hh>

using namespace ZuTestUtil;

using TestText = ZtString<ZtStringHeapID<"ZfVectorTest.Text">>;
template <typename T> using TestArray = ZtArray<T, ZtArrayHeapID<"ZfVectorTest.Array">>;

namespace VectorTest {

struct Row {
  using Bytes = TestArray<uint8_t>;

  int128_t		i = 0;
  uint128_t		u = 0;
  TestArray<TestText>	cstrings, strings;
  TestArray<Bytes>	bytes;
  TestArray<int8_t>	i8;
  TestArray<uint8_t>	u8;
  TestArray<int16_t>	i16;
  TestArray<uint16_t>	u16;
  TestArray<int32_t>	i32;
  TestArray<uint32_t>	u32;
  TestArray<int64_t>	i64;
  TestArray<uint64_t>	u64;
  TestArray<int128_t>	i128;
  TestArray<uint128_t>	u128;
  TestArray<double>	reals;
  TestArray<ZuDecimal>	fixed;
  TestArray<ZuDecimal>	decimal;
  TestArray<ZuTime>	time;
  TestArray<ZuDateTime>	dateTime;
  unsigned		namesSets = 0;

  const auto &names() const { return cstrings; }
  void names(const auto &v) {
    ++namesSets;
    decltype(cstrings) copy;
    copy.size(v.length());
    for (unsigned i = 0; i < v.length(); ++i)
      copy.push(static_cast<const char *>(v[i]));
    cstrings = ZuMv(copy);
  }
};

ZfStruct(, (Row, Cf, CSV),
  (i,,				Int128),
  (u,,				UInt128),
  ((names, Fn), (Mutable),	CStringVec),
  (strings,	(Mutable),	StringVec),
  (bytes,	(Mutable),	BytesVec),
  (i8,		(Mutable),	Int8Vec),
  (u8,		(Mutable),	UInt8Vec),
  (i16,		(Mutable),	Int16Vec),
  (u16,		(Mutable),	UInt16Vec),
  (i32,		(Mutable),	Int32Vec),
  (u32,		(Mutable),	UInt32Vec),
  (i64,		(Mutable),	Int64Vec),
  (u64,		(Mutable),	UInt64Vec),
  (i128,	(Mutable),	Int128Vec),
  (u128,	(Mutable),	UInt128Vec),
  (reals,	(Mutable),	FloatVec),
  (fixed,	(Mutable),	DecimalVec),
  (decimal,	(Mutable),	DecimalVec),
  (time,	(Mutable),	TimeVec),
  (dateTime,	(Mutable),	DateTimeVec));

static Row values()
{
  Row r;
  r.i = -(int128_t(1)<<100) - 1;
  r.u = (uint128_t(1)<<127) + 1;
  r.cstrings = {"one", "two, three"};
  r.strings = {"a;b", "", "a\"b"};
  r.bytes = {{0xff}, {0, 0xff}, {0x81, 2, 3}};
  r.i8 = {-12, 34};
  r.u8 = {12, 234, 2, 3, 4, 5, 6, 7, 8, 9};
  r.i16 = {-1234, 56};		r.u16 = {12, 54321};
  r.i32 = {-123456, 78};	r.u32 = {12, 3456789012U};
  r.i64 = {-(int64_t(1)<<56), 9};
  r.u64 = {7, uint64_t(1)<<63};
  r.i128 = {r.i, 7};		r.u128 = {7, r.u};
  r.reals = {-1.25, 4.5};
  r.fixed = {ZuDecimal{-2.5}, ZuDecimal{3.75}};
  r.decimal = {ZuDecimal{"-3.125"}, ZuDecimal{"4.25"}};
  r.time = {ZuTime{1710000000, 125000000}, ZuTime{1710003600, 250000000}};
  r.dateTime = {ZuDateTime{r.time[1]}, ZuDateTime{r.time[0]}};
  return r;
}

static void check(const Row &r, const Row &expected)
{
  ZuTestScopeRT(check);
  ZuUnroll::all<ZuActiveFields<Row>>([&r, &expected]<typename Field>() {
    ZuCheckRT(Field::get(r) == Field::get(expected), log_(Field::id()));
  });
}

template <unsigned Code, typename View>
static void indexed(const ZfVField *field, void *row, unsigned i, View src)
{
  ZuTestScopeRT(indexed);
  auto view = field->get.get<Code>(row, i);
  ZuCheckRT(view.writable() && view.length() == 0, log_(field->id));
  view[0] = src[1].get();
  ZuCheckRT(view.length() == 1 && ZuEquals(view[0].get(), src[1].get()), log_(field->id));
  if (view.length() != 1) return;
  view[0] = src[0].get();
  ZuCheckRT(view.length() == 1 && ZuEquals(view[0].get(), src[0].get()), log_(field->id));
  auto copied = view;
  copied[1] = copied[0].get();
  ZuCheckRT(copied.length() == 2 && ZuEquals(copied[1].get(), src[0].get()), log_(field->id));
  copied[4] = src[1].get();
  ZuCheckRT(copied.length() == 5 && ZuEquals(copied[4].get(), src[1].get()), log_(field->id));

  auto read = field->get.get<Code>(static_cast<const void *>(row), i);
  ZuCheckRT(!read.writable() && read.length() == 5, log_(field->id));
  read[0] = src[1].get();
  ZuCheckRT(ZuEquals(read[0].get(), src[0].get()), log_(field->id));
  unsigned count = 0;
  for (auto elem : read) {
    if (count == 4) ZuCheckRT(ZuEquals(elem.get(), src[1].get()), log_(field->id));
    ++count;
  }
  ZuCheckRT(count == 5, log_(field->id));

  field->set.set<Code>(row, i, View{});
  ZuCheckRT(field->get.get<Code>(row, i).length() == 0, log_(field->id));
  auto deflt = field->constant.get<Code>(ZfVField::cget(ZfVFieldConstant::Deflt), i);
  ZuCheckRT(!deflt.writable() && deflt.length() == 0, log_(field->id));
}

struct FlagsRow {
  TestArray<uint8_t>	flags;
  TestArray<uint8_t>	bytes;
};
ZfStruct(, FlagsRow,
  (flags, (Mutable),	BoolVec),
  (bytes, (Mutable),	UInt8Vec));

static void booleans()
{
  ZuTestScopeRT(booleans);
  using namespace ZfFieldTC;
  FlagsRow row{{0, 2, 254, 255}, {0, 2, 254, 255}};
  auto field = ZfVFields<FlagsRow>()[0];
  auto src = field->get.get<BoolVec>(&row, 0);
  ZuCheckRT(src[1].get() == 2 && src[2].get() == 254 && src[3].get() == 255);
  using Tuple = ZfTuple<FlagsRow>;
  Tuple tuple;
  auto fields = ZfVFields<Tuple>();
  ZuTestCallRT(indexed<BoolVec>, fields[0], &tuple, 0, src);
  fields[0]->set.set<BoolVec>(&tuple, 0, src);
  TestText text;
  fields[0]->get.print<BoolVec>(text, &tuple, 0, fields[0], ZtVFmt{});
  FlagsRow dest;
  field->set.scan<BoolVec>(&dest, 0, text, field, ZtVFmt{});
  ZuCheckRT(dest.flags == (TestArray<uint8_t>{0, 1, 1, 255}), log_(text));
  auto numeric = ZfVFields<FlagsRow>()[1];
  numeric->set.scan<UInt8Vec>(&dest, 1, "[0,2,254,255]", numeric, ZtVFmt{});
  ZuCheckRT(dest.bytes == row.bytes && row.flags == row.bytes);
}

static void fields()
{
  ZuTestScopeRT(fields);
  Row src = values(), dst;
  using Tuple = ZfTuple<Row>;
  Tuple typedRow;
  auto typedFields = ZfVFields<Tuple>();
  ZfFactory schema;
  for (auto field : ZfVFields<Row>())
    schema.addField(schema.addType(field->type->code), field->id, field->props);
  schema.finish();
  auto tuple = schema.alloc();
  ZtVFmt fmt;
  ZuUnroll::all<ZuActiveFields<Row>>([
    &src, &dst, &typedRow, typedFields, &fmt, &schema, tuple
  ]<typename Field>() {
    constexpr unsigned code = Field::Code;
    constexpr unsigned i = ZuTypeIndex<Field, ZuActiveFields<Row>>{};
    ZfVField field{Field{}};
    TestText text;
    field.get.print<code>(text, &src, i, &field, fmt);
    using Print = Field::Type::template Print<>;
    TestText typed;
    typed << Print{Field::get(src)};
    ZuCheckRT(text == typed, log_(Field::id(), " ", text, " / ", typed));
    if constexpr (code == ZfFieldTC::Int128)
      ZuCheckRT(text == "-1267650600228229401496703205377");
    if constexpr (code == ZfFieldTC::UInt128)
      ZuCheckRT(text == "170141183460469231731687303715884105729");
    auto slot = schema.fields[i];
    if constexpr (ZfFieldTC::IsVec<code>{}) {
      auto input = field.get.get<code>(static_cast<const Row *>(&src), i);
      ZuTestCallRT(indexed<code>, &field, &dst, i, input);
      ZuTestCallRT(indexed<code>, typedFields[i], &typedRow, i, input);
      ZuTestCallRT(indexed<code>, slot, tuple, i, input);
    }
    auto namesSets = dst.namesSets;
    field.set.scan<code>(&dst, i, text, &field, fmt);
    ZuCheckRT(dst.namesSets == namesSets, log_(Field::id()));
    ZuCheckRT(Field::get(dst) == Field::get(src), log_(Field::id(), " ", text));
    slot->set.set<code>(tuple, i, field.get.get<code>(&dst, i));
    if constexpr (ZfFieldTC::IsVec<code>{}) {
      field.set.scan<code>(&dst, i, "[]", &field, fmt);
      ZuCheckRT(Field::get(dst) == Field::get(src), log_(Field::id()));
      // Assign from a view of the tuple's own storage.
      slot->set.set<code>(tuple, i, slot->get.get<code>(tuple, i));
    }
    TestText stored;
    slot->get.print<code>(stored, tuple, i, slot, fmt);
    ZuCheckRT(stored == typed, log_(Field::id(), " ", stored, " / ", typed));
  });
  schema.free(tuple);
}

struct ScanRow {
  TestArray<int32_t>	items{2, 3, 4};
  TestArray<int32_t>	whole{8, 9};
  TestArray<int32_t>	readonly{6};
  unsigned		sets = 0;

  const auto &values() const { return items; }
  void values(const ZfStruct_::Int32Vec &v) {
    ++sets;
    TestArray<int32_t> copy;
    copy.size(v.length());
    v.all([&copy](int32_t elem) { copy.push(elem); });
    items = ZuMv(copy);
  }
};

ZfStruct(, ScanRow,
  ((values, Fn), (Mutable),	Int32Vec),
  (whole,,			Int32Vec),
  ((readonly, Rd),,		Int32Vec));

struct SepFmt : ZtFmt::Default {
  static constexpr ZuCSpan VecOpen() { return "("; }
  static constexpr ZuCSpan VecDelim() { return ";"; }
  static constexpr ZuCSpan VecClose() { return ")"; }
  static constexpr ZuCSpan UDTOpen() { return "<"; }
  static constexpr ZuCSpan UDTClose() { return ">"; }
};

static void scanVectors()
{
  ZuTestScopeRT(scanVectors);
  using namespace ZfFieldTC;
  ScanRow row;
  auto schema = ZfSchema<ScanRow>::instance();
  auto field = schema->fields[0];
  auto scan = [&row, field](ZuCSpan text, const ZtVFmt &fmt = {}) {
    field->set.scan<Int32Vec>(&row, 0, text, field, fmt);
  };
  scan("[1,2]");
  ZuCheckRT((row.items == TestArray<int32_t>{1, 2, 4}));
  scan("\t[ \n ] ");
  scan("10,11");
  ZuCheckRT((row.items == TestArray<int32_t>{1, 2, 4}));
  row.items = {2, 3, 4};
  ZuCSpan record = "{values:[ 1,\t2 ]}";
  ZuCheckRT(schema->scan(&row, record, ZtFmt::Default{}) == int(record.length()));
  ZuCheckRT((row.items == TestArray<int32_t>{1, 2, 4}));
  scan(" \n( 5;\t6 ;\n7; 8 )", SepFmt{});
  ZuCheckRT((row.items == TestArray<int32_t>{5, 6, 7, 8}));
  TestText text;
  field->get.print<Int32Vec>(text, &row, 0, field, SepFmt{});
  ZuCheckRT(text == "(5; 6; 7; 8)");
  scan("[9,10");
  ZuCheckRT((row.items == TestArray<int32_t>{9, 6, 7, 8}));
  scan("[10,11}");
  ZuCheckRT((row.items == TestArray<int32_t>{9, 6, 7, 8}));
  ZuCheckRT(row.sets == 0);

  auto whole = schema->fields[1];
  auto read = whole->get.get<Int32Vec>(&row, 1);
  ZuCheckRT(!read.writable());
  read[0] = 20;
  ZuCheckRT(row.whole[0] == 8);
  whole->set.scan<Int32Vec>(&row, 1, "[1,2]", whole, ZtFmt::Default{});
  ZuCheckRT((row.whole == TestArray<int32_t>{1, 2}));
  whole->set.scan<Int32Vec>(&row, 1, "[ 1,  2 ]", whole, {});
  text.null();
  whole->get.print<Int32Vec>(text, &row, 1, whole, {});
  ZuCheckRT(text == "[1, 2]");
  whole->set.scan<Int32Vec>(&row, 1, "[]", whole, {});
  ZuCheckRT(!row.whole.length());

  auto writable = field->get.get<Int32Vec>(&row, 0);
  writable[5] = 42;
  ZuCheckRT((row.items == TestArray<int32_t>{9, 6, 7, 8, ZuCmp<int32_t>::null(), 42}));
  ZuCheckRT(writable.length() == 6 && row.sets == 0);

  auto readonly = schema->fields[2];
  auto ro = readonly->get.get<Int32Vec>(&row, 2);
  ZuCheckRT(!ro.writable());
  ro[0] = 20;
  ZuCheckRT(row.readonly[0] == 6);
}

struct Child {
  int32_t	v = 1;
  int32_t	kept = 9;
};

ZfStruct(, Child, (v,, Int32), (kept,, Int32));

struct ChildRow {
  TestArray<Child>	items;
  TestArray<Child>	whole;
};

ZfStruct(, ChildRow,
  (items, (Mutable, (Deflt<Child{98, 99}>)),	UDTVec),
  (whole,,					UDTVec));

struct ChildPtrRow {
  TestArray<Child>	items;

  const auto *values() const { return &items; }
  void values(decltype(items) v) { items = ZuMv(v); }
};

ZfStruct(, ChildPtrRow, ((values, Fn), (Mutable), UDTVec));

template <typename Row_, typename Array>
static void childStorage(Row_ &row, Array &items)
{
  ZuTestScopeRT(childStorage);
  using namespace ZfFieldTC;
  auto field = ZfSchema<Row_>::instance()->fields[0];
  Child local{7, 17};
  auto view = field->get.template get<UDTVec>(&row, 0);
  ZuCheckRT(view.writable() && !view.length());
  view[0] = &local;
  if (items.length() != 1) {
    ZuCheckRT(items.length() == 1);
    return;
  }
  ZuCheckRT(view[0].get() == &items[0]);
  view[1] = view[0].get();
  view[5] = &local;
  ZuCheckRT(view.length() == 6 && items.length() == 6);
  if (items.length() != 6) return;
  ZuCheckRT(items[0].v == 7 && items[1].v == 7 && items[5].v == 7);
  ZuCheckRT(items[2].v == 1 && items[3].kept == 9 && items[4].kept == 9);
  local.v = 8;
  view[1] = &local;
  ZuCheckRT(items[0].v == 7 && items[1].v == 8);
  auto read = field->get.template get<UDTVec>(static_cast<const Row_ *>(&row), 0);
  ZuCheckRT(!read.writable() && read.length() == items.length());
  unsigned i = 0;
  for (auto elem : read) ZuCheckRT(elem.get() == &items[i++]);
  ZuCheckRT(i == items.length());

  Row_ dst;
  field->set.template set<UDTVec>(&dst, 0, read);
  auto copy = field->get.template get<UDTVec>(&dst, 0);
  ZuCheckRT(copy.length() == 6 && copy[1].get() != &items[1]);
  field->set.template set<UDTVec>(&row, 0, read);
  view = field->get.template get<UDTVec>(&row, 0);
  ZuCheckRT(view.length() == 6 && view[1].get() == &items[1]);
  field->set.template set<UDTVec>(&row, 0, {});
  ZuCheckRT(!items.length());
  ZuCheckRT(copy.length() == 6 && static_cast<const Child *>(copy[1].get())->v == 8);
  auto deflt = field->constant.template get<UDTVec>(ZfVField::cget(ZfVFieldConstant::Deflt), 0);
  ZuCheckRT(!deflt.writable() && deflt.length() == 1);
  if (deflt.length() == 1) {
    deflt[0] = &local;
    auto def = static_cast<const Child *>(deflt[0].get());
    ZuCheckRT(def->v == 98 && def->kept == 99);
  }

  auto scan = [&row, field](ZuCSpan text, const ZtVFmt &fmt = {}) {
    field->set.template scan<UDTVec>(&row, 0, text, field, fmt);
  };
  scan("[{v:2,kept:3},{v:4,kept:5}]");
  ZuCheckRT(items.length() == 2);
  if (items.length() != 2) return;
  auto addr = &items[0];
  scan("[{v:7}]");
  scan("[]");
  scan("{v:99}");
  ZuCheckRT(items.length() == 2 && &items[0] == addr);
  ZuCheckRT(items[0].v == 7 && items[0].kept == 3 && items[1].v == 4 && items[1].kept == 5);
  scan("[{v:80},{v:81]]");
  ZuCheckRT(items.length() == 2 && items[0].v == 7 && items[1].v == 4);
  scan("[{v:8},{v:[{v:10}]");
  ZuCheckRT(items.length() == 2 && items[0].v == 8 && items[1].v == 4);
  scan("(\n< v:5>; <v:6>; <v:7>)", SepFmt{});
  ZuCheckRT(items.length() == 3 && items[2].v == 7 && items[2].kept == 9);
  TestText text;
  field->get.template print<UDTVec>(text, &row, 0, field, SepFmt{});
  ZuCheckRT(text == "(<v: 5, kept: 3>; <v: 6, kept: 5>; <v: 7, kept: 9>)");
}

struct Body {
  TestText	text;
  static inline unsigned scans = 0;

  Body() = default;
  void operator =(ZuCSpan s) {
    ++scans;
    text = s;
  }
  template <typename S>
  friend S &operator <<(S &out, const Body &body) { return out << body.text; }
};

struct BodyRow {
  Body			scalar;
  TestArray<Body>	items;
};

ZfStruct(, BodyRow, (scalar,, UDT), (items, (Mutable), UDTVec));

static void scanBodies()
{
  ZuTestScopeRT(scanBodies);
  using namespace ZfFieldTC;
  BodyRow row;
  auto fields = ZfVFields<BodyRow>();
  auto scalar = [&row, fields](ZuCSpan input, const ZtVFmt &fmt = {}) {
    fields[0]->set.scan<UDT>(&row, 0, input, fields[0], fmt);
  };
  auto vector = [&row, fields](ZuCSpan input, const ZtVFmt &fmt = {}) {
    fields[1]->set.scan<UDTVec>(&row, 1, input, fields[1], fmt);
  };
  Body::scans = 0;
  scalar("a");
  scalar("{ a}");
  scalar("{ a");
  ZuCheckRT(Body::scans == 2 && row.scalar.text == "a");
  scalar("{{a}}");
  ZuCheckRT(Body::scans == 3 && row.scalar.text == "{a}");
  scalar("<<a>>", SepFmt{});
  ZuCheckRT(Body::scans == 4 && row.scalar.text == "<a>");

  vector("[ {  a:[{b:1}, {b:2}],s:\"}\\\"\"},{ x,y}]");
  ZuCheckRT(Body::scans == 6 && row.items.length() == 2);
  if (row.items.length() != 2) return;
  ZuCheckRT(row.items[0].text == "a:[{b:1}, {b:2}],s:\"}\\\"\"");
  ZuCheckRT(row.items[1].text == "x,y");
  vector("[{{a}}]");
  ZuCheckRT(Body::scans == 7 && row.items[0].text == "{a}" && row.items[1].text == "x,y");
  vector("[{a  }, {b:[{c}]");
  ZuCheckRT(Body::scans == 8 && row.items[0].text == "a  " && row.items[1].text == "x,y");
  vector("[{wrong}, {b]]");
  vector("[{{]}");
  vector("[{[{}}}]");
  vector("[]");
  ZuCheckRT(Body::scans == 8 && row.items[0].text == "a  ");
  vector("[{}, {\t\n }]");
  ZuCheckRT(Body::scans == 10 && !row.items[0].text && !row.items[1].text);
  vector("(<<nested>>;<a,(<b>);\"|>\">)", SepFmt{});
  ZuCheckRT(Body::scans == 12 && row.items[0].text == "<nested>");
  ZuCheckRT(row.items[1].text == "a,(<b>);\"|>\"");
  TestText text;
  fields[1]->get.print<UDTVec>(text, &row, 1, fields[1], SepFmt{});
  ZuCheckRT(text == "(<<nested>>; <a,(<b>);\"|>\">)");

  vector("[{complete}");
  ZuCheckRT(Body::scans == 13 && row.items[0].text == "complete");
  ZuCheckRT(row.items[1].text == "a,(<b>);\"|>\"");

  // The outer vector counts toward the standalone depth limit.
  for (unsigned depth : {127U, 128U}) {
    text = "[{first},";
    for (unsigned i = 0; i < depth; ++i) text << '{';
    text << 'v';
    for (unsigned i = 0; i < depth; ++i) text << '}';
    text << ']';
    vector(text);
    ZuCheckRT(Body::scans == 15 && row.items[0].text == "first");
    ZuCheckRT(row.items[1].text.length() == 253);
  }
}

struct ReadOnlyChild {
  int32_t	v = 13;
};

ZfStruct(, ReadOnlyChild, ((v, Rd),, Int32));

struct ReadOnlyChildRow {
  TestArray<ReadOnlyChild>	items;
  unsigned			sets = 0;

  const auto &values() const { return items; }
  void values(decltype(items) v) {
    ++sets;
    items = ZuMv(v);
  }
};

ZfStruct(, ReadOnlyChildRow, ((values, Fn), (Mutable), UDTVec));

static void udtVectors()
{
  ZuTestScopeRT(udtVectors);
  using namespace ZfFieldTC;
  ChildRow native;
  ZfTuple<ChildRow> typed;
  ZuTestCallRT(childStorage, native, native.items);
  ZuTestCallRT(childStorage, typed, typed.p<0>());

  ChildPtrRow ptrRow;
  auto ptrField = ZfVFields<ChildPtrRow>()[0];
  auto ptrView = ptrField->get.get<UDTVec>(&ptrRow, 0);
  Child local{8, 18};
  ptrView[0] = &local;
  ZuCheckRT(ptrView.writable() && ptrView.length() == 1 && ptrView[0].get() == &ptrRow.items[0]);
  ptrField->set.scan<UDTVec>(&ptrRow, 0, "[{v:9},{v:10}]", ptrField, {});
  ZuCheckRT(ptrRow.items.length() == 2 && ptrRow.items[0].v == 9 && ptrRow.items[0].kept == 18);
  auto ptrRead = ptrField->get.get<UDTVec>(static_cast<const ChildPtrRow *>(&ptrRow), 0);
  ZuCheckRT(!ptrRead.writable() && ptrRead.length() == 2 && ptrRead[1].get() == &ptrRow.items[1]);
  TestText ptrText;
  ZfStructPrint::print<SepFmt>(ptrText, ptrRow);
  ZuCheckRT(ptrText == "<values: (<v: 9, kept: 18>; <v: 10, kept: 9>)>");

  auto fields = ZfVFields<ChildRow>();
  auto whole = fields[1];
  auto read = whole->get.get<UDTVec>(&native, 1);
  ZuCheckRT(!read.writable());
  auto deflt = whole->constant.get<UDTVec>(ZfVField::cget(ZfVFieldConstant::Deflt), 1);
  ZuCheckRT(!deflt.writable() && !deflt.length());
  native.whole.push(Child{5, 6});
  whole->set.scan<UDTVec>(&native, 1, "[{v:3},{v:4}]", whole, {});
  ZuCheckRT(native.whole.length() == 1 && native.whole[0].v == 5 && native.whole[0].kept == 6);

  ReadOnlyChildRow row;
  auto field = ZfVFields<ReadOnlyChildRow>()[0];
  field->set.scan<UDTVec>(&row, 0, "[]", field, {});
  field->set.scan<UDTVec>(&row, 0, "[{}]", field, {});
  ZuCheckRT(!row.items.length() && !row.sets);
  row.items.push(ReadOnlyChild{8});
  auto addr = &row.items[0];
  field->set.scan<UDTVec>(&row, 0, "[{}]", field, {});
  field->set.scan<UDTVec>(&row, 0, "[]", field, {});
  ZuCheckRT(row.items.length() == 1 && &row.items[0] == addr && !row.sets);
  ZuCheckRT(row.items[0].v == 8);
  TestText text;
  field->get.print<UDTVec>(text, &row, 0, field, {});
    ZuCheckRT(text == "[{v: 8}]");
}

static void cf()
{
  ZuTestScopeRT(cf);
  Row src = values(), dst;
  for (unsigned i = 0; i < 2; ++i) {
    TestText text;
    ZfCf::save(text, src);
    auto parsed = ZfCf::scan(text, {}, {});
    ZuCheckRT(parsed.p<0>() == int(text.length()));
    if (parsed.p<0>() < 0) return;
    ZfCf::handler<Row>(parsed.p<1>()).load(dst);
    ZuTestCallRT(check, dst, src);
    src = Row{};
  }
}

static void csv()
{
  ZuTestScopeRT(csv);
  Row src = values(), empty;
  TestText text;
  auto writer = ZfCSV::write<Row>(text);
  ZuCheckRT(writer(src));
  ZuCheckRT(writer(empty));
  unsigned count = 0;
  Row dst;
  auto reader = ZfCSV::reader<Row>();
  auto load = [&count, &dst, &src, &empty](const auto &row) {
    for (unsigned i = 0; i < 2; ++i) {
      row.load(dst);
      ZuTestCallRT(check, dst, count ? empty : src);
    }
    ++count;
  };
  auto consumed = reader.process(text.span(), load);
  ZuCheckRT(consumed == int(text.length()));
  ZuCheckRT(count == 2);
}

} // VectorTest

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(VectorTest::booleans);
  ZuTestCall(VectorTest::fields);
  ZuTestCall(VectorTest::scanVectors);
  ZuTestCall(VectorTest::udtVectors);
  ZuTestCall(VectorTest::scanBodies);
  ZuTestCall(VectorTest::cf);
  ZuTestCall(VectorTest::csv);
}
