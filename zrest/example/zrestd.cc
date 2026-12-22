//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Echo a JSON message on POST /echo.

#include <zof/ZmSemaphore.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZiMultiplex.hh>

#include <zof/ZrestServer.hh>

#include "zrest.hh"

struct Response : public Zrest::ResBuilder<Response, Message> {
  enum { Status = 200, Body = Zrest::BodyPolicy::JSON };
};

struct Echo : public Zrest::ReqParser<Echo, Message> {
  using Path = EchoPath;
  using Responses = ZuTypeList<Response>;
  enum { Method = Zhttp::Method::POST, Exact = 1, Body = Zrest::BodyPolicy::JSON };
};

ZrestCatalogDerive(Catalog, ZuTypeList<Echo>);
ZrestCatalogImpl(Catalog)

struct App;
using Server = Zrest::Server<App, Catalog, Zrest::MReqParser<Catalog>,
  Zhttp::Profiles<Zhttp::H1TCP>>;

static ZmSemaphore done;

struct App {
  bool	failed = false;

  void listening(int, unsigned) { }
  void listenFailed(int, bool) { failed = true; done.post(); }
  void connected(int) { }
  void disconnected(int) { }

  void request(Echo *, const Echo &req, const Zrest::RequestContext &,
      ZmRef<Zrest::Completion<Echo, Server>> token) {
    token->complete(Zrest::Reply<Response>{req.object});
  }
};

int main()
{
  ZmTrap::sigintFn([] { done.post(); });
  ZmTrap::trap();

  ZiMultiplex mx;
  App app;
  Server server;
  Zrest::ServerConfig config;
  config.localIP(ZiIP{"127.0.0.1"}).port(Port).tcp();
  if (!server.init({&mx}, ZuMv(config), &app) || !mx.start()) return 1;

  bool started = server.start();
  if (started) done.wait();
  bool stopped = server.stop();
  server.final();
  mx.stop();
  return started && stopped && !app.failed ? 0 : 1;
}
