//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>

#include <zof/ZuDerive.hh>
#include <zof/ZuLib.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtRegex.hh>
#include <zof/ZtString.hh>

#include <zof/ZePlatform.hh>

#include <zof/ZiFile.hh>

#include <zof/Ztls.hh>

#include <iostream>

static constexpr char Request[] =
  "GET / HTTP/1.1\r\n"
  "Host: ";
static constexpr char Request2[] =
  "\r\n"
  "User-Agent: ztlsclient/1.0\r\n"
  "Accept: */*\r\n"
  "\r\n";

ZuDerive(HeaderString, (ZtString<ZtStringHeapID<"Ztls.Example.Header">>));

class App : public Ztls::Client<App> {
public:
  struct Link : ZmHeap<Link>, Ztls::CliLink<App, Link> {
  friend inline ZuStringT<"Ztls.Example.CliLink"> ZmHeapID(Link *);
    using Base = Ztls::CliLink<App, Link>;

    unsigned		round = 0;
    unsigned		length = 0;
    HeaderString	header;
    ZiFile		file;

    Link(App *app) : Base{app}
    {
      txErrorFn(
	ZiTxErrorFn{[](ZeException &e)
      {
	ZiLOG(Error, "ztlsclient", ([e](auto &s) { s << "transmit error: " << e; }));
	return false;
      }});
    }

    void connected(Ztls::Connected info)
    {
      ++round;
      bool resumed = this->tlsInfo().psk;
      if (round > 1) {
	if (!resumed) app()->setError("session not resumed");
	if (this->maxEarlyData() != 0) app()->setError("early data unexpectedly enabled");
      }
      const auto &hostname = this->server();
      std::cerr << (ZeString{} << "TLS handshake completed (hostname: " << ZuCSpan(hostname)
			       << " TLS: " << info.version << " ALPN: " << info.alpn
			       << " resumed: " << (resumed ? "yes" : "no")
			       << " early_data: " << this->maxEarlyData() << ")\n")
		<< std::flush;
      {
	auto tx = txStream(app()->m_txBufAllocator);
	tx << ZuBSpan{Request} << ZuBSpan{hostname} << ZuBSpan{Request2} << Zi::flush();
      }
      if (app()->payload().length()) {
	auto tx = txStream(app()->m_txBufAllocator);
	tx.append(app()->payload().data(), app()->payload().length());
	tx << Zi::flush();
      }
    }
    void disconnected(bool)
    {
      std::cerr << "disconnected\n" << std::flush;
      close();
      if (round < app()->repeats())
	connect_();
      else
	app()->done();
    }

    void connectFailed(bool transient)
    {
      if (transient) {
	std::cerr << "failed to connect (transient)\n" << std::flush;
	app()->setError("transient connect failure");
      } else {
	std::cerr << "failed to connect\n" << std::flush;
	app()->setError("connect failure");
      }
      close();
      app()->done();
    }

    int process(Ztls::RxStream &rx)
    {
      while (!rx.empty()) {
	int	n = 0;
	int64_t consumed = rx.consume([](ZuSpan<uint8_t> span) -> int64_t {
	  return span.length();
	}, [this, &n](ZuSpan<uint8_t> span) { n = processSpan(span); });
	if (n < 0) return -1;
	if (consumed < 0) return -1;
	if (!consumed) return 0;
      }
      return 1;
    }

    int processSpan(ZuSpan<uint8_t> rcvd)
    {
      if (!file) {
	header << ZuCSpan(rcvd);
	ZtRegexCaptures(c, 0);
	if (ZtREGEX("\n\r\n").m(header, c)) {
	  ZtRegexCaptures(d, 1);
	  if (ZtREGEX("\nContent-Length: (\d+)").m(header, d)) {
	    length = ZuBox<unsigned>(d[2]);
	  } else if (ZtREGEX("\nTransfer-Encoding: chunked\r").m(header)) {
	    // just read the first chunk for testing purposes
	    if (ZtREGEX("\n\r\n([\dA-F]+)\r\n").m(header, d)) {
	      length = ZuBox<unsigned>(ZuFmt::Hex<true>{}, d[2]);
	      c[2] = d[3];
	    } else
	      return rcvd.length();
	  }
	  if (file.open("index.hdr", ZiFile::Write) != Zi::OK ||
	    file.write(c[0].data(), c[0].length() + 1) != Zi::OK || file.close() != Zi::OK) {
	    app()->setError("cannot write index.hdr");
	    return -1;
	  }
	  if (file.open("index.html", ZiFile::Write) != Zi::OK ||
	    file.write(c[2].data(), c[2].length()) != Zi::OK) {
	    app()->setError("cannot write index.html");
	    return -1;
	  }
	  ZmAssert(length >= c[2].length());
	  length -= c[2].length();
	  header = {};
	}
      } else {
	if (file.write(rcvd.data(), rcvd.length()) != Zi::OK) {
	  app()->setError("cannot write index.html");
	  return -1;
	}
	if (length <= rcvd.length()) return -1;
	length -= rcvd.length();
      }
      return rcvd.length();
    }

    void close()
    {
      if (file && file.close() != Zi::OK) app()->setError("output close failed");
      header = {};
      length = 0;
    }
  };

  App(unsigned repeats) : m_repeats(repeats) { }
  App(unsigned repeats, unsigned payloadLen) : m_repeats(repeats)
  {
    if (!payloadLen) return;
    m_payload.length(payloadLen);
    for (unsigned i = 0; i < payloadLen; ++i) m_payload[i] = uint8_t(i);
  }

  void txBufAllocator(Zi::IOBufAllocator *alloc) { m_txBufAllocator = alloc; }
  void done() { m_sem.post(); }
  void wait() { m_sem.wait(); }
  unsigned repeats() const { return m_repeats; }
  void setError(const char *msg)
  {
    if (!m_error.xch(1)) { std::cerr << "error: " << msg << "\n" << std::flush; }
  }
  bool error() const { return m_error.load_(); }
  const ZtArray<uint8_t> &payload() const { return m_payload; }

private:
  ZmSemaphore		m_sem;
  Zi::IOBufAllocator	*m_txBufAllocator = nullptr;
  unsigned		m_repeats = 1;
  ZmAtomic<unsigned>	m_error{0};
  ZtArray<uint8_t>	m_payload;
};

void usage()
{
  std::cerr << "Usage: ztlsclient SERVER PORT [CA] [REPEAT]\n" << std::flush;
  ::exit(1);
}

int main(int argc, char **argv)
{
  if (argc < 3 || argc > 5) usage();

  ZuCSpan  server = argv[1];
  unsigned port = ZuBox<unsigned>(argv[2]);

  if (!port) usage();
  auto isNumber = [](const char *s)
  {
    if (!s || !*s) return false;
    for (; *s; ++s)
      if (*s < '0' || *s > '9') return false;
    return true;
  };
  const char *ca = nullptr;
  unsigned    payloadLen = 0;
  unsigned    repeats = 1;
  if (argc == 4) {
    if (isNumber(argv[3]))
      repeats = ZuBox<unsigned>(argv[3]);
    else
      ca = argv[3];
  } else if (argc == 5) {
    ca = argv[3];
    repeats = ZuBox<unsigned>(argv[4]);
  }
  if (!repeats) repeats = 1;
  if (const char *payload = getenv("ZTLS_PAYLOAD")) {
    if (isNumber(payload)) payloadLen = ZuBox<unsigned>(payload);
  }

  ZiLog::init("ztlsclient");
  ZiLog::level(0);
  ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path("&2")));
  ZiLog::start();

  ZuCSpan alpn[] = {"http/1.1"};

  App app(repeats, payloadLen);

  ZiMultiplex mx(
    ZiMxParams()
      .scheduler(
	[](auto &s)
  {
    s.nThreads(4).thread(1, [](auto &t) {
      t.isolated(1);
    }).thread(2, [](auto &t) {
      t.isolated(1);
    }).thread(3, [](auto &t) {
      t.isolated(1);
    }).thread(4, [](auto &t) { t.isolated(1); });
  })
      .rxThread(1)
      .txThread(2));

  Zi::IOBufAllocator *rx = App::Link::rxAllocator(&mx);
  app.txBufAllocator(Ztls::allocator<Ztls::TxBufAlloc<>>(&mx));

  if (!app.init(Ztls::ClientParams(&mx, "3", "4").hub([&alpn, ca, &rx](auto &p) {
    p.alpn(alpn).caPath(ca).rxAllocator(rx);
  }))) {
    std::cerr << "TLS client initialization failed\n" << std::flush;
    return 1;
  }

  if (!mx.start()) {
    std::cerr << "ZiMultiplex start failed\n" << std::flush;
    return 1;
  }
  if (!app.start()) {
    std::cerr << "TLS client start failed\n" << std::flush;
    app.final();
    mx.stop();
    return 1;
  }

  {
    ZmRef<App::Link> link = new App::Link(&app);

    link->connect(server, port);

    app.wait();
  }

  if (!app.stop()) app.setError("TLS client stop failed");
  app.final();
  mx.stop();

  ZiLog::stop();

  return app.error() ? 1 : 0;
}
