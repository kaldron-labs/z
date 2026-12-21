//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Received FIX message backing, parsed values and operational queue node

#ifndef ZfixRxMsg_HH
#define ZfixRxMsg_HH

#ifndef ZfixLib_HH
#include <zof/ZfixLib.hh>
#endif

#include <zof/ZmObject.hh>
#include <zof/ZmPQueue.hh>
#include <zof/ZmRef.hh>
#include <zof/ZiIOBuf.hh>
#include <zof/ZfixFrame.hh>
#include <zof/ZfixSession.hh>
#include <zof/ZfixLinkState.hh>

namespace Zfix {

struct RxMsg : public ZmObject, public Fmt::FrameResult {
  using Fmt::FrameResult::operator =;

  ZmRef<ZiIOBuf>	buffer;
  ZuCSpan		sender, target, senderSub, targetSub;
  ZuCSpan		senderLocation, targetLocation, appVerID, encoding;
  uint64_t		seqNo = 0;
  ZuDateTime		sendingTime, origSendingTime;
  bool			possDup = false;
  unsigned		sessionBytes = 0;
  Session::Msg		control;
  SessionFault		fault;
  ZuTime		received;
  ZuDateTime		utc;
  uint64_t		connection = 0;
  uint64_t		epoch = 0;
  uint64_t		charge = 0;
  bool			nativeMemory = false; // charge includes original allocator/node geometry
  bool			observed = false;
  bool			early = false;
  bool			logoutReply = false;

  uint64_t key() const { return seqNo; }
  uint64_t length() const { return 1; }
  uint64_t retainedBytes() const { return charge; }
};

ZmPQueueDerive(RxQueue, RxMsg,
  ZmPQueueHeapID<"Zfix.Rx",
    ZmPQueueNode<RxMsg,
      ZmPQueueOverlap<false, ZmPQueueOverwrite<false>>>>);
} // Zfix

#endif /* ZfixRxMsg_HH */
