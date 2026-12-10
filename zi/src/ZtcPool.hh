//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// generic command/telemetry for I/O link pools

#ifndef ZtcPool_HH
#define ZtcPool_HH

#ifndef ZiLib_HH
#include <zof/ZiLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuID.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuTuple.hh>

#include <zof/ZtEnum.hh>

#include <zof/ZtcLink.hh>

namespace Ztc {

ZtEnumNS(ZiAPI, PoolState, int8_t,
  Down,
  Up,
  Failed);

// display sequence:
//   hubID, id, rxCalls, rxBytes, txCalls, txBytes, idle, busy, down, type, state, rag
struct PoolTelemetry {
  ZuID		hubID;		// primary key
  ZuID		id;		// primary key
  uint64_t	rxCalls = 0;
  uint64_t	rxBytes = 0;
  uint64_t	txCalls = 0;
  uint64_t	txBytes = 0;
  uint16_t	idle = 0;	// #links available now
  uint16_t	busy = 0;	// #links available in future
  uint16_t	down = 0;	// #links unavailable
  LinkType::T	type = -1;
  PoolState::T	state = -1;

  RAG::T rag() const {
    switch (state) {
      case PoolState::Down:
      case PoolState::Failed:
	return RAG::Red;
      case PoolState::Up:
	return RAG::Green;
      default:
	return RAG::Off;
    }
  }
  void rag(RAG::T) { }
};

struct Pool {
  ZuDerive(TelKey, (ZuTuple<ZuCSpan, ZuCSpan, LinkType::T>));
  virtual TelKey telKey() const = 0;	// { hubID, id, type }
  virtual void telemetry(PoolTelemetry &data) const = 0;
  virtual unsigned allQueues(QueueMgr::AllFn fn) const = 0;
};

} // Ztc

#endif /* ZtcPool_HH */
