//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>
#include <libpq-fe.h>
#include <stdlib.h>
#include <string.h>

#include <iostream>

#include <zof/ZmTrap.hh>

#include <zof/ZtPlatform.hh>

#include <zof/ZtcHash.hh>
#include <zof/ZtcHeap.hh>

#include <zof/ZfCLI.hh>

#include <zof/ZiLog.hh>

#include <zof/ZfCf.hh>

#include "../../zdb/test/ZdbTestCf.hh"
#include <zof/ZiMxConfig.hh>

#include <zof/Zdb.hh>
#include <zof/ZdbPQ.hh>

#include "ZdbTest.hh"
#include "ZdbRepairTest.hh"

#include "ZiTest.hh"

using namespace zdbtest;
using namespace ZuTestUtil;

// command line options

struct Options {
  ZuCSpan	module;
  ZuCSpan	connect;
  bool		debug = false;
  bool		hashTel = false;
  bool		heapTel = false;
  bool		help = false;
};

ZfStruct(, (Options, CLI),
  (module,  (CLI::Opt<'m'>),					String),
  (connect, (CLI::Opt<'c'>),					String),
  (debug,   (CLI::Flag<'d'>),					Bool),
  (hashTel, (CLI::Flag<'t'>, CLI::Long<"hash-tel">),		Bool),
  (heapTel, (CLI::Flag<'T'>, CLI::Long<"heap-tel">),		Bool),
  (help,    (CLI::Flag<'h'>),					Bool));

void usage()
{
  static const char *help =
    "Usage: zdbpqtest [OPTION]...\n\n"
    "Options:\n"
    "      --help\t\tthis help\n"
    "  -m, --module=MODULE\tspecify data store module (default: $ZDB_MODULE)\n"
    "  -c, --connect=CONNECT\t"
      "specify data store connection (default: $ZDB_CONNECT)\n"
    "  -d, --debug\t\tenable Zdb debug logging\n"
    "  -t, --hash-tel\toutput hash table telemetry CSV at exit\n"
    "  -T, --heap-tel\toutput heap telemetry CSV at exit\n"
    ;

  ZiLOG(Error, "zdbpqtest", help);
  ZiLog::stop();
  Zm::exit(1);
}

// database
ZmRef<Zdb> db;

// table
ZmRef<ZdbTable<Order>> orders;
ZmRef<ZdbTable<Order>> payments;

// multiplexer
ZuPtr<ZiMultiplex> mx;

ZmSemaphore done;

struct DiagOne { int64_t a; };
ZfStruct(, (DiagOne, FB), (a, (Ctor<0>, Keys<0>), Int64));
Zfb::AsTable<"test.DiagOne"> ZfbFmt(DiagOne *);
struct DiagTwo { int64_t a; int64_t b; };
ZfStruct(, (DiagTwo, FB),
  (a, (Ctor<0>, Keys<0>), Int64),
  (b, (Ctor<1>), Int64));
Zfb::AsTable<"test.DiagTwo"> ZfbFmt(DiagTwo *);

struct CodecRow {
  using Decimals = ZtArray<ZuDecimal, ZtArrayHeapID<"ZdbPQ.Test.Decimals">>;

  uint64_t		id;
  int8_t		i8;
  uint8_t		u8;
  uint16_t		u16;
  uint32_t		u32;
  int128_t		i128;
  uint128_t		u128;
  ZuDecimal		decimalKey;
  ZuDecimal		decimal;
  ZuTime		time;
  ZuDateTime		dateTime;
  ZtBitmap		bitmap;
  ZtArray<int8_t>	i8Vec;
  ZtArray<uint8_t>	u8Vec;
  ZtArray<uint16_t>	u16Vec;
  ZtArray<uint32_t>	u32Vec;
  ZtArray<uint64_t>	u64Vec;
  ZtArray<int128_t>	i128Vec;
  ZtArray<uint128_t>	u128Vec;
  Decimals		signedDecimalVec;
  ZtArray<ZuDecimal>	decimalVec;
  ZtArray<ZuTime>	timeVec;
  ZtArray<ZuDateTime>	dateTimeVec;
};

ZfStruct(, (CodecRow, FB),
  (i8,		(Ctor<1>, Mutable),		Int8),
  (u8,		(Ctor<2>, Mutable),		UInt8),
  (u16,		(Ctor<3>, Mutable, Keys<1>, Group<1>),	UInt16),
  (u32,		(Ctor<4>, Mutable),		UInt32),
  (i128,	(Ctor<5>, Mutable),		Int128),
  (u128,	(Ctor<6>, Mutable),		UInt128),
  (decimalKey,	(Ctor<7>, Keys<2>, Mutable),			Decimal),
  (decimal,	(Ctor<8>, Mutable),		Decimal),
  (time,	(Ctor<9>, Mutable),		Time),
  (dateTime,	(Ctor<10>, Mutable),		DateTime),
  (bitmap,	(Ctor<11>, Mutable),		UDT),
  (i8Vec,	(Ctor<12>, Mutable, Keys<1>, Descend<1>),	Int8Vec),
  (id,		(Ctor<0>, (Keys<0, 1>)),		UInt64),
  (u8Vec,	(Ctor<13>, Mutable),		UInt8Vec),
  (u16Vec,	(Ctor<14>, Mutable),		UInt16Vec),
  (u32Vec,	(Ctor<15>, Mutable),		UInt32Vec),
  (u64Vec,	(Ctor<16>, Mutable),		UInt64Vec),
  (i128Vec,	(Ctor<17>, Mutable),		Int128Vec),
  (u128Vec,	(Ctor<18>, Mutable),		UInt128Vec),
  (signedDecimalVec,	(Ctor<19>, Mutable),			DecimalVec),
  (decimalVec,	(Ctor<20>, Mutable),		DecimalVec),
  (timeVec,	(Ctor<21>, Mutable),		TimeVec),
  (dateTimeVec,	(Ctor<22>, Mutable),		DateTimeVec));
Zfb::AsTable<"test.CodecRow"> ZfbFmt(CodecRow *);
static constexpr char CodecID[] = "codec_fixture";

static CodecRow codecRow(bool populated)
{
  CodecRow row{};
  const int128_t high = (int128_t(1) << 125) + 1;
  const uint128_t top = ~uint128_t(0);
  row.id = UINT64_MAX;
  row.i8 = INT8_MIN;
  row.u8 = UINT8_MAX;
  row.u16 = UINT16_MAX;
  row.u32 = UINT32_MAX;
  row.i128 = -high;
  row.u128 = top;
  row.decimalKey = ZuDecimal{"-99999999999999999999.999999999999999999"};
  row.decimal = ZuDecimal{"123.000000000000000001"};
  row.time = ZuTime{-1, 999999999};
  row.dateTime = ZuDateTime{ZuDateTime::Julian{-1}, 86399, 999999999};
  if (populated) {
    row.bitmap = ZtBitmap{"0,63,64,130"};
    row.bitmap.length(256);
    row.i8Vec = {INT8_MIN, -1, 0, INT8_MAX};
    row.u8Vec = {0, 1, UINT8_MAX};
    row.u16Vec = {0, 1, UINT16_MAX};
    row.u32Vec = {0, 1, UINT32_MAX};
    row.u64Vec = {0, 1, UINT64_MAX};
    row.i128Vec = {-high, 0, high};
    row.u128Vec = {0, 1, top};
    row.signedDecimalVec = {
      row.decimalKey, ZuDecimal{}, ZuDecimal{"99999999999999999999.999999999999999999"}};
    row.decimalVec = {ZuDecimal{"-1.000000000000000001"}, row.decimal};
    row.timeVec = {row.time, ZuTime{0, 0}, ZuTime{0, 1}};
    row.dateTimeVec = {row.dateTime, ZuDateTime{ZuDateTime::Julian{0}, 0, 1}};
  }
  return row;
}

static bool matchCodecRow(const CodecRow &row, const CodecRow &expected)
{
  return row.id == expected.id &&
    row.i8 == expected.i8 && row.u8 == expected.u8 && row.u16 == expected.u16 &&
    row.u32 == expected.u32 && row.i128 == expected.i128 && row.u128 == expected.u128 &&
    row.decimalKey == expected.decimalKey && row.decimal == expected.decimal &&
    row.time == expected.time && row.dateTime == expected.dateTime &&
    row.bitmap == expected.bitmap && row.bitmap.length() == expected.bitmap.length() &&
    row.i8Vec == expected.i8Vec && row.u8Vec == expected.u8Vec &&
    row.u16Vec == expected.u16Vec && row.u32Vec == expected.u32Vec &&
    row.u64Vec == expected.u64Vec && row.i128Vec == expected.i128Vec &&
    row.u128Vec == expected.u128Vec && row.signedDecimalVec == expected.signedDecimalVec &&
    row.decimalVec == expected.decimalVec && row.timeVec == expected.timeVec &&
    row.dateTimeVec == expected.dateTimeVec;
}

static void codecBindings(Zi::IOBufAllocator *allocator)
{
  ZuTestScopeRT(codecBindings);
  using namespace Zdb_;
  SchemaBuf schema(Zfb::SchemaOut::Schema<CodecRow>::Size);
  Zfb::saveSchema<CodecRow>(schema);
  auto opened = ZmBlock<OpenResult>{}([&schema, allocator](auto wake) {
    db->store()->open(false, IDString{CodecID}, ZfVFields<CodecRow>(), ZfVKeyFields<CodecRow>(),
      Schema::from<CodecRow>(schema), appBufAllocFn(allocator), ZuMv(wake));
  });
  ZuCheckRT(opened.is<OpenData>());
  if (!opened.is<OpenData>()) return;
  auto &state = opened.p<OpenData>();
  auto table = state.storeTbl;
  ZuGuard close{[table] { ZmBlock<>{}([table](auto wake) { table->close(ZuMv(wake)); }); }};
  UN un = state.un[0] == nullUN() ? 0 : state.un[0] + 1;
  SN sn = state.sn == nullSN() ? 0 : state.sn + 1;
  auto write = [table, allocator, &un, &sn]<
    template <typename> class Filter>(const CodecRow &row, VN vn) {
    Builder fbb{allocator->allocBuf(), Zfb::BufferAlign<CodecRow>::N};
    auto nested = fbb.startNested();
    auto data = fbb.endNested(nested, Zfb::save<ZuFacet::FB, Filter>(fbb, row));
    fbb.finish(saveMsg(fbb, saveRecord(fbb, CodecID, un++, sn++, vn, 0, data),
      Msg::Tag::Replication));
    return ZmBlock<bool>{}([table, buf = saveHdr(fbb)](auto wake) mutable {
      table->write(ZuMv(buf), [wake = ZuMv(wake)](ZmRef<IOBuf>, CommitResult result) mutable {
	wake(result.is<void>());
      });
    });
  };
  auto keyBuf = [allocator](const auto &key) {
    Builder fbb{allocator->allocBuf(), Zfb::BufferAlign<ZuDecay<decltype(key)>>::N};
    fbb.finish(Zfb::save(fbb, key));
    return fbb.buf();
  };
  auto find = [table, &keyBuf](const CodecRow &row) {
    auto key = keyBuf(ZuStructKey<0>(row));
    return ZmBlock<RowResult>{}([table, buf = ZuMv(key)](auto wake) mutable {
      table->find(0, ZuMv(buf), ZuMv(wake));
    });
  };
  auto check = [&find](const CodecRow &expected) {
    auto result = find(expected);
    if (!result.is<RowData>()) return false;
    auto bytes = record_(msg_(result.p<RowData>().buf->hdr()))
      .get<Msg::ZfField(Record, data)>();
    return Zfb::verify<CodecRow>(bytes) &&
      matchCodecRow(Zfb::load<CodecRow>(bytes), expected);
  };
  auto full = codecRow(true);
  auto shorter = codecRow(true);
  shorter.id = UINT64_MAX - 1;
  shorter.i8Vec = {-4};
  shorter.decimalKey = ZuDecimal{"99999999999999999999.999999999999999999"};
  if (state.count && find(full).is<RowData>())
    ZuCheckRT(write.template operator()<ZfFieldFilter::Del>(full, -1));
  if (state.count && find(shorter).is<RowData>())
    ZuCheckRT(write.template operator()<ZfFieldFilter::Del>(shorter, -1));
  ZuCheckRT(write.template operator()<ZfFieldFilter::All>(full, 0));
  ZuCheckRT(write.template operator()<ZfFieldFilter::All>(shorter, 0));
  ZuCheckRT(check(full), log_("round trip custom scalars and vectors through the store"));
  using Key = ZuStructKeyT<CodecRow, 1>;
  for (bool inclusive : {false, true}) {
    auto outcome = ZmBlock<bool>{}([table, inclusive,
      buf = keyBuf(ZuStructKey<1>(shorter))](auto wake) mutable {
      table->select(false, true, inclusive, 1, ZuMv(buf), 3,
	[wake = ZuMv(wake), inclusive, count = 0U, matched = true]
	(TupleResult result) mutable {
	  if (!result.is<TupleData>()) {
	    wake(result.is<void>() && matched && count == (inclusive ? 2U : 1U));
	    return;
	  }
	  auto key = Zfb::load<Key>(result.p<TupleData>().buf->cspan());
	  unsigned i = count++ + !inclusive;
	  matched &= i < 2 && key.p<2>() == (i ? UINT64_MAX : UINT64_MAX - 1);
	});
    });
    ZuCheckRT(outcome, log_("store resumes a mixed key with a signed vector"));
  }
  using DecimalKey = ZuStructKeyT<CodecRow, 2>;
  auto ordered = ZmBlock<bool>{}([table,
    buf = keyBuf(ZuStructKey<2>(full)), first = full.decimalKey, last = shorter.decimalKey]
    (auto wake) mutable {
      table->select(false, true, true, 2, ZuMv(buf), 3,
	[wake = ZuMv(wake), first, last, count = 0U, matched = true](TupleResult result) mutable {
	  if (!result.is<TupleData>()) {
	    wake(result.is<void>() && matched && count == 2);
	    return;
	  }
	  auto key = Zfb::load<DecimalKey>(result.p<TupleData>().buf->cspan());
	  matched &= count < 2 && key.p<0>() == (count ? last : first);
	  ++count;
	});
  });
  ZuCheckRT(ordered, log_("decimal keys retain signed order across the full range"));
  ZuCheckRT(write.template operator()<ZfFieldFilter::Del>(shorter, -1));
  auto empty = codecRow(false);
  ZuCheckRT(write.template operator()<ZfFieldFilter::Upd>(empty, 1));
  ZuCheckRT(check(empty), log_("empty vectors and bitmap round trip through the store"));
  ZuCheckRT(write.template operator()<ZfFieldFilter::Del>(empty, -1));
  ZuCheckRT(find(empty).is<void>());
}

template <typename T>
static void mismatch(
  PGconn *conn, Zi::IOBufAllocator *allocator, ZuCSpan id, ZuCSpan columns, const char *expected)
{
  ZuTestScopeRT(mismatch);
  using namespace Zdb_;
  auto exec = [conn](const ZtString<> &sql) {
    auto result = PQexec(conn, sql.data());
    bool ok = result && PQresultStatus(result) == PGRES_COMMAND_OK;
    if (!ok) log(PQerrorMessage(conn));
    if (result) PQclear(result);
    ZuCheckRT(ok,
      log_("diagnostic fixture DDL"));
    return ok;
  };
  ZtString<> sql;
  sql << "DROP TABLE IF EXISTS public.\"" << id << '"';
  if (!exec(sql)) return;
  sql.null();
  sql << "CREATE TABLE public.\"" << id << "\" (" << columns << ')';
  if (!exec(sql)) return;
  SchemaBuf bytes(Zfb::SchemaOut::Schema<T>::Size);
  Zfb::saveSchema<T>(bytes);
  auto schema = Schema::from<T>(bytes);
  auto result = ZmBlock<OpenResult>{}([id, schema, allocator](auto wake) {
    db->store()->open(false, IDString{id}, ZfVFields<T>(), ZfVKeyFields<T>(),
      schema, appBufAllocFn(allocator), ZuMv(wake));
  });
  ZuCheckRT(result.template is<Event>(),
    log_("OID mismatch completes open with error"));
  if (result.template is<Event>()) {
    ZtString<> text;
    text << result.template p<Event>();
    ZuCheckRT(strstr(text.data(), expected),
      log_("diagnostic identifies failing field or missing-column count"));
    if (!strstr(expected, "field["))
      ZuCheckRT(!strstr(text.data(), "field["),
        log_("general diagnostic has no invented field index"));
  } else if (result.template is<OpenData>()) {
    auto table = result.template p<OpenData>().storeTbl;
    ZmBlock<>{}([table](auto wake) { table->close(ZuMv(wake)); });
  }
  sql.null();
  sql << "DROP TABLE public.\"" << id << '"';
  exec(sql);
}

#if ZdbPQ_USE_PGXS
static void timeWire(PGconn *conn)
{
  ZuTestScopeRT(timeWire);
  ZdbPQ::Time time{-1, 999999999};
  const char *bytes = reinterpret_cast<const char *>(&time);
  const int size = sizeof(time), binary = 1;
  auto result = PQexecParams(conn, "SELECT $1::ztime", 1, nullptr,
    &bytes, &size, &binary, binary);
  ZuCheckRT(result && PQresultStatus(result) == PGRES_TUPLES_OK &&
    PQntuples(result) == 1 && PQgetlength(result, 0, 0) == size &&
    !memcmp(PQgetvalue(result, 0, 0), bytes, size),
    log_("binary ztime round trip preserves both signed 64-bit fields"));
  PQclear(result);
}
#endif

static void notice(void *, const char *message)
{
  ZiLOG(Info, "zdbpqtest", ([text = ZeString{message}](auto &s) { s << text; }));
}

static void repairColumns(const char *connect, Zdb_::IOBufAllocFn repairAllocator,
    Zdb_::IOBufAllocFn replacement)
{
  ZuTestScopeRT(repairColumns);
  auto conn = PQconnectdb(connect);
  bool ok = conn && PQstatus(conn) == CONNECTION_OK;
  ZuCheckRT(ok, log_("conversion fixture connection"));
  if (!ok) { if (conn) PQfinish(conn); return; }
  PQsetNoticeProcessor(conn, notice, nullptr);
#if ZdbPQ_USE_PGXS
  ZuTestCallRT(timeWire, conn);
#endif
  // Reset this fixture's durable stream position before starting at UN zero.
  auto result = PQexec(conn,
    "DROP TABLE IF EXISTS public.repair; DELETE FROM zdb.mrd WHERE tbl='arepair'");
  ok = result && PQresultStatus(result) == PGRES_COMMAND_OK;
  if (!ok) log(PQerrorMessage(conn));
  if (result) PQclear(result);
  PQfinish(conn);
  ZuCheckRT(ok, log_("conversion fixture reset"));
  if (ok) ZuTestCallRT((zdbtest::repairBindings<false>), db->store(), repairAllocator,
      replacement);
}

static void schemaMismatch(const char *connect, Zi::IOBufAllocator *allocator)
{
  ZuTestScopeRT(schemaMismatch);
  auto conn = PQconnectdb(connect);
  bool ok = conn && PQstatus(conn) == CONNECTION_OK;
  ZuCheckRT(ok,
    log_("diagnostic fixture connection"));
  if (!ok) { if (conn) PQfinish(conn); return; }
  PQsetNoticeProcessor(conn, notice, nullptr);
#if ZdbPQ_USE_PGXS
  const char *counters = "\"_un\" uint8, \"_sn\" uint16, \"_vn\" int8, ";
  const char *shard = "\"_shard\" uint1, ";
#else
  const char *counters = "\"_un\" bytea, \"_sn\" bytea, \"_vn\" int8, ";
  const char *shard = "\"_shard\" bytea, ";
#endif
  ZtString<> reserved;
  reserved << shard << counters;
  ZtString<> columns;
  columns << reserved << "a int4";
  ZuTestCallRT(mismatch<DiagOne>, conn, allocator, "repair_diag_one", columns, "field[0]={id=a");
  // Physical/catalog order differs from metadata; both names are counted before a fails.
  columns.null(); columns << reserved << "b int8, a int4";
  ZuTestCallRT(mismatch<DiagTwo>, conn, allocator, "repair_diag_shuffled", columns,
      "field[0]={id=a");
  columns.null(); columns << reserved << "a int8, b int4";
  ZuTestCallRT(mismatch<DiagTwo>, conn, allocator, "repair_diag_last", columns, "field[1]={id=b");
  columns.null(); columns << reserved << "a int8";
  ZuTestCallRT(mismatch<DiagTwo>, conn, allocator, "repair_diag_missing", columns,
      "matched=1 nFields=2");
  columns.null(); columns << "\"_shard\" int4, " << counters << "a int8";
  ZuTestCallRT(mismatch<DiagOne>, conn, allocator, "repair_diag_reserved",
    columns, "failed=1 matched=0 nFields=1");
  PQfinish(conn);
}

void sigint()
{
  // Cancellation must not satisfy a database operation's completion wait.
  Zm::exit(1);
}

ZuPtr<const ZfCf::AnyNode> inlineCf(
    ZuCSpan s, ZmRef<ZfCf::Defines> defines = new ZfCf::Defines())
{
  auto scan = ZfCf::scan(s, {}, ZuMv(defines));
  return ZuMv(scan.p<1>());
}

void gtfo()
{
  if (mx) mx->stop();
  ZiLog::stop();
  Zm::exit(1);
}

static void cursors()
{
  ZuTestScopeRT(cursors);
  for (unsigned i = 0; i < 3; ++i) {
    bool committed = false;
    orders->run(0, [i, &committed]() {
      ZdbRowRef<Order> row = new ZdbRow<Order>{orders, 0};
      orders->insert(ZuMv(row), [i, &committed](ZdbRow<Order> *row) {
	if (row) {
	  new (row->ptr()) Order{};
	  auto &data = row->data();
	  data.symbol = "CURSOR";
	  data.orderID = i + 1;
	  data.link = i < 2 ? "scan-a" : "scan-b";
	  data.clOrdID = i == 1 ? "b" : "a";
	  data.seqNo = 102 - i;
	  committed = row->commit();
	}
	done.post();
      });
    });
    done.wait();
    ZuCheckRT(committed);
  }
  for (bool inclusive: {false, true}) {
    unsigned count = 0;
    bool matched = true;
    orders->nextKeys<1>(ZuFwdTuple("scan-a", "a"), inclusive, 3,
      [inclusive, &count, &matched](auto result, unsigned) {
	using Key = ZuStructKeyT<Order, 1>;
	if (!result.template is<Key>()) { done.post(); return; }
	auto key = ZuMv(result).template p<Key>();
	unsigned index = count++ + !inclusive;
	matched &= index < 3 &&
	  key.template p<0>() == (index < 2 ? "scan-a" : "scan-b") &&
	  key.template p<1>() == (index == 1 ? "b" : "a");
      });
    done.wait();
    ZuCheckRT(matched);
    ZuCheckRT(count == (inclusive ? 3 : 2));
    count = 0;
    matched = true;
    orders->nextKeys<2>(ZuFwdTuple("scan-a", uint64_t{102}), inclusive, 3,
      [inclusive, &count, &matched](auto result, unsigned) {
	using Key = ZuStructKeyT<Order, 2>;
	if (!result.template is<Key>()) { done.post(); return; }
	auto key = ZuMv(result).template p<Key>();
	unsigned index = count++ + !inclusive;
	matched &= index < 2 && key.template p<0>() == "scan-a" &&
	  key.template p<1>() == 102 - index;
      });
    done.wait();
    ZuCheckRT(matched);
    ZuCheckRT(count == (inclusive ? 2 : 1));
  }
  unsigned rows = ZmBlock<unsigned>{}([](auto wake) {
    orders->nextKeys<2>(ZuFwdTuple("scan-a", uint64_t{102}), true, 0,
      [wake = ZuMv(wake), rows = 0U](auto result, unsigned) mutable {
	using Key = ZuStructKeyT<Order, 2>;
	if (result.template is<Key>()) ++rows;
	else wake(rows);
      });
  });
  ZuCheckRT(rows == 0, log_("zero limit selects no rows"));
  uint64_t count = ZmBlock<uint64_t>{}([](auto wake) {
    orders->count<2>(ZuFwdTuple("scan-a"), [wake = ZuMv(wake)](auto result) mutable {
      wake(result.template is<uint64_t>() ? result.template p<uint64_t>() : UINT64_MAX);
    });
  });
  ZuCheckRT(count == 2, log_("count returns native bigint for the unsigned key group"));
}

#if !ZdbPQ_USE_PGXS
static void metaMismatch(const char *connect)
{
  ZuTestScopeRT(metaMismatch);
  auto conn = PQconnectdb(connect);
  ZuGuard disconnect{[conn] { PQfinish(conn); }};
  bool connected = conn && PQstatus(conn) == CONNECTION_OK;
  ZuCheckRT(connected);
  if (!connected) return;
  auto query = [conn](const char *sql, ExecStatusType status) {
    auto result = PQexec(conn, sql);
    if (result && PQresultStatus(result) == status) return result;
    log(PQerrorMessage(conn));
    PQclear(result);
    return static_cast<PGresult *>(nullptr);
  };
  bool stopped = db->stop();
  ZuCheckRT(stopped);
  if (!stopped) return;
  auto snapshot = "SELECT "
    "(SELECT jsonb_agg(m ORDER BY tbl, shard) FROM zdb.mrd m)::text, "
    "(SELECT jsonb_agg(o ORDER BY \"_shard\", \"_un\") FROM public.\"order\" o)::text";
  auto before = query(snapshot, PGRES_TUPLES_OK);
  ZuGuard clearBefore{[before] { PQclear(before); }};
  struct Change {
    const char	*alter;
    const char	*restore;
    const char	*error;
  };
  const Change changes[] = {
    {"ALTER TABLE zdb.meta ALTER COLUMN value TYPE text USING encode(value, 'hex')",
      "ALTER TABLE zdb.meta ALTER COLUMN value TYPE bytea USING decode(value, 'hex')",
      "metadata layout"},
    {"DELETE FROM zdb.meta WHERE id='storageVersion'",
      "INSERT INTO zdb.meta VALUES ('storageVersion', int4send(1))", "storageVersion"},
    {"UPDATE zdb.meta SET value=int4send(2) WHERE id='storageVersion'",
      "UPDATE zdb.meta SET value=int4send(1) WHERE id='storageVersion'", "storageVersion"},
    {"UPDATE zdb.meta SET value=int4send(8) WHERE id='nShards'",
      "UPDATE zdb.meta SET value=int4send(4) WHERE id='nShards'", "shard count"},
    {"ALTER TABLE zdb.mrd ALTER COLUMN sn TYPE text USING encode(sn, 'hex')",
      "ALTER TABLE zdb.mrd ALTER COLUMN sn TYPE bytea USING decode(sn, 'hex')",
      "recovery layout"},
  };
  auto store = db->store();
  for (const auto &change : changes) {
    auto altered = query(change.alter, PGRES_COMMAND_OK);
    ZuCheckRT(altered, log_("install incompatible metadata"));
    if (!altered) continue;
    PQclear(altered);
    auto result = ZmBlock<Zdb_::StartResult>{}([store](auto wake) {
      store->start(ZuMv(wake));
    });
    if (result.is<Zdb_::Event>()) {
      ZtString<> message;
      message << result.p<Zdb_::Event>();
      ZuCheckRT(strstr(message.data(), change.error),
	log_("startup rejects incompatible metadata: ", message));
    } else {
      ZuCheckRT(false, log_("startup accepted incompatible metadata"));
      ZmBlock<Zdb_::StopResult>{}([store](auto wake) { store->stop(ZuMv(wake)); });
    }
    auto restored = query(change.restore, PGRES_COMMAND_OK);
    ZuCheckRT(restored, log_("restore metadata"));
    if (!restored) break;
    PQclear(restored);
  }
  auto after = query(snapshot, PGRES_TUPLES_OK);
  ZuGuard clearAfter{[after] { PQclear(after); }};
  ZuCheckRT(before && after &&
    !strcmp(PQgetvalue(before, 0, 0), PQgetvalue(after, 0, 0)) &&
    !strcmp(PQgetvalue(before, 0, 1), PQgetvalue(after, 0, 1)),
    log_("rejected startup preserves recovery state and application rows"));
  ZuCheckRT(db->start(), log_("start with restored metadata"));
}
#endif

static void storeSize(const char *connect)
{
  ZuTestScopeRT(storeSize);
  auto conn = PQconnectdb(connect);
  const bool connected = conn && PQstatus(conn) == CONNECTION_OK;
  ZuCheckRT(connected);
  if (!connected) { if (conn) PQfinish(conn); return; }

  auto exec = [conn](const ZtString<> &sql) {
    auto result = PQexec(conn, sql.data());
    bool ok = result && PQresultStatus(result) == PGRES_COMMAND_OK;
    if (result) PQclear(result);
    return ok;
  };
  ZtString<> relation;
  relation << "public.zdbpq_size_probe_" << ZuBoxed(PQbackendPID(conn));
  bool created = exec(ZtString<>{} << "CREATE TABLE " << relation
    << " (id integer PRIMARY KEY, payload text)");
  ZuCheckRT(created);
  if (!created) { PQfinish(conn); return; }
  ZuCheckRT(exec(ZtString<>{} << "INSERT INTO " << relation
    << " SELECT n, n::text FROM generate_series(1, 1000) n"));

  ZuCheckRT(db->stop());
  ZuCheckRT(db->start());
  Ztc::DBTelemetry data;
  db->telemetry(data);
  auto result = PQexec(conn,
    "SELECT pg_total_relation_size('public.\"order\"') + "
    "pg_total_relation_size('public.payment') + "
    "pg_total_relation_size('zdb.meta') + pg_total_relation_size('zdb.mrd')");
  bool queried = result && PQresultStatus(result) == PGRES_TUPLES_OK &&
    PQntuples(result) == 1;
  // A restricted role may open the tables without access to the size probe.
  const char *sqlState = result ? PQresultErrorField(result, PG_DIAG_SQLSTATE) : nullptr;
  bool denied = sqlState && !strcmp(sqlState, "42501");
  ZuCheckRT(queried || denied);
  if (queried) {
    auto bytes = ZuBox<uint64_t>{ZuCSpan{PQgetvalue(result, 0, 0)}};
    ZuCheckRT(data.sizeBasis == Zdb_::SizeBasis::Disk);
    ZuCheckRT(data.sizeTime > 0);
    ZuCheckRT(data.sizeBytes == bytes && data.sizeBytes > 0);
  } else if (denied) {
    ZuCheckRT(data.sizeBasis == Zdb_::SizeBasis::Unavailable);
    ZuCheckRT(data.sizeTime == 0);
  }
  if (result) PQclear(result);
  ZuCheckRT(exec(ZtString<>{} << "DROP TABLE " << relation));
  PQfinish(conn);

  bool submitted = false;
  payments->run(0, [&submitted]() {
    ZdbRowRef<Order> row = new ZdbRow<Order>{payments, 0};
    payments->insert(ZuMv(row), [&submitted](ZdbRow<Order> *row) {
      if (row) {
	new (row->ptr()) Order{
	  "PQSIZE", 1, "PQSIZE", "PQSIZE", 1, Side::Buy, {}, {}};
	row->data().prices.length(32768);
	for (int &price : row->data().prices) price = 100;
	submitted = row->commit();
      }
      done.post();
    });
  });
  done.wait();
  ZuCheckRT(submitted);
  ZuCheckRT(db->stop()); // Drains the committed write and its size publication.
  Ztc::DBTelemetry grown;
  db->telemetry(grown);
  ZuCheckRT(grown.nRows == data.nRows + 1);
  if (queried) {
    ZuCheckRT(grown.sizeBytes > data.sizeBytes);
    ZuCheckRT(grown.sizeTime > data.sizeTime);
  } else if (denied) {
    ZuCheckRT(grown.sizeBasis == Zdb_::SizeBasis::Unavailable);
    ZuCheckRT(grown.sizeTime == 0);
  }
  ZuCheckRT(db->start());
  payments->run(0, [] {
    payments->findDel<0>(0, ZuFwdTuple("PQSIZE", uint64_t(1)),
      [](ZmRef<ZdbRow<Order>> row) {
	if (row) row->commit();
	done.post();
      });
  });
  done.wait();
}

int main(int argc_, char **argv)
{
  ZiTest::init("zdbpqtest");
  if (auto connect = ::getenv("ZDB_CONNECT"); argc_ == 1 && (!connect || !*connect)) {
    std::cout << "1..0 # SKIP ZDB_CONNECT is required\n";
    return 0;
  }
  ZuTestMain();
  Options options;
  int argc;
  try {
    argc = ZfCLI::load(options, argc_, argv);
  } catch (const ZeException &e) {
    ZiLOG(Error, "zdbpqtest", (ZeString{} << e));
    ZiLog::stop();
    usage();
  }
  if (argc != 1) usage();
  if (options.help) usage();
  if (!options.connect.data()) options.connect = getenv("ZDB_CONNECT");
  ZtString<> moduleEnv;
  if (!options.module)
    if (auto path = Zt::getpath("ZDB_MODULE"))
      options.module = moduleEnv = path;
  if (!options.module) {
    ZiLOG(Error, "zdbpqtest", "set ZDB_MODULE or use --module=MODULE");
    ZiLog::stop();
    Zm::exit(1);
  }
  if (!options.connect) {
    ZiLOG(Error, "zdbpqtest", "set ZDB_CONNECT or use --connect=CONNECT");
    ZiLog::stop();
    Zm::exit(1);
  }

  ZmRef<ZfCf::Defines> defines = new ZfCf::Defines();
  defines->add(ZfCf::DefKey{"MODULE"}, ZfCf::DefVal{options.module});
  defines->add(ZfCf::DefKey{"CONNECT"}, ZfCf::DefVal{options.connect});
  defines->add(
    ZfCf::DefKey{"DEBUG"}, ZfCf::DefVal{options.debug ? "true" : "false"});
  auto cf = inlineCf(
    "thread: zdb,\n"
    "shards: 4,\n"
    "hostID: 0,\n"
    "hosts: {0: {standalone: true}},\n"
    "store: {\n"
    "  thread: zdb_pq,\n"
    "  replicated: true,\n"
    "  module: ${MODULE},\n"
    "  connect: ${CONNECT}\n"
    "},\n"
    "tables: {order: {warmup: true}, payment: {}},\n"
    "debug: ${DEBUG},\n"
    "mx: {\n"
    "  nThreads: 4,\n"
    "  threads: {\n"
    "    1: {name: rx, isolated: true},\n"
    "    2: {name: tx, isolated: true},\n"
    "    3: {name: zdb, isolated: true},\n"
    "    4: {name: zdb_pq, isolated: true}\n"
    "  },\n"
    "  rxThread: rx,\n"
    "  txThread: tx\n"
    "}\n", defines);


  ZiLog::start();

  ZmTrap::sigintFn(sigint);
  ZmTrap::trap();

  try {
    auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
    mx = new ZiMultiplex{ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};


    db = new Zdb();

    db->init(ZdbCf(cf), mx, ZdbHandler{
      .upFn = [](Zdb *, ZdbHost *host) {
	ZiLOG(Info, "zdbpqtest", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	  s << "ACTIVE (was " << id << ')';
	}));
      },
      .downFn = [](Zdb *, bool) { ZiLOG(Info, "zdbpqtest", "INACTIVE"); }
    });

    orders = db->initTable<Order>("order"); // might throw
    payments = db->initTable<Order>("payment");

    auto repairAllocator = Zdb_::tableBufAllocFn<zdbtest::RepairRow>(mx);
    auto replacement = Zdb_::tableBufAllocFn<zdbtest::RepairRow>(mx);
    auto codecAllocator = Zdb_::registerAppBufAllocator<CodecRow>(mx);
    auto diagnosticAllocator = Zdb_::registerAppBufAllocator<>(mx);
    if (!mx->start()) throw ZeEXCEPT(Fatal, "zdbpqtest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "zdbpqtest", "Zdb start failed");

    ZuTestCall(zdbtest::tableBufPolicy<Order>, orders.ptr(), payments.ptr());
    ZuTestCall(storeSize, options.connect.data());

    payments->run(1, [] {
      payments->find<0>(1, ZuFwdTuple("MISSING", uint64_t(0)),
	[](ZmRef<ZdbRow<Order>>) { done.post(); });
    });
    done.wait();

    if (options.hashTel)
      ZiLOG(Debug, "zdbpqtest", (ZeString{} << '\n' << Ztc::hashCSV()));

    if (options.heapTel)
      ZiLOG(Debug, "zdbpqtest", (ZeString{} << '\n' << Ztc::heapCSV()));

    ZuNBox<uint64_t> seqNo;

    orders->selectKeys<2>(
      ZuFwdTuple("FIX0"), 1, [&seqNo](auto max, unsigned) {
	using Key = ZuStructKeyT<Order, 2>;
	if (max.template is<Key>()) {
	  seqNo = max.template p<Key>().template p<1>();
	  ZiLOG(Info, "zdbpqtest", ([max = ZuMv(max)](auto &s) {
	    s << "maximum(FIX0): " << max.template p<Key>();
	  }));
	} else {
	  ZiLOG(Info, "zdbpqtest", ([max = ZuMv(max)](auto &s) {
	    s << "maximum(FIX0): EOR";
	  }));
	  done.post();
	}
      });
    done.wait();

    ZuNBox<uint64_t> id;

    if (*seqNo) {
      orders->run(0, [seqNo, &id]{
	orders->find<2>(0, ZuFwdTuple("FIX0", seqNo),
	  [seqNo, &id](ZmRef<ZdbRow<Order>> o) {
	    if (!o) {
	      id = {};
	      ZiLOG(Info, "zdbpqtest", ([seqNo](auto &s) {
		s << "find(FIX0, " << seqNo << "): (null)";
	      }));
	    } else {
	      id = o->data().orderID;
	      ZiLOG(Info, "zdbpqtest", ([seqNo, o = ZuMv(o)](auto &s) {
		s << "find(FIX0, " << seqNo
		  << "): refCount=" << o->refCount()
		  << ' ' << *o;
	      }));
	    }
	    done.post();
	  });
      });
      done.wait();

      ++seqNo;
    } else
      seqNo = 0;

    if (*id)
      ++id;
    else
      id = 0;

    orders->run(0, [&id, &seqNo] {
      ZdbRowRef<Order> o = new ZdbRow<Order>{orders, 0};
      bool inserted = false;
      orders->insert(o, [&id, &seqNo, &inserted](ZdbRow<Order> *o) {
	if (ZuUnlikely(!o)) return;
	ZuCArray<32> clOrdID;
	clOrdID << "order" << id;
	new (o->ptr())
	  Order{"IBM", id, "FIX0", clOrdID, seqNo, Side::Buy, {100}, {100}};
	o->data().flags.set(42);
	inserted = bool(o->commit());
	if (!inserted) return;
	id = o->data().orderID;
	seqNo = o->data().seqNo;
	ZiLOG(Info, "zdbpqtest", ([id, seqNo](auto &s) {
	  s << "orderID=" << id << " seqNo=" << seqNo;
	}));
      });
      if (!inserted) { done.post(); return; }
      // Repeating an insert must not fail the DB or add a durable row.
      ZdbRowRef<Order> duplicate = new ZdbRow<Order>{orders, 0};
      orders->insert(duplicate, [o](ZdbRow<Order> *row) {
	if (row) {
	  new (row->ptr()) Order{o->data()};
	  row->commit();
	}
	done.post();
      });
    });
    done.wait();

    orders->run(0, [id] {
      orders->find<0>(0, ZuFwdTuple("IBM", id),
	[id](ZmRef<ZdbRow<Order>> o) {
	  if (!o)
	    ZiLOG(Info, "zdbpqtest", ([id](auto &s) {
	      s << "find(IBM, " << id << "): (null)";
	    }));
	  else
	    ZiLOG(Info, "zdbpqtest", ([id, o = ZuMv(o)](auto &s) {
	      s << "find(IBM, " << id << "): " << *o;
	    }));
	  done.post();
	});
    });
    done.wait();

    orders->selectKeys<2>(ZuFwdTuple("FIX0"), 1, [](auto max, unsigned) {
      using Key = ZuStructKeyT<Order, 2>;
      if (max.template is<Key>()) {
	ZiLOG(Info, "zdbpqtest", ([max = ZuMv(max)](auto &s) {
	  s << "maximum(FIX0): " << max.template p<Key>();
	}));
      } else {
	ZiLOG(Info, "zdbpqtest", ([max = ZuMv(max)](auto &s) {
	  s << "maximum(FIX0): EOR";
	}));
	done.post();
      }
    });
    done.wait();

    if (id > 0) {
      orders->run(0, [id = id - 1]{
	orders->findUpd<0, ZuSeq<1>>(0, ZuFwdTuple("IBM", id),
	  [id](ZmRef<ZdbRow<Order>> o) {
	    if (!o) {
	      ZiLOG(Info, "zdbpqtest", ([id](auto &s) {
		s << "findUpd(IBM, " << id << "): (null)";
	      }));
	      return;
	    }
	    ZiLOG(Info, "zdbpqtest", ([id, data = o->data()](auto &s) {
	      s << "findUpd(IBM, " << id << "): " << data;
	    }));
	    ZuCArray<32> clOrdID;
	    clOrdID << "order" << id << "_1";
	    o->data().prices[0] = o->data().prices[0] + 42;
	    o->data().clOrdID = clOrdID;
	    o->commit();
	  });
	done.post();
      });
      done.wait();
    }

    if (id > 3) {
      orders->run(0, [id = id - 3]{
	orders->findDel<0>(0, ZuFwdTuple("IBM", id),
	  [id](ZmRef<ZdbRow<Order>> o) {
	    if (!o) {
	      ZiLOG(Info, "zdbpqtest", ([id](auto &s) {
		s << "findDel(IBM, " << id << "): (null)";
	      }));
	      done.post();
	      return;
	    }
	    ZiLOG(Info, "zdbpqtest", ([id, o](auto &s) {
	      s << "findDel(IBM, " << id << "): " << *o;
	    }));
	    o->commit();
	    done.post();
	  });
      });
      done.wait();
    }

    if (options.hashTel)
      ZiLOG(Debug, "zdbpqtest", (ZeString{} << '\n' << Ztc::hashCSV()));

    if (options.heapTel)
      ZiLOG(Debug, "zdbpqtest", (ZeString{} << '\n' << Ztc::heapCSV()));

    bool active = false;
    ZmBlock<>{}([&active](auto wake) {
      db->run([&active, wake = ZuMv(wake)]() mutable {
	active = db->active();
	wake();
      });
    });
    ZuCHECK(active, "DB remains active after repeated inserts");

    ZuTestCall(repairColumns, options.connect.data(), repairAllocator, replacement);
    ZuTestCall(codecBindings, codecAllocator);
    ZuTestCall(cursors);
    ZuTestCall(schemaMismatch, options.connect.data(), diagnosticAllocator);
#if !ZdbPQ_USE_PGXS
    ZuTestCall(metaMismatch, options.connect.data());
#endif

    db->stop(); // closes all tables

    mx->stop();

    orders = {};
    payments = {};
    db->final(); // calls Store::final()
    db = {};

  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
    gtfo();
  } catch (const ZeError &e) {
    ZiLOG(Fatal, "zdbpqtest", e.message());
    gtfo();
  } catch (...) {
    ZiLOG(Fatal, "zdbpqtest", "unknown exception");
    gtfo();
  }

  mx = {};

  ZiLog::stop();

  ZuCHECK(true, "PostgreSQL database lifecycle");
  return 0;
}
