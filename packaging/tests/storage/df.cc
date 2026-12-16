#include <iostream>

#include <zof/ZmBlock.hh>
#include <zof/ZiMxConfig.hh>
#include <zof/ZdbMemStore.hh>
#include <zof/ZdfStore.hh>

using Decoder = Zdf::DeltaDecoder<Zdf::DeltaDecoder<>>;
using Series = Zdf::Series<Decoder>;

struct Config {
  ZfCf::Union<>	mx;
  ZfCf::Union<>	db;
};
ZfStruct(, (Config, Cf),
  (mx, (Ctor<0>), UDT),
  (db, (Ctor<1>), UDT));

struct DB : ZmHeap<DB>, Zdb {
  friend ZuStringT<"SDK.DF.DB"> ZmHeapID(DB *);

  explicit DB(Zdf::Store &store_) : store{store_} { }

  Zdf::Store	&store;
  ZmSemaphore	active;
};

static bool roundTrip(Zdf::Store &store)
{
  auto series = ZmBlock<ZmRef<Series>>{}([&store](auto done) {
    store.openSeries<Decoder, true>(0, "decimal", done);
  });
  if (!series) return false;

  ZuDecimal high{"99999999999999999999.999999999999999999"};
  if (high.value != ZuDecimal::maximum()) return false;
  ZuDecimal low = -high;
  auto wrote = ZmBlock<bool>{}([&series, high, low](auto done) {
    series->run([series, high, low, done] {
      series->write([high, low, done](ZmRef<Series::Writer> writer) {
	if (writer->write(low) && writer->write(high) && writer->write(high))
	  writer->stop([done]() mutable { done(true); });
      }, [done](ZeException) mutable { done(false); });
    });
  });
  if (!wrote) return false;

  ZuDecimal values[3];
  auto result = ZmBlock<Zdf::ReadResult>{}([&series, &values](auto done) {
    series->run([series, &values, done]() mutable { series->read(0, values, done); });
  });
  return result.is<Zdf::ReadRange>() && result.p<Zdf::ReadRange>().filled == 3 &&
    values[0] == low && values[1] == high && values[2] == high;
}

int main() try
{
  auto config = ZfCf::scan(
    "db: {thread: db, hostID: self, hosts: {self: {standalone: true}},"
    "     store: {thread: store}, tables: {}},"
    "mx: {nThreads: 4, rxThread: rx, txThread: tx, threads: {"
    "  1: {name: rx, isolated: true}, 2: {name: tx, isolated: true},"
    "  3: {name: db, isolated: true}, 4: {name: store, isolated: true}}}");
  auto cf = config.p<1>().ptr();
  auto [mxNode, dbNode] = ZfCf::handler<Config>(cf).ctor();
  ZuPtr<ZiMultiplex> mx = new ZiMultiplex{
    ZiMxParams_load("mx", mxNode.p<const ZfCf::AnyNode *>())};
  Zdf::Store store;
  ZdbCf dbCf{dbNode.p<const ZfCf::AnyNode *>()};
  Zdf::Store::dbCf(cf, dbCf);
  ZmRef<DB> db = new DB{store};
  db->init(ZuMv(dbCf), mx, ZdbHandler{
    .upFn = [](Zdb *db, ZdbHost *) { static_cast<DB *>(db)->active.post(); },
    .downFn = [](Zdb *db, bool) { static_cast<DB *>(db)->store.close(); }
  }, new ZdbMem::Store{});
  store.init(db);
  bool started = mx->start();
  bool ok = started && db->start();
  if (ok) {
    db->active.wait();
    ok = ZmBlock<bool>{}([&store](auto done) {
      store.run(0, [&store, done]() mutable { store.open(done); });
    }) && roundTrip(store);
    ok = db->stop() && ok;
  }
  store.final();
  if (started) ok = mx->stop() && ok;
  db->final();
  return ok ? 0 : 1;
} catch (const ZeException &error) {
  std::cerr << error << '\n';
  return 1;
}
