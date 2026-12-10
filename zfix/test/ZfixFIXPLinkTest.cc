//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZfixFIXPLink.hh>

#include "ZfixFIXPContextScenarios.hh"
#include "ZfixFIXPFramingTest.hh"
#include "ZfixFIXPRxTest.hh"

using namespace ZuTestUtil;
using namespace ZuFieldProp;

namespace FIXPLinkTest {

namespace FIXP = Zfix::FIXP;
using Zfix::Fmt::Error;
using Zfix::FIXPRequestContext;

struct Message {
  ZuBSpan	bytes;
};
ZfStruct(, (Message, SBE), (bytes, (SBE::VarData<uint8_t>), Bytes));
using Request = ZfixSBE::MT<Message, 71, 1>;
using Response = ZfixSBE::MT<Message, 71, 2>;
using Messages = ZfixSBE::MTList<Request, Response>;

constexpr uint8_t Payload[] = {0, 0xff, 1, 'Q'};
constexpr uint8_t SessionOctets[16] = {0x10, 0x11, 0x12, 0x13};

static FIXP::SessionConfig config()
{
  FIXP::SessionConfig result;
  result.sessionID = ZuBSpan(SessionOctets);
  result.keepaliveInterval = 2000;
  result.keepaliveGrace = ZuTime{1};
  return result;
}

struct TestState {
  ZmSemaphore		listening, paused, replied, clientGone, serverGone, stopped, resumed;
  ZmAtomic<unsigned>	errors{0}, received{0}, closed{0}, admissions{0};
  unsigned		port = 0;
  uint64_t		generation = 0;
  FIXPRequestContext	retained;
  ZmRef<Zfix::Work<FIXPRequestContext, struct ServerLink>> work;

  void stopLink() {
    if (closed.xchAdd(1) & 1) stopped.post();
  }
};

struct Client : FIXP::Client<Client, Messages> {
  using Base = FIXP::Client<Client, Messages>;
  TestState &state;
  explicit Client(TestState &state_) : state{state_} { }
};

struct ClientLink : Client::LinkBase<ClientLink> {
  using Base = Client::LinkBase<ClientLink>;
  explicit ClientLink(Client *app) : Base{app, config()} { }

  void fixEventRx(const FIXP::Action &action) {
    if (action.event != FIXP::Event::Established) return;
    Error error;
    if (!send<Request>(Message{Payload}, 0, error) ||
      !send<Request>(Message{Payload}, 0, error)) ++app()->state.errors;
  }

  Error fixReceiveRx(Response *, const Message &message, const FIXPRequestContext &context) {
    auto &state = app()->state;
    if (message.bytes != ZuBSpan(Payload) || context.seqNo() != 1) ++state.errors;
    state.replied.post();
    return {};
  }

  void fixStoppedRx(uint64_t, bool) {
    app()->state.stopLink();
    app()->state.clientGone.post();
  }
};

struct Server : FIXP::Server<Server, Messages> {
  using Base = FIXP::Server<Server, Messages>;
  using Link = ServerLink;

  TestState		&state;
  ZmRef<ServerLink>	link;

  explicit Server(TestState &state_) : state{state_} { }
  ZiIP localIP() const { return ZiIP{"127.0.0.1"}; }
  unsigned localPort() const { return 0; }
  unsigned nAccepts() const { return 2; }
  void listening(const ZiListenInfo &info) { state.port = info.port; state.listening.post(); }
  void listenFailed(bool) { ++state.errors; state.listening.post(); }

  ZiConnection *accepted(const ZiCxnInfo &);
  int processPending(ZiConnection *, Zfix::TCP::RxStream &);
  void physicalDisconnected(ZiConnection *);

};

struct ServerLink : Server::LinkBase<ServerLink> {
  using Base = Server::LinkBase<ServerLink>;
  explicit ServerLink(Server *app) : Base{app, config()} { }

  bool fixAdmitRx(const FIXPRequestContext &context) {
    auto &state = app()->state;
    if (state.admissions.xchAdd(1)) return true;
    state.generation = context.context().binding;
    state.paused.post();
    return false;
  }

  Error fixReceiveRx(Request *, const ZfixSBE::View<Request> &view,
    const FIXPRequestContext &context)
  {
    auto &state = app()->state;
    unsigned n = state.received.xchAdd(1);
    auto bytes = view.get<ZfField(Message, bytes)>();
    if (!bytes || bytes.value != ZuBSpan(Payload) || context.seqNo() != n + 1) ++state.errors;
    if (!n) {
      state.retained = context;
      Error error;
      state.work = work<Request>(context, error);
      if (!state.work || !reply<Request, Response>(context, Message{bytes.value}, 0, error))
	++state.errors;
    }
    if (n == 3) state.resumed.post();
    return {};
  }

  Error fixReplyRx(Request *, Response *, const FIXPRequestContext &) { return {}; }

  void fixStoppedRx(uint64_t, bool) { app()->state.stopLink(); }
};

struct PendingCxn : ZmHeap<PendingCxn>, ServerLink::Cxn {
friend inline ZuStringT<"Zfix.Test.FIXP.Pending"> ZmHeapID(PendingCxn *);
  using ZmHeap<PendingCxn>::operator new;
  using ZmHeap<PendingCxn>::operator delete;

  FIXP::Pending<ServerLink> handshake;
  PendingCxn(Server *app, const ZiCxnInfo &info) :
    ServerLink::Cxn{app, info},
    handshake{app->fixLinkLimits().rx.codec, app->fixLinkLimits().tx.codec.frameBytes} { }
};

ZiConnection *Server::accepted(const ZiCxnInfo &info) { return new PendingCxn{this, info}; }

int Server::processPending(ZiConnection *cxn, Zfix::TCP::RxStream &stream)
{
  auto pending = static_cast<PendingCxn *>(cxn);
  return pending->handshake.process(this, pending, stream, [this](const FIXP::SessionID &id) {
    return link->sessionID() == id ? link.ptr() : nullptr;
  });
}

void Server::physicalDisconnected(ZiConnection *cxn)
{
  auto pending = static_cast<PendingCxn *>(cxn);
  pending->handshake.closed(pending);
  state.serverGone.post();
}

static void managedTCP()
{
  ZuTestScope(managedTCP);
  TestState state;
  Client client{state};
  Server server{state};
  ZiMultiplex mx{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(4)
      .thread(1, [](auto &t) { t.isolated(1); })
      .thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); })
      .thread(4, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  Zfix::TCP::ServerParams sp{&mx, "3", "4"};
  Zfix::TCP::ClientParams cp{&mx, "3", "4"};
  sp.rxAllocator(ServerLink::rxAllocator(&mx)).txAllocator(ServerLink::txAllocator(&mx));
  cp.rxAllocator(ClientLink::rxAllocator(&mx)).txAllocator(ClientLink::txAllocator(&mx));
  bool initialized = server.init(ZuMv(sp)) && client.init(ZuMv(cp));
  ZuCheck(initialized);
  if (!initialized) return;
  if (!mx.start()) { ZuCheck(false); return; }
  bool started = server.start() && client.start();
  ZuCheck(started);
  if (started) {
    server.link = new ServerLink{&server};
    server.listen();
    bool listening = state.listening.timedwait(Zm::now(5)) == 0 && state.port;
    ZuCheck(listening);
    if (listening) {
      ZmRef<ClientLink> clientLink = new ClientLink{&client};
      clientLink->connect("127.0.0.1", state.port);
      bool paused = state.paused.timedwait(Zm::now(5)) == 0;
      ZuCheck(paused && state.received.load_() == 0);
      if (paused) server.link->resumeFIXP(state.generation);
      ZuCheck(state.replied.timedwait(Zm::now(5)) == 0);
      clientLink->disconnect();
      ZuCheck(state.serverGone.timedwait(Zm::now(5)) == 0 &&
	state.clientGone.timedwait(Zm::now(5)) == 0);
      auto held = ZmBlock<Zfix::WorkState>{}([&server](auto wake) {
	server.rxRun([&server, wake = ZuMv(wake)]() mutable { wake(server.link->workState()); });
      });
      ZuCheck(held.count == 1 && held.bytes && state.stopped.trywait() != 0);
      clientLink->connect("127.0.0.1", state.port);
      ZuCheck(state.resumed.timedwait(Zm::now(5)) == 0 && state.received.load_() == 4);
      state.work = nullptr;
      ZuCheck(state.stopped.timedwait(Zm::now(5)) == 0);
      auto released = ZmBlock<Zfix::WorkState>{}([&server](auto wake) {
	server.rxRun([&server, wake = ZuMv(wake)]() mutable { wake(server.link->workState()); });
      });
      ZuCheck(released.count == 0 && released.bytes == 0);
      ZuCheck(state.retained && state.retained.seqNo() == 1 &&
	state.retained.view<Request>().get<ZfField(Message, bytes)>().value == ZuBSpan(Payload));
      ZuCheck(state.admissions.load_() == 5 && state.received.load_() == 4 &&
	state.errors.load_() == 0);
      state.retained = {};
      clientLink->disconnect();
      ZuCheck(state.stopped.timedwait(Zm::now(5)) == 0);
    }
  }
  client.stop();
  server.stop();
  server.link = nullptr;
  client.final();
  server.final();
  mx.stop();
}

} // FIXPLinkTest

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(ZfixFIXPFramingTest::run);
  ZuTestCall(fixpContextScenarios);
  ZuTestCall(ZfixFIXPRxTest::run);
  ZuTestCall(FIXPLinkTest::managedTCP);
  return 0;
}
