//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Send one JSON message to the echo server.

#include <iostream>

#include <zof/ZmSemaphore.hh>

#include <zof/ZiMultiplex.hh>

#include <zof/ZrestClient.hh>

#include "zrest.hh"

struct Response : public Zrest::ResParser<Response, Message> {
  enum { Status = 200, Body = Zrest::BodyPolicy::JSON };
};

struct Echo : public Zrest::ReqBuilder<Echo, Message> {
  using Path = EchoPath;
  using Responses = ZuTypeList<Response>;
  enum { Method = Zhttp::Method::POST, Body = Zrest::BodyPolicy::JSON };
};

ZrestCatalogDerive(Catalog, ZuTypeList<Echo>);
ZrestCatalogImpl(Catalog)

struct App { };
using Client = Zrest::Client<App, Catalog, Zhttp::Profiles<Zhttp::H1TCP>>;

struct Call : public ZmHeap<Call>, public ZmObject {
friend inline ZuStringT<"zrest.Call"> ZmHeapID(Call *);

  ZmSemaphore		done;
  ZmRef<Message>	message;

  void process(Zrest::Reply<Response> reply) {
    message = reply.response().object;
    done.post();
  }
  void failed() { done.post(); }
};

int main()
{
  ZiMultiplex mx;
  App app;
  Client client;
  Zrest::ClientConfig config;
  config.requestTimeout(5);
  if (!client.init({&mx}, 1, ZuMv(config), &app) ||
      !client.pool(0, Zhttp::Destination{"127.0.0.1", Port, false}) ||
      !mx.start()) return 1;

  ZmRef<Message> request = new Message{};
  request->text = "Hello, Zrest!";
  ZmRef<Call> call = new Call{};
  if (client.start() && client.call<Echo>(0, ZuMv(request), call))
    call->done.wait();

  client.stop();
  client.final();
  mx.stop();
  if (!call->message) return 1;
  std::cout << call->message->text << '\n';
}
