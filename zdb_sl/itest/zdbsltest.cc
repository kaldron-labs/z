//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <math.h>
#include <sqlite3.h>
#include <string.h>

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTime.hh>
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
#include <zof/ZdbSL.hh>

#include "ZdbTest.hh"
#include "ZdbRepairTest.hh"
#include "zdbsltypes.hh"

#include "ZiTest.hh"

using namespace zdbtest;
using namespace zdbsltest;
using namespace ZuTestUtil;

// command line options

struct Options {
  ZuCSpan	module;
  ZuCSpan	connect;
  ZuCSpan	synchronous;
  bool		debug = false;
  bool		hashTel = false;
  bool		heapTel = false;
  bool		help = false;
};

ZfStruct(, (Options, CLI),
  (module,  (CLI::Opt<'m'>),					String),
  (connect, (CLI::Opt<'c'>),					String),
  (synchronous, (CLI::Opt<'s'>),				String),
  (debug,   (CLI::Flag<'d'>),					Bool),
  (hashTel, (CLI::Flag<'t'>, CLI::Long<"hash-tel">),		Bool),
  (heapTel, (CLI::Flag<'T'>, CLI::Long<"heap-tel">),		Bool),
  (help,    (CLI::Flag<'h'>),					Bool));

void usage()
{
  static const char *help =
    "Usage: zdbsltest [OPTION]...\n\n"
    "Options:\n"
    "      --help\t\tthis help\n"
    "  -m, --module=MODULE\tspecify data store module (default: $ZDB_MODULE)\n"
    "  -c, --connect=CONNECT\t"
      "specify data store connection (default: $ZDB_CONNECT)\n"
    "  -s, --synchronous=MODE\tSQLite NORMAL, FULL or OFF\n"
    "  -d, --debug\t\tenable Zdb debug logging\n"
    "  -t, --hash-tel\toutput hash table telemetry CSV at exit\n"
    "  -T, --heap-tel\toutput heap telemetry CSV at exit\n"
    ;

  ZiLOG(Error, "zdbsltest", help);
  ZiLog::stop();
  Zm::exit(1);
}

// database
ZmRef<Zdb> db;

// table
ZmRef<ZdbTable<Order>> orders;
ZmRef<ZdbTable<Order>> payments;
ZmRef<ZdbTable<AllTypes>> allTypes;

// multiplexer
ZuPtr<ZiMultiplex> mx;

ZmSemaphore done;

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
}

static void nonUnique()
{
  ZuTestScopeRT(nonUnique);
  for (uint64_t id: {uint64_t(900001), uint64_t(900002)}) {
    orders->run(0, [id]() {
      orders->findDel<0>(0, ZuFwdTuple("DUPSK", id),
	[](ZmRef<ZdbRow<Order>> row) {
	  if (row) row->commit();
	  done.post();
	});
    });
    done.wait();
  }
  for (uint64_t id: {uint64_t(900001), uint64_t(900002)}) {
    bool committed = false;
    orders->run(0, [id, &committed]() {
      ZdbRowRef<Order> row = new ZdbRow<Order>{orders, 0};
      orders->insert(ZuMv(row), [id, &committed](ZdbRow<Order> *row) {
	if (row) {
	  new (row->ptr()) Order{
	    "DUPSK", id, "same", "same", id, Side::Buy, {100}, {100}};
	  committed = row->commit();
	}
	done.post();
      });
    });
    done.wait();
    ZuCheckRT(committed, log_("insert duplicate secondary key"));
  }

  bool updated = false;
  orders->run(0, [&updated]() {
    orders->findUpd<1>(0, ZuFwdTuple("same", "same"),
      [&updated](ZmRef<ZdbRow<Order>> row) {
	if (row) {
	  row->data().prices[0] = 777;
	  updated = row->commit();
	}
	done.post();
      });
  });
  done.wait();
  ZuCheckRT(updated, log_("update one duplicate secondary-key match"));

  unsigned updatedRows = 0;
  for (uint64_t id: {uint64_t(900001), uint64_t(900002)}) {
    orders->run(0, [id, &updatedRows]() {
      orders->find<0>(0, ZuFwdTuple("DUPSK", id),
	[&updatedRows](ZmRef<ZdbRow<Order>> row) {
	  if (row && row->data().prices[0] == 777) ++updatedRows;
	  done.post();
	});
    });
    done.wait();
  }
  ZuCheckRT(updatedRows == 1, log_("secondary-key update changes one row"));

  bool removed = false;
  orders->run(0, [&removed]() {
    orders->findDel<1>(0, ZuFwdTuple("same", "same"),
      [&removed](ZmRef<ZdbRow<Order>> row) {
	if (row) removed = row->commit();
	done.post();
      });
  });
  done.wait();
  ZuCheckRT(removed, log_("delete one duplicate secondary-key match"));

  unsigned remaining = 0;
  for (uint64_t id: {uint64_t(900001), uint64_t(900002)}) {
    orders->run(0, [id, &remaining]() {
      orders->find<0>(0, ZuFwdTuple("DUPSK", id),
	[&remaining](ZmRef<ZdbRow<Order>> row) {
	  if (row) ++remaining;
	  done.post();
	});
    });
    done.wait();
  }
  ZuCheckRT(remaining == 1, log_("secondary-key delete removes one row"));
}

static void setTypes(AllTypes &v)
{
  v.id = 1;
  v.stringValue = ZuCSpan{"A\0B", 3};
  v.bytesValue = {0, 1, 255};
  v.boolValue = true;
  v.int8Value = INT8_MIN;
  v.uint8Value = UINT8_MAX;
  v.int16Value = INT16_MIN;
  v.uint16Value = UINT16_MAX;
  v.int32Value = INT32_MIN;
  v.uint32Value = UINT32_MAX;
  v.int64Value = INT64_MIN;
  v.uint64Value = UINT64_MAX;
  v.int128Value = -(int128_t(1)<<100) + 7;
  v.uint128Value = (uint128_t(1)<<100) + 9;
  v.floatValue = -1.25;
  v.realValue = -2.5f;
  v.mappedTime = {23};
  v.realVec = {-INFINITY, -0.0f, 1.5f, INFINITY, NAN};
  v.names = {"", "short", "a CStringVec element longer than builtin string storage"};
  v.decimalKey = ZuDecimal{"-99999999999999999999.999999999999999999"};
  v.decimalValue = ZuDecimal{"123.000000000000000001"};
  v.timeValue = ZuTime{-1, 999999999};
  v.dateTimeValue = ZuDateTime{
    ZuDateTime::Julian{-1}, 86399, 999999999};
  v.bitmapValue = ZtBitmap{"0,63,64,130"};
  v.ipValue = ZiIP{"2001:db8::1"};
  v.stringVec = {"", "alpha", ZuCSpan{"X\0Y", 3}};
  v.bytesVec = {{}, {0, 255}, {1, 2, 3}};
  v.int8Vec = {INT8_MIN, -1, 0, INT8_MAX};
  v.uint8Vec = {0, 1, UINT8_MAX};
  v.int16Vec = {INT16_MIN, -1, INT16_MAX};
  v.uint16Vec = {0, 1, UINT16_MAX};
  v.int32Vec = {INT32_MIN, -1, INT32_MAX};
  v.uint32Vec = {0, 1, UINT32_MAX};
  v.int64Vec = {INT64_MIN, -1, INT64_MAX};
  v.uint64Vec = {0, 1, UINT64_MAX};
  v.int128Vec = {-(int128_t(1)<<100), -1, (int128_t(1)<<100)};
  v.uint128Vec = {0, 1, (uint128_t(1)<<100)};
  v.floatVec = {-INFINITY, -0.0, 1.5, INFINITY, NAN};
  v.signedDecimalVec = {ZuDecimal{}, ZuDecimal{"0"}, v.decimalKey};
  v.decimalVec = {ZuDecimal{}, ZuDecimal{"0"}, ZuDecimal{"1.000000000000000001"}};
  v.timeVec = {ZuTime{}, ZuTime{-1, 999999999}, ZuTime{0, 0}};
  v.dateTimeVec = {
    ZuDateTime{},
    ZuDateTime{ZuDateTime::Julian{-1}, 86399, 999999999},
    ZuDateTime{ZuDateTime::Julian{0}, 0, 0}};
}

static bool checkTypes(const AllTypes &v)
{
  return v.id == 1 && v.stringValue == ZuCSpan{"A\0B", 3} &&
    v.bytesValue == TestBytes{0, 1, 255} && v.boolValue &&
    v.int8Value == INT8_MIN && v.uint8Value == UINT8_MAX &&
    v.int16Value == INT16_MIN && v.uint16Value == UINT16_MAX &&
    v.int32Value == INT32_MIN && v.uint32Value == UINT32_MAX &&
    v.int64Value == INT64_MIN && v.uint64Value == UINT64_MAX &&
    v.int128Value == -(int128_t(1)<<100) + 7 &&
    v.uint128Value == (uint128_t(1)<<100) + 9 &&
    v.mappedTime.sec == 23 && v.realValue == -2.5f && v.realVec.length() == 5 &&
    isinf(v.realVec[0]) && v.realVec[0] < 0 &&
    v.realVec[1] == 0 && v.realVec[2] == 1.5f &&
    isinf(v.realVec[3]) && v.realVec[3] > 0 && isnan(v.realVec[4]) &&
    v.names.length() == 3 && ZuCSpan{v.names[0]} == "" &&
    ZuCSpan{v.names[1]} == "short" &&
    ZuCSpan{v.names[2]} == "a CStringVec element longer than builtin string storage" &&
    v.floatValue == -1.25 &&
    v.decimalKey == ZuDecimal{"-99999999999999999999.999999999999999999"} &&
    v.decimalValue == ZuDecimal{"123.000000000000000001"} &&
    v.timeValue == ZuTime{-1, 999999999} &&
    v.dateTimeValue == ZuDateTime{
      ZuDateTime::Julian{-1}, 86399, 999999999} &&
    v.bitmapValue == ZtBitmap{"0,63,64,130"} &&
    v.ipValue == ZiIP{"2001:db8::1"} &&
    v.stringVec.length() == 3 && !v.stringVec[0] &&
    v.stringVec[1] == "alpha" && v.stringVec[2] == ZuCSpan{"X\0Y", 3} &&
    v.bytesVec == TestBytesVec{{}, {0, 255}, {1, 2, 3}} &&
    v.int8Vec == ZtArray<int8_t>{INT8_MIN, -1, 0, INT8_MAX} &&
    v.uint8Vec == ZtArray<uint8_t>{0, 1, UINT8_MAX} &&
    v.int16Vec == ZtArray<int16_t>{INT16_MIN, -1, INT16_MAX} &&
    v.uint16Vec == ZtArray<uint16_t>{0, 1, UINT16_MAX} &&
    v.int32Vec == ZtArray<int32_t>{INT32_MIN, -1, INT32_MAX} &&
    v.uint32Vec == ZtArray<uint32_t>{0, 1, UINT32_MAX} &&
    v.int64Vec == ZtArray<int64_t>{INT64_MIN, -1, INT64_MAX} &&
    v.uint64Vec == ZtArray<uint64_t>{0, 1, UINT64_MAX} &&
    v.int128Vec == ZtArray<int128_t>{
      -(int128_t(1)<<100), -1, (int128_t(1)<<100)} &&
    v.uint128Vec == ZtArray<uint128_t>{0, 1, (uint128_t(1)<<100)} &&
    v.floatVec.length() == 5 && isinf(v.floatVec[0]) &&
    // SQLite REAL normalizes signed zero; the memory store preserves it.
    v.floatVec[0] < 0 && v.floatVec[1] == 0 &&
    v.floatVec[2] == 1.5 && isinf(v.floatVec[3]) &&
    v.floatVec[3] > 0 && isnan(v.floatVec[4]) &&
    v.signedDecimalVec.length() == 3 && !*v.signedDecimalVec[0] && *v.signedDecimalVec[1] &&
    !v.signedDecimalVec[1] && v.signedDecimalVec[2] == v.decimalKey &&
    v.decimalVec == ZtArray<ZuDecimal>{
      ZuDecimal{}, ZuDecimal{"0"}, ZuDecimal{"1.000000000000000001"}} &&
    v.timeVec == ZtArray<ZuTime>{
      ZuTime{}, ZuTime{-1, 999999999}, ZuTime{0, 0}} &&
    v.dateTimeVec == ZtArray<ZuDateTime>{
      ZuDateTime{},
      ZuDateTime{ZuDateTime::Julian{-1}, 86399, 999999999},
      ZuDateTime{ZuDateTime::Julian{0}, 0, 0}};
}

static bool emptyTypes(const AllTypes &v)
{
  return !v.boolValue && !v.int8Value && !v.uint8Value &&
    !v.int16Value && !v.uint16Value && !v.int32Value && !v.uint32Value &&
    !v.int64Value && !v.uint64Value && !v.int128Value && !v.uint128Value &&
    v.mappedTime.sec == 23 && v.realValue == 0 && !v.realVec && !v.names &&
    v.floatValue == 0 && v.decimalKey == ZuDecimal{} && v.decimalValue == ZuDecimal{} &&
    v.timeValue == ZuTime{} && v.dateTimeValue == ZuDateTime{} &&
    !v.stringValue && !v.bytesValue && !v.bitmapValue && !v.ipValue &&
    !v.stringVec && !v.bytesVec && !v.int8Vec && !v.uint8Vec &&
    !v.int16Vec && !v.uint16Vec && !v.int32Vec && !v.uint32Vec &&
    !v.int64Vec && !v.uint64Vec && !v.int128Vec && !v.uint128Vec &&
    !v.floatVec && !v.signedDecimalVec && !v.decimalVec && !v.timeVec && !v.dateTimeVec;
}

static void types()
{
  ZuTestScopeRT(types);
  for (uint64_t id: {uint64_t{1}, uint64_t{2}}) {
    allTypes->run(0, [id] {
      allTypes->findDel<0>(0, ZuFwdTuple(id),
	[](ZmRef<ZdbRow<AllTypes>> row) {
	  if (row) row->commit();
	  done.post();
	});
    });
    done.wait();
  }

  bool committed = false;
  allTypes->run(0, [&committed] {
    ZdbRowRef<AllTypes> row = new ZdbRow<AllTypes>{allTypes, 0};
    allTypes->insert(ZuMv(row), [&committed](ZdbRow<AllTypes> *row) {
      if (row) {
	new (row->ptr()) AllTypes{};
	setTypes(row->data());
	committed = row->commit();
      }
      done.post();
    });
  });
  done.wait();
  ZuCheckRT(committed, log_("all type families insert"));

  bool emptyCommitted = false;
  allTypes->run(0, [&emptyCommitted] {
    ZdbRowRef<AllTypes> row = new ZdbRow<AllTypes>{allTypes, 0};
    allTypes->insert(ZuMv(row), [&emptyCommitted](ZdbRow<AllTypes> *row) {
      if (row) {
	new (row->ptr()) AllTypes{.id = 2};
	emptyCommitted = row->commit();
      }
      done.post();
    });
  });
  done.wait();
  ZuCheckRT(emptyCommitted, log_("empty type families insert"));

  if (!db->stop() || !db->start())
    throw ZeEXCEPT(Fatal, "zdbsltest", "all-types restart failed");

  bool matched = false;
  allTypes->run(0, [&matched] {
    allTypes->evict<0>(0, ZuFwdTuple(uint64_t{1}));
    allTypes->find<0>(0, ZuFwdTuple(uint64_t{1}),
      [&matched](ZmRef<ZdbRow<AllTypes>> row) {
	matched = row && checkTypes(row->data());
	done.post();
      });
  });
  done.wait();
  ZuCheckRT(matched, log_("all type families round trip"));

  bool emptyMatched = false;
  allTypes->run(0, [&emptyMatched] {
    allTypes->evict<0>(0, ZuFwdTuple(uint64_t{2}));
    allTypes->find<0>(0, ZuFwdTuple(uint64_t{2}),
      [&emptyMatched](ZmRef<ZdbRow<AllTypes>> row) {
	emptyMatched = row && row->data().id == 2 && emptyTypes(row->data());
	done.post();
      });
  });
  done.wait();
  ZuCheckRT(emptyMatched, log_("empty type families round trip"));

  unsigned count = 0;
  bool ordered = true;
  allTypes->nextKeys<2>(ZuFwdTuple(ZuDecimal{}), true, 3,
    [&count, &ordered](auto result, unsigned) {
      using Key = ZuStructKeyT<AllTypes, 2>;
      if (!result.template is<Key>()) { done.post(); return; }
      auto &key = result.template p<Key>();
      auto expected = count ? ZuDecimal{"-99999999999999999999.999999999999999999"} :
	ZuDecimal{};
      ordered &= count++ < 2 && key.template p<0>() == expected;
    });
  done.wait();
  ZuCheckRT(ordered && count == 2, log_("decimal null sorts before the negative endpoint"));

  for (bool clear : {true, false}) {
    bool updated = ZmBlock<bool>{}([clear](auto complete) {
      allTypes->run(0, [clear, complete = ZuMv(complete)]() mutable {
	allTypes->evict<0>(0, ZuFwdTuple(uint64_t{1}));
	allTypes->findUpd<0, ZuSeq<1, 2>>(0, ZuFwdTuple(uint64_t{1}),
	  [clear, complete = ZuMv(complete)](ZmRef<ZdbRow<AllTypes>> row) mutable {
	    if (!row) { complete(false); return; }
	    if (clear) row->data() = AllTypes{.id = 1};
	    else setTypes(row->data());
	    complete(row->commit());
	  });
      });
    });
    ZuCheckRT(updated, log_("cold update of all type families"));
    bool matched = ZmBlock<bool>{}([clear](auto complete) {
      allTypes->run(0, [clear, complete = ZuMv(complete)]() mutable {
	allTypes->evict<0>(0, ZuFwdTuple(uint64_t{1}));
	allTypes->find<0>(0, ZuFwdTuple(uint64_t{1}),
	  [clear, complete = ZuMv(complete)](ZmRef<ZdbRow<AllTypes>> row) mutable {
	    complete(row && (clear ?
	      row->data().id == 1 && emptyTypes(row->data()) : checkTypes(row->data())));
	  });
      });
    });
    ZuCheckRT(matched, log_("cold read after whole-field update"));
  }
  bool removed = ZmBlock<bool>{}([](auto complete) {
    allTypes->run(0, [complete = ZuMv(complete)]() mutable {
      allTypes->evict<0>(0, ZuFwdTuple(uint64_t{1}));
      allTypes->findDel<1>(0, ZuFwdTuple(ZuTime{-1, 999999999},
	ZuDateTime{ZuDateTime::Julian{-1}, 86399, 999999999}),
	[complete = ZuMv(complete)](ZmRef<ZdbRow<AllTypes>> row) mutable {
	  complete(row && row->data().id == 1 && row->commit());
	});
    });
  });
  ZuCheckRT(removed, log_("cold secondary-key delete of all type families"));
  bool absent = ZmBlock<bool>{}([](auto complete) {
    allTypes->run(0, [complete = ZuMv(complete)]() mutable {
      allTypes->find<0>(0, ZuFwdTuple(uint64_t{1}),
	[complete = ZuMv(complete)](ZmRef<ZdbRow<AllTypes>> row) mutable {
	  complete(!row);
	});
    });
  });
  ZuCheckRT(absent, log_("primary key absent after secondary-key delete"));
}

static Ztc::DBTelemetry telemetry()
{
  // Drain a pending store operation and the refresh continuation it may
  // enqueue behind the first marker.
  const unsigned sid = mx->sid("zdb_sl");
  ZmBlock<>{}([sid](auto wake) {
    mx->run([sid, wake = ZuMv(wake)]() mutable {
      mx->run([wake = ZuMv(wake)]() mutable { wake(); }, sid);
    }, sid);
  });
  Ztc::DBTelemetry data;
  db->telemetry(data);
  return data;
}

static void storeSize()
{
  ZuTestScope(storeSize);
  auto initial = telemetry();
  ZuCheck(initial.sizeBasis == Zdb_::SizeBasis::Disk);
  ZuCheck(initial.sizeBytes > 0);
  ZuCheck(initial.sizeTime > 0);

  // The committed value adds overflow pages to the WAL. Close checkpoints
  // those pages into the main database and removes the WAL and SHM files.
  payments->run(0, [] {
    ZdbRowRef<Order> row = new ZdbRow<Order>{payments, 0};
    payments->insert(ZuMv(row), [](ZdbRow<Order> *row) {
      if (row) {
	new (row->ptr()) Order{
	  "size", 1, "size", "size", 1, Side::Buy, {}, {}};
	row->data().prices.length(32768);
	for (int &price : row->data().prices) price = 100;
	row->commit();
      }
      done.post();
    });
  });
  done.wait();
  auto grown = telemetry();
  ZuCheck(grown.sizeBytes > initial.sizeBytes);
  ZuCheck(grown.sizeTime > initial.sizeTime);
  ZuCheck(grown.nRows == initial.nRows + 1);

  ZuCheck(db->stop());
  auto checkpoint = telemetry();
  ZuCheck(checkpoint.sizeTime > grown.sizeTime);
  ZuCheck(checkpoint.sizeBytes > 0);
  ZuCheck(checkpoint.sizeBytes < grown.sizeBytes);
  ZuCheck(db->start());
  auto reopened = telemetry();
  ZuCheck(reopened.sizeBasis == Zdb_::SizeBasis::Disk);
  ZuCheck(reopened.sizeBytes >= checkpoint.sizeBytes);
  ZuCheck(reopened.sizeTime > checkpoint.sizeTime);
  ZuCheck(reopened.nRows == grown.nRows);

  payments->run(0, [] {
    payments->findDel<0>(0, ZuFwdTuple("size", uint64_t(1)),
      [](ZmRef<ZdbRow<Order>> row) {
	if (row) row->commit();
	done.post();
      });
  });
  done.wait();
}

static void latchedWrites()
{
  ZuTestScopeRT(latchedWrites);
  using namespace Zdb_;
  const auto firstID = "latch_first";
  const auto otherID = "latch_other";
  auto store = dynamic_cast<ZdbSL::Store *>(db->store());
  ZuCheckRT(store);
  if (!store) return;

  auto alloc = allTypes->bufAllocFn(0);
  ZuCheckRT(alloc.allocator());
  if (!alloc.allocator()) return;
  SchemaBuf schemaBuf;
  auto schema = Schema::generate<AllTypes>(schemaBuf);
  using KeyIDs = ZuStructKeyIDs<AllTypes>;
  ZuArray<ZfVFieldSpan, KeyIDs::N> keys(KeyIDs::N, false);
  ZuUnroll::all<KeyIDs>([&keys](auto I) {
    keys[I] = SplitKey<AllTypes, I>::storeFields();
  });
  auto open = [store, schema, &keys, &alloc](const char *id) {
    return ZmBlock<OpenResult>{}([store, id, schema, &keys, &alloc](auto wake) {
      store->open(false, IDString{id}, ZfVFields<AllTypes>(), keys,
	schema, alloc, ZuMv(wake));
    });
  };
  auto close = [](StoreTbl *table) {
    ZmBlock<>{}([table](auto wake) { table->close(ZuMv(wake)); });
  };
  auto first = open(firstID);
  auto other = open(otherID);
  ZuCheckRT(first.is<OpenData>() && other.is<OpenData>());
  if (!first.is<OpenData>() || !other.is<OpenData>()) {
    if (first.is<OpenData>()) close(first.p<OpenData>().storeTbl);
    if (other.is<OpenData>()) close(other.p<OpenData>().storeTbl);
    return;
  }
  auto &firstData = first.p<OpenData>();
  auto &otherData = other.p<OpenData>();
  auto table = firstData.storeTbl;
  auto second = otherData.storeTbl;
  ZuCheckRT(firstData.count == 0 && otherData.count == 0);
  const UN base = firstData.un[0] == nullUN() ? 0 : firstData.un[0] + 1;
  const SN baseSN = firstData.sn == nullSN() ? 0 : firstData.sn + 1;
  auto buffer = [&alloc](const char *id, uint64_t key, UN un, SN sn, VN vn, Shard shard) {
    Builder builder{alloc.allocator()->allocBuf(), Zfb::BufferAlign<AllTypes>::N};
    auto nested = builder.startNested();
    auto data = builder.endNested(nested, Zfb::save(builder, AllTypes{.id = key}));
    builder.finish(saveMsg(builder,
      saveRecord(builder, id, un, sn, vn, shard, data), Msg::Tag::Replication));
    return saveHdr(builder);
  };
  auto drain = [store] {
    ZmBlock<>{}([store](auto wake) { store->run(ZuMv(wake)); });
  };
  struct Completion {
    unsigned		calls = 0;
    CommitResult	result;

    bool ok() const { return calls == 1 && result.is<void>(); }
    bool failed() const { return calls == 1 && result.is<Event>(); }
  };
  auto write = [](Completion &completion, StoreTbl *table, ZmRef<IOBuf> buf) {
    table->write(ZuMv(buf), [&completion](ZmRef<IOBuf>, CommitResult result) {
      ++completion.calls;
      completion.result = ZuMv(result);
    });
  };
  auto submit = [&write, &drain](StoreTbl *table, ZmRef<IOBuf> buf) {
    Completion completion;
    write(completion, table, ZuMv(buf));
    drain();
    return completion;
  };
  ZuCheckRT(submit(table, buffer(firstID, 1, base, baseSN, 0, 0)).ok());

  Completion completions[5];
  bool dbHeld = false;
  ZmSemaphore dbRelease;
  ZmBlock<>{}([&dbHeld, &dbRelease](auto wake) {
    db->run([&dbHeld, &dbRelease, wake = ZuMv(wake)]() mutable {
      wake();
      dbHeld = dbRelease.timedwait(Zm::now(30)) == 0;
    });
  });
  unsigned commits = 0;
  bool storeHeld = false;
  ZmSemaphore storeRelease;
  ZmBlock<>{}([store, &commits, &storeHeld, &storeRelease](auto wake) {
    store->run([store, &commits, &storeHeld, &storeRelease, wake = ZuMv(wake)]() mutable {
      sqlite3_commit_hook(store->conn(), [](void *arg) -> int {
	return ++*static_cast<unsigned *>(arg) == 1;
      }, &commits);
      wake();
      storeHeld = storeRelease.timedwait(Zm::now(30)) == 0;
    });
  });
  for (unsigned i = 0; i < 3; ++i)
    write(completions[i], table,
      buffer(firstID, i + 2, base + i + 1, baseSN + i + 1, 0, 0));
  storeRelease.post();
  drain();

  // Also exercise the duplicate shortcut and a different table and shard.
  write(completions[3], table, buffer(firstID, 1, base, baseSN, 0, 0));
  const UN otherUN = otherData.un[1] == nullUN() ? 0 : otherData.un[1] + 1;
  write(completions[4], second, buffer(otherID, 5, otherUN, baseSN + 4, 0, 1));
  bool rolledBack = ZmBlock<bool>{}([store](auto wake) {
    store->run([store, wake = ZuMv(wake)]() mutable {
      sqlite3_commit_hook(store->conn(), nullptr, nullptr);
      wake(sqlite3_get_autocommit(store->conn()));
    });
  });
  dbRelease.post();
  ZmBlock<>{}([](auto wake) { db->run(ZuMv(wake)); });

  ZuCheckRT(dbHeld && storeHeld);
  ZuCheckRT(rolledBack && commits == 1, log_("one commit veto and no later commit"));
  for (const auto &completion : completions) ZuCheckRT(completion.failed());
  if (completions[0].result.is<Event>()) {
    ZeString diagnostic;
    diagnostic << completions[0].result.p<Event>();
    ZuCheckRT(strstr(diagnostic.data(), "commit transaction failed"));
  }

  close(table);
  close(second);
  if (!db->stop())
    throw ZeEXCEPT(Fatal, "zdbsltest", "latched store stop failed");
  ZuCheckRT(submit(table, buffer(firstID, 6, base + 1, baseSN + 1, 0, 0)).failed());
  if (!db->start())
    throw ZeEXCEPT(Fatal, "zdbsltest", "latched store restart failed");
  auto reopened = open(firstID);
  auto otherReopened = open(otherID);
  ZuCheckRT(reopened.is<OpenData>() && otherReopened.is<OpenData>());
  if (!reopened.is<OpenData>() || !otherReopened.is<OpenData>()) {
    if (reopened.is<OpenData>()) close(reopened.p<OpenData>().storeTbl);
    if (otherReopened.is<OpenData>()) close(otherReopened.p<OpenData>().storeTbl);
    return;
  }
  const auto &durable = reopened.p<OpenData>();
  const auto &otherDurable = otherReopened.p<OpenData>();
  ZuCheckRT(durable.storeTbl == table && otherDurable.storeTbl == second);
  ZuCheckRT(durable.count == 1 && durable.un[0] == base && durable.sn == baseSN);
  ZuCheckRT(otherDurable.count == 0 && otherDurable.un[1] == otherData.un[1]);

  auto row = ZmBlock<RowResult>{}([table, base](auto wake) {
    table->recover(0, base, ZuMv(wake));
  });
  ZuCheckRT(row.is<RowData>());
  if (row.is<RowData>()) {
    auto record = record_(msg_(row.p<RowData>().buf->hdr()));
    auto value = Zdb_::data<AllTypes>(record);
    ZuCheckRT(value && value.get<ZfField(AllTypes, id)>() == 1);
  }
  ZuCheckRT(submit(table, buffer(firstID, 6, base + 1, baseSN + 1, 0, 0)).ok());
  ZuCheckRT(submit(table, buffer(firstID, 1, base + 2, baseSN + 2, -1, 0)).ok());
  ZuCheckRT(submit(table, buffer(firstID, 6, base + 3, baseSN + 3, -1, 0)).ok());
  close(table);
  close(second);
}

int main(int argc_, char **argv)
{
  ZiTest::init("zdbsltest");
  ZuTestMain();
  Options options;
  int argc;
  try {
    argc = ZfCLI::load(options, argc_, argv);
  } catch (const ZeException &e) {
    ZiLOG(Error, "zdbsltest", (ZeString{} << e));
    ZiLog::stop();
    usage();
  }
  if (argc != 1) usage();
  if (options.help) usage();
  if (!options.connect.data()) options.connect = getenv("ZDB_CONNECT");
  if (!options.synchronous.data()) {
    auto mode = getenv("ZDB_SYNCHRONOUS");
    options.synchronous = mode ? mode : "NORMAL";
  }
  ZtString<> moduleEnv;
  if (!options.module)
    if (auto path = Zt::getpath("ZDB_MODULE"))
      options.module = moduleEnv = path;
  if (!options.module) {
    ZiLOG(Error, "zdbsltest", "set ZDB_MODULE or use --module=MODULE");
    ZiLog::stop();
    Zm::exit(1);
  }
  if (!options.connect) {
    ZiLOG(Error, "zdbsltest", "set ZDB_CONNECT or use --connect=CONNECT");
    ZiLog::stop();
    Zm::exit(1);
  }

  ZmRef<ZfCf::Defines> defines = new ZfCf::Defines();
  defines->add(ZfCf::DefKey{"MODULE"}, ZfCf::DefVal{options.module});
  defines->add(ZfCf::DefKey{"CONNECT"}, ZfCf::DefVal{options.connect});
  defines->add(
    ZfCf::DefKey{"SYNCHRONOUS"}, ZfCf::DefVal{options.synchronous});
  defines->add(
    ZfCf::DefKey{"DEBUG"}, ZfCf::DefVal{options.debug ? "true" : "false"});
  auto cf = inlineCf(
    "thread: zdb,\n"
    "shards: 4,\n"
    "hostID: 0,\n"
    "hosts: {0: {standalone: true}},\n"
    "store: {\n"
    "  thread: zdb_sl,\n"
    "  module: ${MODULE},\n"
    "  connect: ${CONNECT},\n"
    "  synchronous: ${SYNCHRONOUS}\n"
    "},\n"
    "tables: {order: {warmup: true}, payment: {}, all_types: {}},\n"
    "debug: ${DEBUG},\n"
    "mx: {\n"
    "  nThreads: 4,\n"
    "  threads: {\n"
    "    1: {name: rx, isolated: true},\n"
    "    2: {name: tx, isolated: true},\n"
    "    3: {name: zdb, isolated: true},\n"
    "    4: {name: zdb_sl, isolated: true}\n"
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
	ZiLOG(Info, "zdbsltest", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	  s << "ACTIVE (was " << id << ')';
	}));
      },
      .downFn = [](Zdb *, bool) { ZiLOG(Info, "zdbsltest", "INACTIVE"); }
    });

    orders = db->initTable<Order>("order"); // might throw
    payments = db->initTable<Order>("payment");
    allTypes = db->initTable<AllTypes>("all_types");

    auto repairAllocator = Zdb_::tableBufAllocFn<zdbtest::RepairRow>(mx);
    auto replacement = Zdb_::tableBufAllocFn<zdbtest::RepairRow>(mx);
    if (!mx->start()) throw ZeEXCEPT(Fatal, "zdbsltest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "zdbsltest", "Zdb start failed");

    ZuTestCall(zdbtest::tableBufPolicy<Order>, orders.ptr(), payments.ptr());
    ZuTestCall(zdbtest::tableBufPolicy<AllTypes>, allTypes.ptr());
    ZuTestCall((zdbtest::repairBindings<true>), db->store(), repairAllocator, replacement);

    payments->run(1, [] {
      payments->find<0>(1, ZuFwdTuple("MISSING", uint64_t(0)),
	[](ZmRef<ZdbRow<Order>>) { done.post(); });
    });
    done.wait();

    if (options.hashTel)
      ZiLOG(Debug, "zdbsltest", (ZeString{} << '\n' << Ztc::hashCSV()));

    if (options.heapTel)
      ZiLOG(Debug, "zdbsltest", (ZeString{} << '\n' << Ztc::heapCSV()));

    ZuNBox<uint64_t> seqNo;

    orders->selectKeys<2>(
      ZuFwdTuple("FIX0"), 1, [&seqNo](auto max, unsigned) {
	using Key = ZuStructKeyT<Order, 2>;
	if (max.template is<Key>()) {
	  seqNo = max.template p<Key>().template p<1>();
	  ZiLOG(Info, "zdbsltest", ([max = ZuMv(max)](auto &s) {
	    s << "maximum(FIX0): " << max.template p<Key>();
	  }));
	} else {
	  ZiLOG(Info, "zdbsltest", ([max = ZuMv(max)](auto &s) {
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
	      ZiLOG(Info, "zdbsltest", ([seqNo](auto &s) {
		s << "find(FIX0, " << seqNo << "): (null)";
	      }));
	    } else {
	      id = o->data().orderID;
	      ZiLOG(Info, "zdbsltest", ([seqNo, o = ZuMv(o)](auto &s) {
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
	ZiLOG(Info, "zdbsltest", ([id, seqNo](auto &s) {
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
	    ZiLOG(Info, "zdbsltest", ([id](auto &s) {
	      s << "find(IBM, " << id << "): (null)";
	    }));
	  else
	    ZiLOG(Info, "zdbsltest", ([id, o = ZuMv(o)](auto &s) {
	      s << "find(IBM, " << id << "): " << *o;
	    }));
	  done.post();
	});
    });
    done.wait();

    orders->selectKeys<2>(ZuFwdTuple("FIX0"), 1, [](auto max, unsigned) {
      using Key = ZuStructKeyT<Order, 2>;
      if (max.template is<Key>()) {
	ZiLOG(Info, "zdbsltest", ([max = ZuMv(max)](auto &s) {
	  s << "maximum(FIX0): " << max.template p<Key>();
	}));
      } else {
	ZiLOG(Info, "zdbsltest", ([max = ZuMv(max)](auto &s) {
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
	      ZiLOG(Info, "zdbsltest", ([id](auto &s) {
		s << "findUpd(IBM, " << id << "): (null)";
	      }));
	      return;
	    }
	    ZiLOG(Info, "zdbsltest", ([id, data = o->data()](auto &s) {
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
	      ZiLOG(Info, "zdbsltest", ([id](auto &s) {
		s << "findDel(IBM, " << id << "): (null)";
	      }));
	      done.post();
	      return;
	    }
	    ZiLOG(Info, "zdbsltest", ([id, o](auto &s) {
	      s << "findDel(IBM, " << id << "): " << *o;
	    }));
	    o->commit();
	    done.post();
	  });
      });
      done.wait();
    }

    if (options.hashTel)
      ZiLOG(Debug, "zdbsltest", (ZeString{} << '\n' << Ztc::hashCSV()));

    if (options.heapTel)
      ZiLOG(Debug, "zdbsltest", (ZeString{} << '\n' << Ztc::heapCSV()));

    bool active = false;
    ZmBlock<>{}([&active](auto wake) {
      db->run([&active, wake = ZuMv(wake)]() mutable {
	active = db->active();
	wake();
      });
    });
    ZuCHECK(active, "DB remains active after repeated inserts");

    ZuTestCall(cursors);
    ZuTestCall(nonUnique);
    ZuTestCall(types);
    ZuTestCall(storeSize);
    ZuTestCall(latchedWrites);

    db->stop(); // closes all tables

    mx->stop();

    orders = {};
    payments = {};
    allTypes = {};
    db->final(); // calls Store::final()
    db = {};

  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
    gtfo();
  } catch (const ZeError &e) {
    ZiLOG(Fatal, "zdbsltest", e.message());
    gtfo();
  } catch (...) {
    ZiLOG(Fatal, "zdbsltest", "unknown exception");
    gtfo();
  }

  mx = {};

  ZiLog::stop();

  ZuCHECK(true, "SQLite database lifecycle");
  return 0;
}
