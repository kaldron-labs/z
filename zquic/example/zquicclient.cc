//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuLib.hh>

#include <stdlib.h>

#include <iostream>

#include <zof/ZmHeap.hh>
#include <zof/ZtString.hh>
#include <zof/Zquic.hh>


ZuDerive(AppRequest,
  (ZtString<ZtStringHeapID<"Zquic.Example.Request">>));

static bool isNumber(const char *s)
{
  if (!s || !*s) return false;
  for (; *s; ++s) if (*s < '0' || *s > '9') return false;
  return true;
}

class App : public Zquic::Client<App> {
public:
  class Cxn;
  using Link = Zquic::CliLink<App, Cxn>;
  struct Stream;

  App(ZuCSpan request) { m_request << request; }

  ZuCSpan request() const { return m_request; }
  void done() { m_done.post(); }
  void wait() { m_done.wait(); }
  void setError(const char *msg) {
    if (!m_error.xch(1))
      std::cerr << "error: " << msg << '\n' << std::flush;
  }
  bool error() const { return m_error.load_(); }

private:
  ZmSemaphore		m_done;
  AppRequest		m_request;
  ZmAtomic<unsigned>	m_error{0};
};

struct App::Stream :
  public Zquic::CliStream<App::Cxn, App::Stream> {
  using Base = Zquic::CliStream<App::Cxn, App::Stream>;
  using Base::Base;

  int process(Zquic::RxStream &rx) {
    uint64_t length = rx.length();
    if (!length) return 0;
    rx.clean();
    return retireRx(length) ? 1 : -1;
  }
};

class App::Cxn :
  public ZmHeap<App::Cxn>,
  public Zquic::CliCxn<App, App::Cxn, App::Stream> {
friend inline ZuStringT<"Zquic.Example.CliLink"> ZmHeapID(Cxn *);
public:
  using ZmHeap<Cxn>::operator new;
  using ZmHeap<Cxn>::operator delete;

  using Base = Zquic::CliCxn<App, App::Cxn, App::Stream>;
  using Base::Base;

  Cxn(App *app) : Base{app} { }

  void connected(Zquic::Connected info) {
    std::cerr << "QUIC handshake completed"
      << " version=" << info.version
      << " alpn=" << info.alpn << '\n' << std::flush;
    auto s = stream(Zquic::StreamType::Duplex);
    if (s) s->txErrorFn(ZiTxErrorFn{[](ZeException &e) {
      ZiLOG(Error, "zquicclient", ([e](auto &out) {
	out << "transmit error: " << e;
      }));
      return false;
    }});
    if (!s || !send(s, app()->request())) {
      app()->setError("stream send failed");
      app()->done();
    }
  }

  void disconnected(bool) {
    if (!m_responseSeen) {
      app()->setError("disconnected before response");
      app()->done();
    }
  }

  void connectFailed(bool) {
    app()->setError("connect failed");
    app()->done();
  }

  void streamed(ZmRef<Stream>) { }

  void streamFrame(uint64_t, uint64_t, ZuCSpan payload, bool fin) {
    std::cout.write(payload.data(), payload.length());
    if (fin) {
      std::cout << '\n' << std::flush;
      m_responseSeen = 1;
      app()->done();
    }
  }

private:
  ZmAtomic<unsigned>	m_responseSeen = 0;
};

static void usage()
{
  std::cerr << "Usage: zquicclient SERVER PORT [CA] [REQUEST]\n"
    << std::flush;
  ::exit(1);
}



int main(int argc, char **argv)
{
  if (argc < 3 || argc > 5) usage();

  ZuCSpan server = argv[1];
  unsigned port = ZuBox<unsigned>(argv[2]);
  if (!port) usage();

  const char *ca = nullptr;
  ZuCSpan request = "zquic-example";
  if (argc == 4) {
    if (isNumber(argv[3]))
      usage();
    else
      ca = argv[3];
  } else if (argc == 5) {
    ca = argv[3];
    request = argv[4];
  }

  ZiLog::init("zquicclient");
  ZiLog::level(0);
  ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path("&2")));
  ZiLog::start();

  ZiMultiplex mx(
      ZiMxParams()
	.scheduler([](auto &s) {
	  s.nThreads(4)
	  .thread(1, [](auto &t) { t.isolated(1); })
	  .thread(2, [](auto &t) { t.isolated(1); })
	  .thread(3, [](auto &t) { t.isolated(1); })
	  .thread(4, [](auto &t) { t.isolated(1); }); })
	.rxThread(1).txThread(2));


  App app{request};

  if (!app.init(
	Zquic::ClientParams(&mx, "3", "4")
	  .caPath(ca)
	  .alpn(ZuSpan<ZuCSpan>{"zquic-echo"}))) {
    std::cerr << "QUIC client initialization failed\n" << std::flush;
    mx.stop();
    ZiLog::stop();
    return 1;
  }
  if (!mx.start()) {
    std::cerr << "ZiMultiplex start failed\n" << std::flush;
    app.final();
    ZiLog::stop();
    return 1;
  }


  {
    ZmRef<App::Link> link = new App::Link{&app};
    link->connect(Zquic::Host{server}, port);
    app.wait();
    ZmBlock<>{}([&link](auto wake) {
      link->disconnect([wake = ZuMv(wake)]() mutable { wake(); });
    });
  }

  app.final();
  mx.stop();
  ZiLog::stop();

  return app.error() ? 1 : 0;
}
