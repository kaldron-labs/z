#include <stdlib.h>
#include <iostream>

#include <zof/ZuCmp.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZiMxConfig.hh>
#include <zof/ZdbMemStore.hh>
#include <zof/ZdfDBStore.hh>

struct Config {
  ZfCf::Union<>	mx;
  ZfCf::Union<>	db;
};
ZfStruct(, (Config, Cf),
  (mx, (Ctor<0>), UDT),
  (db, (Ctor<1>), UDT));

struct DB : ZmHeap<DB>, ZdbSagaDB {
  friend ZuStringT<"SDK.ZdfDB"> ZmHeapID(DB *);

  explicit DB(ZdfDB::Store &store_) : store{store_} { }

  ZdfDB::Store	&store;
  ZmSemaphore	active;
};

template <typename Slot, typename Saved = Slot, typename Column>
static bool roundTrip(ZmRef<Column> series, auto low, auto high)
{
  if (!series) return false;

  bool ready = false;
  auto wrote = ZmBlock<bool>{}([&series, &ready, high, low](auto done) {
    series->run([series, &ready, high, low, done]() mutable {
      if (!series->write([&ready, high, low, done](ZmRef<typename Column::Writer> writer) {
	ready = true;
	bool ok = writer->write(low) && writer->write(high) && writer->write(high);
	writer->stop([done, ok]() mutable { done(ok); });
      }, [&ready, done](ZeException) mutable {
	// Once acquired, the stop callback completes the round trip even on write failure.
	if (!ready) done(false);
      })) done(false);
    });
  });
  if (!wrote) return false;

  Slot values[3];
  Saved retained[3];
  auto checked = ZmBlock<bool>{}([&series, &values, &retained, low, high](auto done) {
    series->run([&series, &values, &retained, low, high, done]() mutable {
      series->read(0, values, [
	&values, &retained, s = series.ptr(), low, high, done
      ](ZdfDB::ReadResult result) mutable {
	if (!result.is<ZdfDB::ReadRange>()) return done(false);
	const auto [filled, next] = result.p<ZdfDB::ReadRange>();
	if (filled != 3 || next != 3 ||
	    values[0] != low || values[1] != high || values[2] != high)
	  return done(false);
	for (unsigned i = 0; i < 3; ++i) retained[i] = values[i];
	s->run([done]() mutable { done(true); });
      });
    });
  });
  return checked && retained[0] == low && retained[1] == high && retained[2] == high;
}

template <typename BaseDecoder>
static bool numbers(
  ZdfDB::Store &store, ZdfDB::IDString name, auto low, auto high)
{
  using Decoder = ZdfDB::DeltaDecoder<ZdfDB::DeltaDecoder<BaseDecoder>>;
  auto series = ZmBlock<ZmRef<ZdfDB::Column<Decoder>>>{}([&store, &name](auto done) {
    store.openColumn<Decoder, true>(0, ZuMv(name), done);
  });
  return roundTrip<typename ZdfDB::Column<Decoder>::Value>(ZuMv(series), low, high);
}

static bool direct(ZdfDB::Store &store, bool plugins)
{
  char text[1024];
  uint8_t bytes[1024];
  for (unsigned i = 0; i < sizeof(text); ++i) {
    text[i] = i % 2 ? 'X' : '\0';
    bytes[i] = i % 2 ? 0xff : 0;
  }

  using namespace ZdfDB;
  auto limit = plugins ? Compression::N : Compression::Raw + 1;
  for (Compression::T policy = Compression::Raw; policy < limit; ++policy) {
    auto suffix = Compression::name(policy);
    auto textSeries = ZmBlock<ZmRef<StrColumn>>{}([&store, suffix, policy](auto done) {
      store.openStrColumn<true>(0, IDString{} << "text/" << suffix, done, policy);
    });
    auto byteSeries = ZmBlock<ZmRef<ByteColumn>>{}([&store, suffix, policy](auto done) {
      store.openByteColumn<true>(0, IDString{} << "bytes/" << suffix, done, policy);
    });
    if (!roundTrip<ZuCSpan, CArray>(
	  ZuMv(textSeries), ZuCSpan{text, 1}, ZuCSpan{text, sizeof(text)}) ||
	!roundTrip<ZuBSpan, BArray>(
	  ZuMv(byteSeries), ZuBSpan{bytes, 1}, ZuBSpan{bytes, sizeof(bytes)}))
      return false;
  }
  return true;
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
  ZdfDB::Store store;
  ZdbCf dbCf{dbNode.p<const ZfCf::AnyNode *>()};
  auto limits = ZdfDB::Store::dbCf(cf, dbCf);
  ZmRef<DB> db = new DB{store};
  db->init(ZuMv(dbCf), mx, ZdbHandler{
    .upFn = [](Zdb *db, ZdbHost *) { static_cast<DB *>(db)->active.post(); },
    .downFn = [](Zdb *db, bool) { static_cast<DB *>(db)->store.close(); }
  }, new ZdbMem::Store{});
#ifdef _WIN32
  Zi::Path libdir{::_wgetenv(L"ZDF_LIBDIR")};
#else
  Zi::Path libdir{::getenv("ZDF_LIBDIR")};
#endif
  bool plugins = !!libdir;
  store.init(db, limits, ZuMv(libdir));
  Zdb_::SagaDefs defs;
  ZdfDB::Store::addSagas(defs);
  db->sagas(ZuMv(defs));
  bool started = mx->start();
  bool ok = started && db->start();
  if (ok) {
    db->active.wait();
    ok = ZmBlock<bool>{}([&store](auto done) {
      store.run(0, [&store, done]() mutable { store.open(done); });
    });
    ZuDecimal high{"99999999999999999999.999999999999999999"};
    ok = ok && high.value == ZuDecimal::maximum() &&
      numbers<ZdfDB::DecimalDecoder>(store, "decimal", -high, high) &&
      numbers<ZdfDB::IntDecoder>(store, "integer",
	ZuCmp<int128_t>::minimum(), ZuCmp<int128_t>::maximum()) &&
      roundTrip<ZuCSpan, ZdfDB::CArray>(ZmBlock<ZmRef<ZdfDB::SymColumn>>{}([&store](auto done) {
	store.openSymColumn<true>(0, "venue", done);
      }), ZuCSpan{}, ZuCSpan{"XNAS"}) && direct(store, plugins);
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
