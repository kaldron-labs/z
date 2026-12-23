//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Built-in FIX control messages; application dictionaries remain separate

#ifndef ZfixSession_HH
#define ZfixSession_HH

#ifndef ZfixLib_HH
#include <zof/ZfixLib.hh>
#endif

#include <zof/ZuUnion.hh>
#include <zof/ZmHeap.hh>
#include <zof/Zfix.hh>
#include <zof/ZfixFrame.hh>

ZuStructFacet(FIXLogon);
ZuStructFacet(FIXLogonSync);
ZuStructFacet(FIXLogonApp);
ZuStructFacet(FIXLogonSyncApp);
ZuStructFacet(FIXEmpty);
ZuStructFacet(FIXRejectBase);
ZuStructFacet(FIXRejectTag);
ZuStructFacet(FIXRejectText);
ZuStructFacet(FIXRejectRef);
ZuStructFacet(FIXRejectRefTag);
ZuStructFacet(FIXRejectRefText);
ZuStructFacet(FIXRejectRefAll);

namespace Zfix::Session {

struct Logon : ZmHeap<Logon> {
  ZuBSpan		signature;
  int32_t		encryptMethod = 0;
  uint32_t		heartBtInt = 30;
  bool			resetSeqNum = false;
  uint32_t		maxMessageSize = Fmt::Limits::FrameBytes;
  uint64_t		nextExpected = 0;
  ZuCSpan		defaultAppVerID;
  ZuBSpan		rawAuth;
  static constexpr auto	MsgType = "A"_z;
friend Fmt::AsObject Zfix_Fmt(Logon *);
friend inline ZuStringT<"Zfix.Logon"> ZmHeapID(Logon *);
};

ZfStruct(ZfixAPI, (Logon),
  (encryptMethod, (FIX::ID<98>, Required),		Int32),
  (heartBtInt, (FIX::ID<108>, Required),		UInt32),
  (resetSeqNum, (FIX::ID<141>, Deflt<false>),	Bool),
  (maxMessageSize, (FIX::ID<383>, Deflt<0>), UInt32),
  (nextExpected, (FIX::ID<789>, Deflt<0>), UInt64),
  (defaultAppVerID, (FIX::ID<1137>),		String),
  (rawAuth, (FIX::ID<95>, FIX::Binary<96>, FIX::Opt), Bytes),
  (signature, ((FIX::Sig<93, 89>)), Bytes));
ZfStructRenderWith(ZfixAPI, Logon, FIX, Zfix::MessageFields<Logon>);

ZfStructRenderWith(ZfixAPI, Logon, FIXLogon, Zfix::SessionFields<Logon>,
  encryptMethod, heartBtInt, resetSeqNum, maxMessageSize, rawAuth, signature);
ZfStructRenderWith(ZfixAPI, Logon, FIXLogonSync, Zfix::SessionFields<Logon>,
  encryptMethod, heartBtInt, resetSeqNum, maxMessageSize, nextExpected, rawAuth, signature);
ZfStructRenderWith(ZfixAPI, Logon, FIXLogonApp, Zfix::SessionFields<Logon>,
  encryptMethod, heartBtInt, resetSeqNum, maxMessageSize, defaultAppVerID, rawAuth, signature);
ZfStructRenderWith(ZfixAPI, Logon, FIXLogonSyncApp, Zfix::SessionFields<Logon>,
  encryptMethod, heartBtInt, resetSeqNum, maxMessageSize, nextExpected,
  defaultAppVerID, rawAuth, signature);

struct HeartBt : ZmHeap<HeartBt> {
  ZuBSpan		signature;
  ZuCSpan		testReqID;
  static constexpr auto	MsgType = "0"_z;
friend Fmt::AsObject Zfix_Fmt(HeartBt *);
friend inline ZuStringT<"Zfix.HeartBt"> ZmHeapID(HeartBt *);
};

ZfStruct(ZfixAPI, (HeartBt),
  (testReqID, (FIX::ID<112>),		String),
  (signature, ((FIX::Sig<93, 89>)), Bytes));
ZfStructRenderWith(ZfixAPI, HeartBt, FIX, Zfix::MessageFields<HeartBt>);

ZfStructRenderWith(ZfixAPI, HeartBt, FIXEmpty, Zfix::SessionFields<HeartBt>,
  signature);

struct TestReq : ZmHeap<TestReq> {
  ZuBSpan		signature;
  ZuCSpan		testReqID;
  static constexpr auto	MsgType = "1"_z;
friend Fmt::AsObject Zfix_Fmt(TestReq *);
friend inline ZuStringT<"Zfix.TestReq"> ZmHeapID(TestReq *);
};

ZfStruct(ZfixAPI, (TestReq),
  (testReqID, (FIX::ID<112>, Required),	String),
  (signature, ((FIX::Sig<93, 89>)), Bytes));
ZfStructRenderWith(ZfixAPI, TestReq, FIX, Zfix::MessageFields<TestReq>);


struct ResendReq : ZmHeap<ResendReq> {
  ZuBSpan		signature;
  uint64_t		beginSeqNo = 1;
  uint64_t		endSeqNo = 0;
  static constexpr auto	MsgType = "2"_z;
friend Fmt::AsObject Zfix_Fmt(ResendReq *);
friend inline ZuStringT<"Zfix.ResendReq"> ZmHeapID(ResendReq *);
};

ZfStruct(ZfixAPI, (ResendReq),
  (beginSeqNo, (FIX::ID<7>, Required), UInt64),
  (endSeqNo, (FIX::ID<16>, Required),	UInt64),
  (signature, ((FIX::Sig<93, 89>)), Bytes));
ZfStructRenderWith(ZfixAPI, ResendReq, FIX, Zfix::MessageFields<ResendReq>);


struct Reject : ZmHeap<Reject> {
  ZuBSpan		signature;
  uint64_t		refSeqNo = 0;
  int32_t		refTagID = 0;
  int32_t		reason = -1;
  ZuCSpan		text;
  static constexpr auto	MsgType = "3"_z;
friend Fmt::AsObject Zfix_Fmt(Reject *);
friend inline ZuStringT<"Zfix.Reject"> ZmHeapID(Reject *);
};

ZfStruct(ZfixAPI, (Reject),
  (refSeqNo, (FIX::ID<45>, Required), UInt64),
  (refTagID, (FIX::ID<371>, Deflt<0>), Int32),
  (reason, (FIX::ID<373>, Deflt<-1>), Int32),
  (text, (FIX::ID<58>),			String),
  (signature, ((FIX::Sig<93, 89>)), Bytes));
ZfStructRenderWith(ZfixAPI, Reject, FIX, Zfix::MessageFields<Reject>);

ZfStructRenderWith(ZfixAPI, Reject, FIXRejectBase, Zfix::SessionFields<Reject>,
  refSeqNo, reason, signature);
ZfStructRenderWith(ZfixAPI, Reject, FIXRejectTag, Zfix::SessionFields<Reject>,
  refSeqNo, refTagID, reason, signature);
ZfStructRenderWith(ZfixAPI, Reject, FIXRejectText, Zfix::SessionFields<Reject>,
  refSeqNo, reason, text, signature);
ZfStructRenderWith(ZfixAPI, Reject, FIXRejectRef, Zfix::SessionFields<Reject>,
  refSeqNo, signature);
ZfStructRenderWith(ZfixAPI, Reject, FIXRejectRefTag, Zfix::SessionFields<Reject>,
  refSeqNo, refTagID, signature);
ZfStructRenderWith(ZfixAPI, Reject, FIXRejectRefText, Zfix::SessionFields<Reject>,
  refSeqNo, text, signature);
ZfStructRenderWith(ZfixAPI, Reject, FIXRejectRefAll, Zfix::SessionFields<Reject>,
  refSeqNo, refTagID, text, signature);

struct SeqReset : ZmHeap<SeqReset> {
  ZuBSpan		signature;
  uint64_t		newSeqNo = 1;
  bool			gapFill = false;
  static constexpr auto	MsgType = "4"_z;
friend Fmt::AsObject Zfix_Fmt(SeqReset *);
friend inline ZuStringT<"Zfix.SeqReset"> ZmHeapID(SeqReset *);
};

ZfStruct(ZfixAPI, (SeqReset),
  (newSeqNo, (FIX::ID<36>, Required), UInt64),
  (gapFill, (FIX::ID<123>, Deflt<false>),	Bool),
  (signature, ((FIX::Sig<93, 89>)), Bytes));
ZfStructRenderWith(ZfixAPI, SeqReset, FIX, Zfix::MessageFields<SeqReset>);


struct Logout : ZmHeap<Logout> {
  ZuBSpan		signature;
  ZuCSpan		text;
  static constexpr auto	MsgType = "5"_z;
friend Fmt::AsObject Zfix_Fmt(Logout *);
friend inline ZuStringT<"Zfix.Logout"> ZmHeapID(Logout *);
};

ZfStruct(ZfixAPI, (Logout),
  (text, (FIX::ID<58>),			String),
  (signature, ((FIX::Sig<93, 89>)), Bytes));
ZfStructRenderWith(ZfixAPI, Logout, FIX, Zfix::MessageFields<Logout>);

ZfStructRenderWith(ZfixAPI, Logout, FIXEmpty, Zfix::SessionFields<Logout>,
  signature);

using Msg = ZuUnion<void, Logon, HeartBt, TestReq, ResendReq,
  Reject, SeqReset, Logout>;
using MTs = MTList<MT<Logon, "A">, MT<HeartBt, "0">,
  MT<TestReq, "1">, MT<ResendReq, "2">, MT<Reject, "3">,
  MT<SeqReset, "4">, MT<Logout, "5">>;

// Zero means business/unknown; only the seven reserved control MsgTypes match.
ZfixExtern unsigned type(ZuCSpan);
// All returned spans borrow frame backing. Failure never installs a successful
// control alternative; the caller retains backing for the enclosing context.
ZfixExtern Fmt::Error read(const Fmt::FrameResult &, Msg &, Fmt::Limits = {});

// Standard optional emission facets are selected once in the session library.
ZfixExtern ZuCSpan msgType(const Msg &);
template <typename Fn>
Fmt::Error visit(const Msg &control, unsigned mode, Fn &&fn)
{
  Fmt::Error result{Fmt::ErrorCode::Unresolved, 35};
  ZuSwitch::dispatch<Msg::N>(control.type(),
    [&fn, &control, mode, &result]<typename I>(I) {
      using O = Msg::Type<I{}>;
      if constexpr (!ZuIsSame<O, void>{}) {
	const auto &message = control.template p<I{}>();
	auto send = [&fn, &message]<typename Facet>() {
	  return fn.template operator()<O, Facet>(message);
	};
	if constexpr (ZuIsSame<O, Logon>{}) {
	  if (mode == Transport::FIX44A && !message.nextExpected) {
	    result = {Fmt::ErrorCode::Required, 789}; return;
	  }
	  if (mode == Transport::FIXT11 && !message.defaultAppVerID.length()) {
	    result = {Fmt::ErrorCode::Required, 1137}; return;
	  }
	  if (message.nextExpected) {
	    if (message.defaultAppVerID.data())
	      result = send.template operator()<ZuFacet::FIXLogonSyncApp>();
	    else result = send.template operator()<ZuFacet::FIXLogonSync>();
	  } else {
	    if (message.defaultAppVerID.data())
	      result = send.template operator()<ZuFacet::FIXLogonApp>();
	    else result = send.template operator()<ZuFacet::FIXLogon>();
	  }
	} else if constexpr (ZuIsSame<O, HeartBt>{}) {
	  if (message.testReqID.data()) result = send.template operator()<ZuFacet::FIX>();
	  else result = send.template operator()<ZuFacet::FIXEmpty>();
	} else if constexpr (ZuIsSame<O, Logout>{}) {
	  if (message.text.data()) result = send.template operator()<ZuFacet::FIX>();
	  else result = send.template operator()<ZuFacet::FIXEmpty>();
	} else if constexpr (ZuIsSame<O, Reject>{}) {
	  if (!message.refSeqNo) { result = {Fmt::ErrorCode::Value, 45}; return; }
	  if (message.reason < -1 || message.reason > 99) {
	    result = {Fmt::ErrorCode::Value, 373}; return;
	  }
	  using Facets = ZuTypeList<ZuFacet::FIXRejectRef, ZuFacet::FIXRejectRefTag,
	    ZuFacet::FIXRejectRefText, ZuFacet::FIXRejectRefAll,
	    ZuFacet::FIXRejectBase, ZuFacet::FIXRejectTag, ZuFacet::FIXRejectText, ZuFacet::FIX>;
	  unsigned fields = unsigned(message.refTagID != 0) |
	    (unsigned(message.text.data() != nullptr) << 1) |
	    (unsigned(message.reason >= 0) << 2);
	  ZuSwitch::dispatch<Facets::N>(fields, [&send, &result]<typename J>(J) {
	    result = send.template operator()<ZuType<J{}, Facets>>();
	  });
	} else result = send.template operator()<ZuFacet::FIX>();
      }
    });
  return result;
}

template <typename Out, template <typename> class Filter = ArchiveField>
Fmt::Error save(Out &out, const Msg &control, unsigned mode = Transport::FIX4) {
  auto error = visit(control, mode, [&out]<typename O, typename Facet>(const O &message) {
    Fmt::save<Facet, Filter>(out, message); return out.error();
  });
  if (error) out.fail(error);
  return error;
}
} // Zfix::Session

#endif /* ZfixSession_HH */
