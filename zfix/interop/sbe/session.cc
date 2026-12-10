//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

#include <zof/ZfixFIXPLink.hh>

namespace SessionPeer {

namespace FIXP = Zfix::FIXP;
using Zfix::FIXPRequestContext;
using Error = Zfix::Fmt::Error;

struct Probe {
  uint64_t	id;
  uint64_t	sent;
};
ZfStruct(, (Probe, SBE), (id,, UInt64), (sent,, UInt64));
using Message = ZfixSBE::MT<Probe, 100, 1>;
using Catalog = ZfixSBE::MTList<Message>;

constexpr uint8_t ClientID[] = {
  0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x46, 0x77,
  0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
constexpr uint64_t Timestamp = 0x0102030405060708;

struct Run {
  bool			client;
  unsigned		port;
  unsigned		count;
  bool			recover;
  ZmSemaphore		listening, closed;
  ZmAtomic<unsigned>	errors{0}, delivered{0}, transmitted{0}, replayed{0};
  ZmAtomic<unsigned>	recovered{0}, recoveries{0}, finalized{0};

  Run(bool client_, unsigned port_, unsigned count_, bool recover_) :
    client{client_}, port{port_}, count{count_}, recover{recover_} { }

  void error(const char *reason) {
    ++errors;
    fprintf(stderr, "ERROR %s\n", reason);
  }

  void event(const FIXP::Action &action) {
    if (action.event == FIXP::Event::Established) {
      printf("ESTABLISHED schema=2748 encoding=eb50 local=%s peer=%s binding=%" PRIu64 "\n",
	client ? "Idempotent" : "Recoverable", client ? "Recoverable" : "Idempotent",
	action.generation);
    } else if (action.event == FIXP::Event::ReplayRequested ||
      action.event == FIXP::Event::ReplayStarted) {
      ++recoveries;
      printf("RECOVERY %s first=%" PRIu64 " count=%u stamp=%" PRIu64 "\n",
	client ? "receive" : "serve", action.peerSequence, action.count, action.requestTimestamp);
    } else if (action.event == FIXP::Event::Finalized) {
      ++finalized;
    } else if (action.event == FIXP::Event::Violation || action.event == FIXP::Event::Rejected ||
      action.event == FIXP::Event::TimedOut || action.event == FIXP::Event::RecoveryRejected) {
      ++errors;
      fprintf(stderr, "ERROR session event=%u code=%u reason=%.*s\n",
	action.event, unsigned(action.code), int(action.reason.length()),
	action.reason.length() ? action.reason.data() : "");
    }
  }

  bool delivery(const Probe &probe, const FIXPRequestContext &context) {
    const auto &id = context.context();
    auto expected = uint64_t(delivered.xchAdd(1)) + 1;
    printf("DELIVER schema=%u template=%u seq=%" PRIu64 " id=%" PRIu64
      " stamp=%" PRIu64 " replay=%u\n",
      unsigned(id.schemaID), unsigned(id.templateID), context.seqNo(), probe.id, probe.sent,
      unsigned(id.retransmitted));
    if (id.retransmitted) ++recovered;
    if (expected > count || context.seqNo() != expected || probe.id != expected ||
      id.schemaID != Message::SchemaID || id.templateID != Message::TemplateID ||
      id.flow != (client ? FIXP::Flow::Recoverable : FIXP::Flow::Idempotent) ||
      id.fromInitiator == client || (client && probe.sent != Timestamp + probe.id)) {
      error("unexpected probe delivery");
      return false;
    }
    return true;
  }

  void complete(ZmRef<ZiIOBuf> frame, Zfix::TxContext context, bool ok) {
    if (!ok) { error("output completion failed"); return; }
    ZfixSBE::FrameInfo info;
    if (!FIXP::SOFH::inspect(frame->cspan(), frame->length, info)) {
      error("output lacks a valid frame");
      return;
    }
    printf("TX schema=%" PRIu64 " template=%" PRIu64 " seq=%" PRIu64 " replay=%u\n",
      info.header.schemaID, info.header.templateID, context.seqNo, unsigned(context.replay));
    if (info.header.schemaID == Message::SchemaID) {
      if (context.replay) ++replayed;
      else ++transmitted;
    }
  }

  bool result() const {
    unsigned replay = recover ? 2 : 0;
    bool ok = !errors.load_() && delivered.load_() == count && transmitted.load_() == count &&
      replayed.load_() == (client ? 0 : replay) && recovered.load_() == (client ? replay : 0) &&
      recoveries.load_() == unsigned(recover) && finalized.load_() == 1;
    printf("RESULT status=%s delivered=%u sent=%u recovered=%u replayed=%u finalized=%u\n",
      ok ? "ok" : "failed", delivered.load_(), transmitted.load_(), recovered.load_(),
      replayed.load_(), finalized.load_());
    return ok;
  }
};

FIXP::SessionConfig config(bool client, const FIXP::SessionID &id)
{
  FIXP::SessionConfig result;
  result.sessionID = id;
  result.localFlow = client ? FIXP::Flow::Idempotent : FIXP::Flow::Recoverable;
  result.peerFlows = 1U << (client ? FIXP::Flow::Recoverable : FIXP::Flow::Idempotent);
  result.keepaliveInterval = 500;
  result.keepaliveGrace = ZuTime{2};
  return result;
}

struct Client : FIXP::Client<Client, Catalog> {
  Run &run;
  explicit Client(Run &run_) : run{run_} { }
};

struct ClientLink : Client::LinkBase<ClientLink> {
  using Base = Client::LinkBase<ClientLink>;

  explicit ClientLink(Client *app) : Base{app, config(true, FIXP::SessionID{ClientID})} { }

  void fixEventRx(const FIXP::Action &action) {
    auto &run = app()->run;
    run.event(action);
    if (action.event != FIXP::Event::Established) return;
    for (unsigned id = 1; id <= run.count; ++id) {
      Error error;
      if (!send<Message>(Probe{id, Timestamp + id}, id, error)) {
	run.error("could not send probe");
	disconnect();
	break;
      }
    }
  }

  Error fixReceiveRx(Message *, const Probe &probe, const FIXPRequestContext &context) {
    auto &run = app()->run;
    if (!run.delivery(probe, context)) return {Zfix::Fmt::ErrorCode::Unresolved};
    if (probe.id == run.count) finishFIXP();
    return {};
  }

  void fixCompleteTx(ZmRef<ZiIOBuf> frame, Zfix::TxContext context, bool ok) {
    app()->run.complete(ZuMv(frame), context, ok);
  }
  void fixStoppedRx(uint64_t, bool) { app()->run.closed.post(); }
};

struct ServerLink;

struct Server : FIXP::Server<Server, Catalog> {
  using Link = ServerLink;

  Run			&run;
  ZmRef<ServerLink>	link;

  explicit Server(Run &run_) : run{run_} { }

  ZiIP localIP() const { return ZiIP{"127.0.0.1"}; }
  unsigned localPort() const { return run.port; }
  unsigned nAccepts() const { return 1; }
  void listening(const ZiListenInfo &info) { run.port = info.port; run.listening.post(); }
  void listenFailed(bool) { run.error("listen failed"); run.listening.post(); }

  ZiConnection *accepted(const ZiCxnInfo &);
  int processPending(ZiConnection *, Zfix::TCP::RxStream &);
  void physicalDisconnected(ZiConnection *);
};

struct ServerLink : Server::LinkBase<ServerLink> {
  using Base = Server::LinkBase<ServerLink>;

  ServerLink(Server *app, const FIXP::SessionID &id) : Base{app, config(false, id)} { }

  void fixEventRx(const FIXP::Action &action) { app()->run.event(action); }

  Error fixReceiveRx(Message *, const Probe &probe, const FIXPRequestContext &context) {
    if (!app()->run.delivery(probe, context)) return {Zfix::Fmt::ErrorCode::Unresolved};
    Error error;
    if (!reply<Message, Message>(context, probe, probe.id, error))
      app()->run.error("could not echo probe");
    // Finish after queuing the last original echo. The peer can still request replay.
    else if (probe.id == app()->run.count) finishFIXP();
    return error;
  }

  Error fixReplyRx(Message *, Message *, const FIXPRequestContext &) { return {}; }

  void fixCompleteTx(ZmRef<ZiIOBuf> frame, Zfix::TxContext context, bool ok) {
    app()->run.complete(ZuMv(frame), context, ok);
  }
  void fixStoppedRx(uint64_t, bool) { app()->run.closed.post(); }
};

struct PendingCxn : ZmHeap<PendingCxn>, ServerLink::Cxn {
  friend inline ZuStringT<"Zfix.Interop.FIXP.Pending"> ZmHeapID(PendingCxn *);
  using ZmHeap<PendingCxn>::operator new;
  using ZmHeap<PendingCxn>::operator delete;

  FIXP::Pending<ServerLink> handshake;

  PendingCxn(Server *app, const ZiCxnInfo &info) :
    ServerLink::Cxn{app, info},
    handshake{app->fixLinkLimits().rx.codec, app->fixLinkLimits().tx.codec.frameBytes} { }
};

ZiConnection *Server::accepted(const ZiCxnInfo &info)
{
  return new PendingCxn{this, info};
}

int Server::processPending(ZiConnection *cxn, Zfix::TCP::RxStream &stream)
{
  auto pending = static_cast<PendingCxn *>(cxn);
  return pending->handshake.process(this, pending, stream, [this](const FIXP::SessionID &id) {
    if (!link) link = new ServerLink{this, id};
    return link->sessionID() == id ? link.ptr() : nullptr;
  });
}

void Server::physicalDisconnected(ZiConnection *cxn)
{
  auto pending = static_cast<PendingCxn *>(cxn);
  pending->handshake.closed(pending);
}

template <typename Link, typename App, typename Params, typename Start, typename Release>
void session(Run &run, Start start, Release release)
{
  App app{run};
  ZiMultiplex mx{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(4)
      .thread(1, [](auto &t) { t.isolated(1); })
      .thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); })
      .thread(4, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  Params params{&mx, "3", "4"};
  params.rxAllocator(Link::rxAllocator(&mx)).txAllocator(Link::txAllocator(&mx));
  if (!app.init(ZuMv(params))) { run.error("hub initialization failed"); return; }
  if (!mx.start()) {
    run.error("multiplexer start failed");
    app.final();
    return;
  }
  if (!app.start()) {
    run.error("hub start failed");
  } else {
    start(app);
    if (!run.errors.load_() && run.closed.timedwait(Zm::now(15)))
      run.error("session teardown timed out");
    app.stop();
    release(app);
  }
  app.final();
  mx.stop();
}

bool number(const char *text, unsigned &value, unsigned min, unsigned max)
{
  char *end;
  auto n = strtoul(text, &end, 10);
  if (!*text || *end || n < min || n > max) return false;
  value = unsigned(n);
  return true;
}

} // SessionPeer

int main(int argc, char **argv)
{
  using namespace SessionPeer;
  bool client = argc >= 2 && !strcmp(argv[1], "client");
  unsigned port = 0, count = 3;
  bool recover = argc == 5 && !strcmp(argv[4], "recover");
  if (argc < 3 || argc > 5 || (!client && strcmp(argv[1], "server")) ||
    !number(argv[2], port, client ? 1 : 0, 65535) ||
    (argc > 3 && !number(argv[3], count, 1, 100)) || (argc == 5 && !recover) ||
    (recover && count != 3)) {
    fputs("usage: zfix-sbe-session client|server PORT [COUNT [recover]]\n", stderr);
    return 2;
  }
  Run run{client, port, count, recover};
  if (client) {
    ZmRef<ClientLink> link;
    session<ClientLink, Client, Zfix::TCP::ClientParams>(
      run,
      [&link, port](Client &app) {
	link = new ClientLink{&app};
	link->connect("127.0.0.1", port);
      },
      [&link](Client &) { link = nullptr; });
  } else {
    session<ServerLink, Server, Zfix::TCP::ServerParams>(
      run,
      [&run](Server &app) {
	app.listen();
	if (run.listening.timedwait(Zm::now(5)) || !run.port) run.error("server not ready");
	else {
	  printf("READY port=%u\n", run.port);
	  fflush(stdout);
	}
      },
      [](Server &app) { app.link = nullptr; });
  }
  return !run.result();
}
