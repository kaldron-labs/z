//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// generic command/telemetry for I/O links

#ifndef ZtcLink_HH
#define ZtcLink_HH

#ifndef ZiLib_HH
#include <zof/ZiLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuID.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuTuple.hh>

#include <zof/ZmAtomic.hh>

#include <zof/ZtEnum.hh>

#include <zof/ZtcQueue.hh>

namespace Ztc {

ZtEnumNS(ZiAPI, LinkType, int8_t, TCP, TLS, QUIC, H1, H3, WS, FIX);

ZtEnumNS(ZiAPI, LinkState, int8_t,
  Down,
  Disabled,
  Deleted,
  Connecting,
  Up,
  ReconnectPending,
  Reconnecting,
  Failed,
  Disconnecting,
  ConnectPending,
  DisconnectPending);

// display sequence:
//   hubID, id, rxCalls, txCalls, rxBytes, txBytes, reconnects, type, state,
//   rag, trafficMeasured
struct LinkTelemetry {
  ZuID		hubID;		// primary key
  ZuID		id;		// primary key
  uint64_t	rxCalls = 0;
  uint64_t	txCalls = 0;
  uint64_t	rxBytes = 0;
  uint64_t	txBytes = 0;
  uint32_t	reconnects = 0;
  LinkType::T	type = -1;
  LinkState::T	state = -1;
  bool		trafficMeasured = false;

  RAG::T rag() const {
    switch (state) {
      case LinkState::Down:
      case LinkState::Failed:
	return RAG::Red;
      case LinkState::Disabled:
      case LinkState::Deleted:
	return RAG::Off;
      case LinkState::Up:
	return RAG::Green;
      default:
	return RAG::Amber;
    }
  }
  void rag(RAG::T) { }
};

// One application owner writes each direction. The telemetry worker reads the
// calls and bytes from a single completed update.
class LinkTraffic {
public:
  void add(uint64_t bytes) {
    auto sequence = m_sequence.load_();
    m_sequence.store_(sequence + 1);
    ZmAtomic_release();
    m_calls.store_(m_calls.load_() + 1);
    m_bytes.store_(m_bytes.load_() + bytes);
    m_sequence = sequence + 2;
  }

  void read(uint64_t &calls, uint64_t &bytes) const {
    for (;;) {
      uint64_t sequence = m_sequence;
      if (sequence & 1) continue;
      calls = m_calls.load_();
      bytes = m_bytes.load_();
      ZmAtomic_acquire();
      if (sequence == m_sequence.load_()) return;
    }
  }

private:
  ZmAtomic<uint64_t>	m_sequence = 0;
  ZmAtomic<uint64_t>	m_calls = 0;
  ZmAtomic<uint64_t>	m_bytes = 0;
};

struct Link : public QueueMgr {
  ZuDerive(TelKey, (ZuTuple<ZuCSpan, ZuCSpan, LinkType::T>));
  virtual TelKey telKey() const = 0; // { hubID, id, type }
  virtual void telemetry(LinkTelemetry &data) const = 0;
  virtual void up() = 0;
  virtual void down() = 0;
};

} // Ztc

#endif /* ZtcLink_HH */
