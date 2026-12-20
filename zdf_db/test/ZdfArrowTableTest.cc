//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZmBlock.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMxConfig.hh>
#include <zof/ZdfDBStore.hh>
#include <zof/ZdfDBTest.hh>

#include "ZdfTestCf.hh"
#include "ZdfTestBatch.hh"
#include "ZiTest.hh"
#include "../../zdf_arrow/test/ZdfArrowTest.hh"

using namespace ZuTestUtil;
using namespace ZdfArrowTest;

struct Price {
  double	price;
};
ZfStruct(, Price, (price, (Series), Float));

struct Quote {
  double	price;
  int32_t	size;
};
ZfStruct(, Quote,
  (price,	(Series),	Float),
  (size,	(Series),	Int32));

using TableRef = ZmRef<ZdfDB::Table>;
using Writer = ZmRef<ZdfDB::TblWriter>;

// Both IPC endpoints retire before the consumer receives the native columns.
static Batch exchange(Batch input, Metadata meta)
{
  Bytes bytes;
  unsigned completions = 0;
  auto settled = [&completions](Result<> result) {
    if (ok(ZuMv(result))) ++completions;
  };
  StreamWriter writer{collect(bytes)};
  if (!ok(writer.open(*input, meta, Compression::Plain, settled)) ||
      !ok(writer.write(input, settled)) || !ok(writer.finish(settled)) ||
      completions != 3 || writer.context().outRows != input->rows) return {};
  Batch output;
  bool match = false;
  StreamReader reader{
    [&match, meta](Metadata fields) {
      if (fields.fields.length() != meta.fields.length()) return;
      for (unsigned i = 0; i < meta.fields.length(); ++i)
	if (fields.fields[i].name != meta.fields[i].name ||
	    fields.fields[i].type != meta.fields[i].type) return;
      match = true;
    },
    [&output](Batch batch) { output = ZuMv(batch); }, settled};
  if (!ok(reader.feed(Buffer{bytes})) || !ok(reader.finish()) || !match ||
      completions != 4 || reader.context().outRows != input->rows) return {};
  return output;
}

static bool append(TableRef frame, Batch input)
{
  bool failed = false;
  bool acquired = false;
  return ZmBlock<bool>{}([frame, input, &failed, &acquired](auto signal) {
    ZmFn<void(bool), ZmFnHeapID<"ZdfArrow.TableRef.Done">> done{ZuMv(signal)};
    frame->run([frame, input, &failed, &acquired, done] {
      constexpr Zdf::WriteColumn bindings[]{{0, 0}, {1, 1}};
      auto ready = [input, &failed, &acquired, done, at = frame->count()](Writer writer) {
	acquired = true;
	auto finish = [writer, &failed, done](bool success) {
	  writer->stop([success, &failed, done] { done(success && !failed); });
	};
	if (!writer->write(at, input, 0, input->rows, [
	  finish, input
	](const Zdf::TblWriteContext &ctx) {
	  finish(!ctx.error.type() && ctx.outRows == input->rows);
	})) finish(false);
      };
      auto error = [&failed, &acquired, done](Zdf::Event e) {
	failed = true;
	ZiLogEvent(ZuMv(e));
	if (!acquired) done(false);
      };
      if (!frame->write(*input, {bindings, input->columns.length()}, ready, error))
	done(false);
    });
  });
}

static bool roundTrip(ZdfDB::Store &store)
{
  const Zdf::TableKey key{"ipc", "quotes"};
  double prices[115];
  int32_t sizes[10];
  for (unsigned i = 0; i < 115; ++i) prices[i] = i + .25;
  for (unsigned i = 0; i < 10; ++i) sizes[i] = 205 + i;
  FieldMeta fields[]{{"price", ZfFieldTC::FloatVec}, {"size", ZfFieldTC::Int32Vec}};
  {
    auto input = exchange(batch(105, column<double>({prices, 105})), {{fields, 1}});
    if (!input) return false;
    auto frame = ZmBlock<TableRef>{}([&key, &store](auto done) {
      store.openTbl(key, {1, 0, 0}, ZfSchema<Price>::instance(),
	ZdfDB::OpenMode::CreateIfMissing, ZuMv(done));
    });
    if (!frame || !append(frame, ZuMv(input))) return false;
  }
  {
    auto input = exchange(batch(10, column<double>({prices + 105, 10}), column(sizes)), {fields});
    if (!input) return false;
    auto frame = ZmBlock<TableRef>{}([&key, &store](auto done) {
      store.openTbl(key, {1, 1, 0}, ZfSchema<Quote>::instance(),
	ZdfDB::OpenMode::FindOnly, ZuMv(done));
    });
    if (!frame || !append(frame, ZuMv(input))) return false;
  }
  auto frame = ZmBlock<TableRef>{}([&key, &store](auto done) { store.openTbl(key, ZuMv(done)); });
  if (!frame || frame->columns().length() != 2) return false;
  FieldMeta reopened[2];
  for (unsigned i = 0; i < 2; ++i) {
    auto field = frame->columns()[i].field;
    int code = field->type->code;
    if (code != ZfFieldTC::Float && code != ZfFieldTC::Int32) return false;
    reopened[i] = {field->name, code == ZfFieldTC::Float ?
      ZfFieldTC::FloatVec : ZfFieldTC::Int32Vec};
  }
  Batch output = new Zdf::Table;
  auto price = zdftest::column<double>(*output, 8);
  auto size = zdftest::column<int32_t>(*output, 6);
  for (unsigned first : {102U, 114U, 115U, 116U}) {
    output->rows = 0;
    output->columns[0]->data = ZuSpan<double>{price.data(), 0};
    output->columns[1]->data = ZuSpan<int32_t>{size.data(), 0};
    bool invalid = first == 116;
    if (invalid) output->columns[1]->data = ZuSpan<int32_t>{size.data(), 1};
    auto count = first == 102 ? 6 : first == 114 ? 1 : 0;
#ifdef Zdf_TEST
    static ZdfDB::TestState probe;
    probe.readHead = 102;
#endif
    if (!ZmBlock<bool>{}([frame, output, first, count](auto signal) {
      ZmFn<void(bool), ZmFnHeapID<"ZdfArrow.TableRef.Done">> done{ZuMv(signal)};
      frame->run([frame, output, first, count, done] {
	auto request = first;
#ifdef Zdf_TEST
	// A real purge requires an entire index page of blocks.
	ZdfDB::testState() = &probe;
	if (first == 102) request = 100;
#endif
	frame->read(request, output, [first, count, done](const Zdf::TblReaderContext &ctx) {
#ifdef Zdf_TEST
	  ZdfDB::testState() = nullptr;
#endif
	  done(bool(ctx.error.type()) == (first == 116) && ctx.outRows == count &&
	    ctx.next == first + count);
	});
      });
    })) return false;
    if (output->rows != count || values<double>(output, 0).length() != count ||
	values<int32_t>(output, 1).length() != count || output->columns[0]->size != 8 ||
	output->columns[1]->size != 6) return false;
    auto result = exchange(output, {reopened});
    if (!result || result->rows != count) return false;
    for (unsigned i = 0; i < count; ++i)
      if (values<double>(result, 0)[i] != prices[first + i] ||
	  values<int32_t>(result, 1)[i] !=
	    (first + i < 105 ? ZuCmp<int32_t>::null() : sizes[first + i - 105])) return false;
  }
  return true;
}

int main(int argc, char **argv)
{
  ZiTest::init("ZdfArrowTableTest");
  parse(argc, argv);
  ZuTestMain();
  ZiLog::start();
  ZdfDB::Store store;
  ZmRef<ZdbSagaDB> db = new zdftest::SagaDB{};
  auto cf = zdftest::testCf({}, {}, true);
  auto fields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
  ZdbCf config{fields.zdb.p<const ZfCf::AnyNode *>()};
  auto limits = ZdfDB::Store::dbCf(cf, config);
  static ZmSemaphore ready;
  static ZdfDB::Store *active;
  active = &store;
  db->init(ZuMv(config), &mx, ZdbHandler{
    .upFn = [](Zdb *, ZdbHost *) { ready.post(); },
    .downFn = [](Zdb *, bool) { active->close(); }
  }, zdftest::testStore({}));
  store.init(db, limits);
  Zdb_::SagaDefs defs;
  ZdfDB::Store::addSagas(defs);
  db->sagas(ZuMv(defs));
  bool started = mx.start() && db->start();
  bool passed = false;
  if (started) {
    ready.wait();
    if (ZmBlock<bool>{}([&store](auto signal) {
      ZmFn<void(bool), ZmFnHeapID<"ZdfArrow.TableRef.Done">> done{ZuMv(signal)};
      store.run(0, [&store, done] { store.open([done](bool ok) { done(ok); }); });
    })) passed = roundTrip(store);
    db->stop();
  }
  store.final();
  db->final();
  active = nullptr;
  mx.stop();
  ZuCHECK(started && passed, "native Arrow to dataframe, reopen and export");
  ZiLog::stop();
  return 0;
}
