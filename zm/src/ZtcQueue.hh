//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// generic command/telemetry for queues

#ifndef ZtcQueue_HH
#define ZtcQueue_HH

#ifndef ZmLib_HH
#include <zof/ZmLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuID.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuString.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZuTuple.hh>

#include <zof/ZmFn_.hh>

#include <zof/ZtcTypes.hh>

namespace Ztc {

// Note: ZtEnumNS can't be used in zm
namespace QueueType {
  using T = int8_t;
  enum { Thread, IPC, Rx, Tx, N };
  using Names = ZuStringTL<"Thread", "IPC", "Rx", "Tx">;
  ZmAPI T lookup(ZuCSpan name);
  inline constexpr ZuCSpan name(int value) {
    return ZuSwitch::dispatch<Names::N>(value, [](auto I) -> ZuCSpan {
      return ZuType<I, Names>{};
    }, ZuCSpan{});
  }
}

namespace QueueUnit {
  using T = int8_t;
  enum { None, Count, Bytes, Packets, Buffers, Tasks };
  using Names = ZuStringTL<"None", "Count", "Bytes", "Packets", "Buffers", "Tasks">;
}

namespace QueueOwnerKind {
  using T = int8_t;
  enum { None, Link, Pool, Multiplexer };
  using Names = ZuStringTL<"None", "Link", "Pool", "Multiplexer">;
}

// display sequence:
//   ownerID, id, type, inBytes, outBytes, inCount, outCount, count, size, full,
//   rag, occupancyUnit, capacityUnit, departureUnit, fullMeasured, ownerKind,
//   ownerProtocol, ownerEngineID, ownerObjectID, occupancyNs
struct QueueTelemetry {
  ZuID			ownerID;	// primary key
  ZuID			id;		// primary key
  ZuID			ownerEngineID;
  ZuID			ownerObjectID;
  uint64_t		inBytes = 0;	// dynamic
  uint64_t		outBytes = 0;	// dynamic
  uint64_t		inCount = 0;	// dynamic (*)
  uint64_t		outCount = 0;	// dynamic (*)
  uint64_t		count = 0;	// dynamic - may not equal in - out
  uint64_t		occupancyNs = 0; // original time when depth was sampled elsewhere
  uint32_t		size = 0;	// 0 if not fixed-size
  uint32_t		full = 0;	// dynamic - how many times queue overflowed
  QueueType::T		type = -1;	// primary key - QueueType
  QueueUnit::T		occupancyUnit = QueueUnit::None;
  QueueUnit::T		capacityUnit = QueueUnit::None;
  QueueUnit::T		departureUnit = QueueUnit::None;
  bool			fullMeasured = false;
  QueueOwnerKind::T	ownerKind = QueueOwnerKind::None;
  int8_t		ownerProtocol = -1;

  RAG::T rag() const {
    if (!size || !occupancyUnit || occupancyUnit != capacityUnit)
      return RAG::Off;
    if (count >= (uint64_t(size) * 4 + 4)/5) return RAG::Red;
    if (count >= (uint64_t(size) + 1)/2) return RAG::Amber;
    return RAG::Green;
  }
  void rag(RAG::T) { }
};

struct Queue {
  ZuDerive(TelKey, (ZuTuple<ZuCSpan, ZuCSpan, QueueType::T>));
  ZuDerive(
    FullKey,
    (ZuTuple<
      ZuCSpan, ZuCSpan, QueueType::T,
      QueueOwnerKind::T, int8_t, ZuCSpan, ZuCSpan>));
  virtual TelKey telKey() const = 0;
  virtual void telemetry(QueueTelemetry &data) const = 0;
};

struct QueueMgr {
  using AllFn = ZmFn<void(Queue *), AllFnHeapID>;

  virtual unsigned allQueues(AllFn fn) const = 0;
};

} // Ztc

#endif /* ZtcQueue_HH */
