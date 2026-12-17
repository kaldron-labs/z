#include <cstdlib>
#include <iostream>

#include <zof/ZuCmp.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZiMxConfig.hh>
#include <zof/ZdbMemStore.hh>
#include <zof/ZdfStore.hh>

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

template <typename Slot, typename Series>
static bool roundTrip(ZmRef<Series> series, auto low, auto high, bool encoded = false)
{
  if (!series) return false;

  bool ready = false;
  auto wrote = ZmBlock<bool>{}([&series, &ready, high, low](auto done) {
    series->run([series, &ready, high, low, done]() mutable {
      if (!series->write([&ready, high, low, done](ZmRef<typename Series::Writer> writer) {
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

  Slot values[3], retained[3];
  auto checked = ZmBlock<bool>{}([&](auto done) {
    series->run([&, done]() mutable {
      series->read(0, values, [&, done](Zdf::ReadResult result) mutable {
	if (!result.is<Zdf::ReadRange>()) return done(false);
	const auto [filled, next] = result.p<Zdf::ReadRange>();
	if (filled != 3 || next != 3 ||
	    values[0] != low || values[1] != high || values[2] != high)
	  return done(false);
	if constexpr (requires(Slot &slot) { slot.own(); }) {
	  for (unsigned i = 0; i < 3; ++i) {
	    auto &value = values[i];
	    bool owned = encoded && i;
	    if (value.mutable_() != owned) return done(false);
	    auto *source = value.data();
	    if (!owned) value.own();
	    retained[i] = ZuMv(value);
	    if (!retained[i].mutable_() || (retained[i].data() == source) != owned)
	      return done(false);
	  }
	}
	done(true);
      });
    });
  });
  if constexpr (requires(Slot &slot) { slot.own(); })
    return checked && retained[0] == low && retained[1] == high && retained[2] == high;
  return checked;
}

template <typename BaseDecoder>
static bool numbers(
  Zdf::Store &store, Zdf::IDString name, auto low, auto high)
{
  using Decoder = Zdf::DeltaDecoder<Zdf::DeltaDecoder<BaseDecoder>>;
  auto series = ZmBlock<ZmRef<Zdf::Series<Decoder>>>{}([&store, &name](auto done) {
    store.openSeries<Decoder, true>(0, ZuMv(name), done);
  });
  return roundTrip<typename Zdf::Series<Decoder>::Value>(ZuMv(series), low, high);
}

static bool direct(Zdf::Store &store, bool plugins)
{
  char text[1024];
  uint8_t bytes[1024];
  for (unsigned i = 0; i < sizeof(text); ++i) {
    text[i] = i % 2 ? 'X' : '\0';
    bytes[i] = i % 2 ? 0xff : 0;
  }

  using namespace Zdf;
  auto limit = plugins ? Compression::N : Compression::Raw + 1;
  for (Compression::T policy = Compression::Raw; policy < limit; ++policy) {
    auto suffix = Compression::name(policy);
    auto textSeries = ZmBlock<ZmRef<StrSeries>>{}([&store, suffix, policy](auto done) {
      store.openStrSeries<true>(0, IDString{} << "text/" << suffix, done, policy);
    });
    auto byteSeries = ZmBlock<ZmRef<ByteSeries>>{}([&store, suffix, policy](auto done) {
      store.openByteSeries<true>(0, IDString{} << "bytes/" << suffix, done, policy);
    });
    bool encoded = policy != Compression::Raw;
    if (!roundTrip<CArray>(
	  ZuMv(textSeries), ZuCSpan{text, 1}, ZuCSpan{text, sizeof(text)}, encoded) ||
	!roundTrip<BArray>(
	  ZuMv(byteSeries), ZuBSpan{bytes, 1}, ZuBSpan{bytes, sizeof(bytes)}, encoded))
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
  Zdf::Store store;
  ZdbCf dbCf{dbNode.p<const ZfCf::AnyNode *>()};
  auto limits = Zdf::Store::dbCf(cf, dbCf);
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
  bool started = mx->start();
  bool ok = started && db->start();
  if (ok) {
    db->active.wait();
    ok = ZmBlock<bool>{}([&store](auto done) {
      store.run(0, [&store, done]() mutable { store.open(done); });
    });
    ZuDecimal high{"99999999999999999999.999999999999999999"};
    ok = ok && high.value == ZuDecimal::maximum() &&
      numbers<Zdf::DecimalDecoder>(store, "decimal", -high, high) &&
      numbers<Zdf::IntDecoder>(store, "integer",
	ZuCmp<int128_t>::minimum(), ZuCmp<int128_t>::maximum()) &&
      roundTrip<ZuCSpan>(ZmBlock<ZmRef<Zdf::SymSeries>>{}([&store](auto done) {
	store.openSymSeries<true>(0, "venue", done);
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
