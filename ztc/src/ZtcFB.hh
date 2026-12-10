//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// FlatBuffers metadata for telemetry service values

#ifndef ZtcFB_HH
#define ZtcFB_HH

#ifndef ZtcLib_HH
#include <zof/ZtcLib.hh>
#endif

#include <zof/ZuAssert.hh>
#include <zof/ZuStruct.hh>

#include <zof/Zfb.hh>

#include <zof/ZtcHeap.hh>
#include <zof/ZtcHash.hh>
#include <zof/ZtcThread.hh>
#include <zof/ZtcQueue.hh>
#include <zof/ZtcMx.hh>
#include <zof/ZtcHub.hh>
#include <zof/ZtcAppTypes.hh>
#include <zof/ZtcRAGMap.hh>

#include <zof/ZiThreadParams.hh>

// SemVer retains the packed uint32 wire representation.
namespace Ztc {
  struct SemVerMap {
    using T = uint32_t;
    enum { Code = ZfFieldTC::UInt32 };
    static constexpr uint32_t save(ZuSemVer v) { return v.value(); }
    static constexpr ZuSemVer load(uint32_t v) { return ZuSemVer{v}; }
  };
}
Ztc::SemVerMap ZfbTransform(ZuSemVer *);
inline ZuCSpan ZfVFieldTypeID(ZuSemVer *) { return "SemVer"; }

namespace ZmThreadPriority {
  Zfb::AsEnum<"Ztc.fbs.ThreadPriority"> ZfbFmt(Map *);
}

namespace Ztc {

namespace RAG {
  Zfb::AsEnum<"Ztc.fbs.RAG"> ZfbFmt(Map *);
}

ZtEnumNS(ZtcAPI, EngineState, int8_t,
  Stopped, Starting, Running, Stopping, StartPending, StopPending);

ZuAssert(EngineState::Stopped == ZmEngineState::Stopped);
ZuAssert(EngineState::Starting == ZmEngineState::Starting);
ZuAssert(EngineState::Running == ZmEngineState::Running);
ZuAssert(EngineState::Stopping == ZmEngineState::Stopping);
ZuAssert(EngineState::StartPending == ZmEngineState::StartPending);
ZuAssert(EngineState::StopPending == ZmEngineState::StopPending);

namespace EngineState { Zfb::AsEnum<"Ztc.fbs.EngineState"> ZfbFmt(Map *); }

namespace LinkType {
  Zfb::AsEnum<"Ztc.fbs.LinkType"> ZfbFmt(Map *);
}
namespace LinkState {
  Zfb::AsEnum<"Ztc.fbs.LinkState"> ZfbFmt(Map *);
}
namespace PoolState {
  Zfb::AsEnum<"Ztc.fbs.PoolState"> ZfbFmt(Map *);
}

ZtEnumNS(ZtcAPI, Group, uint8_t, Heap, Hash, Thread, Mx, Queue, Hub, DB, App, Alert);
namespace Group { Zfb::AsEnum<"Ztc.fbs.Group"> ZfbFmt(Map *); }
ZtEnumNS(ZtcAPI, AckStatus, int8_t, OK, Invalid, Unsupported, Failed);
namespace AckStatus { Zfb::AsEnum<"Ztc.fbs.AckStatus"> ZfbFmt(Map *); }

ZfStruct(ZtcAPI, (Request, FB),
  (seqNo,	(Ctor<2>),			UInt64),
  (group,	(Ctor<6>, Enum<Group::Map>),	UInt8),
  (filter,	(Ctor<0>),			String),
  (interval,	(Ctor<4>),			UInt32),
  (subscribe,	(Ctor<7>),			Bool),
  (alertDate,	(Ctor<5>),			UInt32),
  (alertSeqNo,	(Ctor<3>),			UInt64),
  (id,		(Ctor<1>),			String));
Zfb::AsTable<"Ztc.fbs.Request"> ZfbFmt(Request *);

ZfStruct(ZtcAPI, (Ack, FB),
  (id,		(Ctor<0>),				String),
  (seqNo,	(Ctor<1>),				UInt64),
  (status,	(Ctor<3>, Enum<AckStatus::Map>),	UInt8),
  (interval,	(Ctor<2>),				UInt32));
Zfb::AsTable<"Ztc.fbs.Ack"> ZfbFmt(Ack *);

ZfStruct(ZtcAPI, (EOS, FB),
  (id,		(Ctor<0>),	String),
  (seqNo,	(Ctor<1>),	UInt64),
  (incomplete,	(Ctor<2>, Deflt<false>), Bool),
  (captureNs,	(Ctor<3>, Deflt<0>), UInt64),
  (recordCount,	(Ctor<4>),	UInt32));
Zfb::AsTable<"Ztc.fbs.EOS"> ZfbFmt(EOS *);

ZfStruct(ZtcAPI, (Error, FB),
  (id,		(Ctor<1>),	String),
  (seqNo,	(Ctor<2>),	UInt64),
  (code,	(Ctor<3>),	Int32),
  (message,	(Ctor<0>),	String));
Zfb::AsTable<"Ztc.fbs.Error"> ZfbFmt(Error *);

// Compare ordered PK types; FB field adapters expose strings as spans.
ZfStruct(ZtcAPI, (HeapTelemetry, FB),
  (id,			(Ctor<0>, Keys<0>),			String),
  (partition,		(Ctor<12>, Keys<0>),			UInt16),
  (vshift,		(Ctor<14>),				UInt8),
  (size,		(Ctor<11>, Keys<0>),			UInt32),
  (alignment,		(Ctor<13>, Keys<0>),			UInt16),
  (sharded,		(Ctor<15>, Keys<0>),			Bool),
  (cacheSize,		(Ctor<1>),				UInt64),
  (cpuset,		(Ctor<2>),				UDT),
  (cacheAllocs,		(Ctor<3>, Mutable, Series, Delta),	UInt64),
  (cacheFrees,		(Ctor<4>, Mutable, Series, Delta),	UInt64),
  (crossFrees,		(Ctor<5>, Mutable, Series, Delta),	UInt64),
  (heapAllocs,		(Ctor<6>, Mutable, Series, Delta),	UInt64),
  (heapFrees,		(Ctor<7>, Mutable, Series, Delta),	UInt64),
  (globalHeapAllocs,	(Ctor<8>, Mutable, Series, Delta),	UInt64),
  (globalHeapFrees,	(Ctor<9>, Mutable, Series, Delta),	UInt64),
  (globalHeapMax,	(Ctor<10>, Mutable, Series),		UInt64),
  ((allocated, RdFn),	(Synthetic, Series),			UInt64),
  ((rag, RdFn),		(Synthetic, Series, Enum<RAG::Map>),	Int8));
Zfb::AsTable<"Ztc.fbs.HeapTelemetry"> ZfbFmt(HeapTelemetry *);

ZuAssert((ZuIsSame<
  ZuStructKeyT<Zfb::View<HeapTelemetry>>::Types,
  decltype(ZuDeclVal<const Heap &>().telKey())::Types>{}));

ZfStruct(ZtcAPI, (HashTelemetry, FB),
  (id,			(Ctor<0>, Keys<0>),			String),
  (addr,		(Ctor<1>, Keys<0>, Hex),		UInt64),
  (shadow,		(Ctor<11>),				UInt8),
  (linear,		(Ctor<10>),				UInt8),
  (bits,		(Ctor<8>),				UInt8),
  (cBits,		(Ctor<9>),				UInt8),
  (loadFactor,		(Ctor<2>),				Float),
  (nodeSize,		(Ctor<6>),				UInt32),
  (count,		(Ctor<4>, Mutable, Series),		UInt64),
  (maxCount,		(Ctor<5>, Mutable, Series),		UInt64),
  (effLoadFactor,	(Ctor<3>, Mutable, Series, NDP<2>),	Float),
  (resized,		(Ctor<7>, Mutable),			UInt32),
  ((rag, RdFn),		(Synthetic, Series, Enum<RAG::Map>),	Int8),
  (logicalID,		(Ctor<12>, Deflt<0>),			UInt64),
  (indexID,		(Ctor<13>, Deflt<0>),			UInt32),
  (primary,		(Ctor<14>, Deflt<0>),			Bool));
Zfb::AsTable<"Ztc.fbs.HashTelemetry"> ZfbFmt(HashTelemetry *);

ZuAssert((ZuIsSame<
  ZuStructKeyT<Zfb::View<HashTelemetry>>::Types,
  decltype(ZuDeclVal<const Hash &>().telKey())::Types>{}));

ZfStruct(ZtcAPI, (ThreadTelemetry, FB),
  (name,	(Ctor<0>),					String),
  (tid,		(Ctor<1>, Keys<0>),				UInt64),
  (stackSize,	(Ctor<2>),					UInt64),
  (cpuset,	(Ctor<3>),					UDT),
  (cpuUsage,	(Ctor<4>, Mutable, Series, NDP<2>),		Float),
  (allocStack,	(Ctor<5>, Mutable, Series),			UInt64),
  (allocHeap,	(Ctor<6>, Mutable, Series),			UInt64),
  (sysPriority,	(Ctor<7>),					Int32),
  (sid,		(Ctor<8>),					UInt16),
  (partition,	(Ctor<9>),					UInt16),
  (priority,	(Ctor<10>, Enum<ZmThreadPriority::Map>),	Int8),
  (main,	(Ctor<11>),					Bool),
  (detached,	(Ctor<12>),					Bool),
  ((rag, RdFn),	(Synthetic, Series, Enum<RAG::Map>),		Int8));
Zfb::AsTable<"Ztc.fbs.ThreadTelemetry"> ZfbFmt(ThreadTelemetry *);

ZuAssert((ZuIsSame<
  ZuStructKeyT<Zfb::View<ThreadTelemetry>>::Types,
  decltype(ZuDeclVal<const Thread &>().telKey())::Types>{}));

ZfStruct(ZtcAPI, (MxTelemetry, FB),
  (id,		(Ctor<0>, Keys<0>),				String),
  (stackSize,	(Ctor<1>),					UInt32),
  (queueSize,	(Ctor<2>),					UInt32),
  (spin,	(Ctor<3>),					UInt32),
  (timeout,	(Ctor<4>),					UInt32),
  (rxBufSize,	(Ctor<5>),					UInt32),
  (txBufSize,	(Ctor<6>),					UInt32),
  (rxThread,	(Ctor<7>),					UInt16),
  (txThread,	(Ctor<8>),					UInt16),
  (partition,	(Ctor<9>),					UInt16),
  (state,	(Ctor<10>, Mutable, Enum<EngineState::Map>),	Int8),
  (ll,		(Ctor<11>),					UInt8),
  (priority,	(Ctor<12>),					UInt8),
  (nThreads,	(Ctor<13>),					UInt8),
  ((rag, RdFn),	(Synthetic, Series, Enum<RAG::Map>),		Int8),
  (rxBufMin,	(Ctor<14>, Mutable),				UInt32),
  (rxBufMax,	(Ctor<15>, Mutable),				UInt32),
  (txBufMin,	(Ctor<16>, Mutable),				UInt32),
  (txBufMax,	(Ctor<17>, Mutable),				UInt32));
Zfb::AsTable<"Ztc.fbs.MxTelemetry"> ZfbFmt(MxTelemetry *);

ZuAssert((ZuIsSame<
  ZuStructKeyT<Zfb::View<MxTelemetry>>::Types,
  decltype(ZuDeclVal<const Mx &>().telKey())::Types>{}));

namespace QueueType {
  ZtEnumMap(ZtcAPI, QueueType, Map, "Thread", "IPC", "Rx", "Tx");
  Zfb::AsEnum<"Ztc.fbs.QueueType"> ZfbFmt(Map *);
}

namespace QueueUnit {
  ZtEnumMap(ZtcAPI, QueueUnit, Map, "None", "Count", "Bytes", "Packets", "Buffers", "Tasks");
  Zfb::AsEnum<"Ztc.fbs.QueueUnit"> ZfbFmt(Map *);
}

namespace QueueOwnerKind {
  ZtEnumMap(ZtcAPI, QueueOwnerKind, Map, "None", "Link", "Pool", "Multiplexer");
  Zfb::AsEnum<"Ztc.fbs.QueueOwnerKind"> ZfbFmt(Map *);
}

ZfStruct(ZtcAPI, (QueueTelemetry, FB),
  (ownerID,	(Ctor<0>, Keys<0>),				String),
  (id,		(Ctor<1>, Keys<0>),				String),
  (type,	(Ctor<9>, Keys<0>, Enum<QueueType::Map>),	Int8),
  (inBytes,	(Ctor<2>, Mutable, Series, Delta),		UInt64),
  (outBytes,	(Ctor<3>, Mutable, Series, Delta),		UInt64),
  (inCount,	(Ctor<4>, Mutable, Series, Delta),		UInt64),
  (outCount,	(Ctor<5>, Mutable, Series, Delta),		UInt64),
  (count,	(Ctor<6>, Mutable, Series),			UInt64),
  (size,	(Ctor<7>, Mutable),				UInt32),
  (full,	(Ctor<8>, Mutable, Series, Delta),		UInt32),
  ((rag, RdFn),	(Synthetic, Series, Enum<RAG::Map>),		Int8),
  (occupancyUnit, (Ctor<10>, Mutable, Enum<QueueUnit::Map>, Deflt<0>), Int8),
  (capacityUnit, (Ctor<11>, Mutable, Enum<QueueUnit::Map>, Deflt<0>), Int8),
  (departureUnit, (Ctor<12>, Mutable, Enum<QueueUnit::Map>, Deflt<0>), Int8),
  (fullMeasured, (Ctor<13>, Mutable, Deflt<false>),		Bool),
  (ownerKind,	(Ctor<14>, Keys<0>, Enum<QueueOwnerKind::Map>, Deflt<0>), Int8),
  (ownerProtocol, (Ctor<15>, Keys<0>, Enum<LinkType::Map>, Deflt<-1>), Int8),
  (ownerEngineID, (Ctor<16>, Keys<0>),				String),
  (ownerObjectID, (Ctor<17>, Keys<0>),				String),
  (occupancyNs, (Ctor<18>, Mutable, Deflt<0>),			UInt64));
Zfb::AsTable<"Ztc.fbs.QueueTelemetry"> ZfbFmt(QueueTelemetry *);

ZuAssert((ZuIsSame<
  ZuStructKeyT<Zfb::View<QueueTelemetry>>::Types,
  Queue::FullKey::Types>{}));

ZfStruct(ZtcAPI, (HubTelemetry, FB),
  (linkType,	(Ctor<11>, Keys<0>, Enum<LinkType::Map>),	Int8),
  (id,		(Ctor<0>, Keys<0>),				String),
  (mxID,	(Ctor<1>),					String),
  (down,	(Ctor<2>, Mutable, Series),			UInt16),
  (disabled,	(Ctor<3>, Mutable, Series),			UInt16),
  (transient,	(Ctor<4>, Mutable, Series),			UInt16),
  (up,		(Ctor<5>, Mutable, Series),			UInt16),
  (reconn,	(Ctor<6>, Mutable, Series),			UInt16),
  (failed,	(Ctor<7>, Mutable, Series),			UInt16),
  (nLinks,	(Ctor<8>, Mutable),				UInt16),
  (rxThread,	(Ctor<9>),					UInt8),
  (txThread,	(Ctor<10>),					UInt8),
  (state,	(Ctor<12>, Mutable, Enum<EngineState::Map>),	Int8),
  ((rag, RdFn),	(Synthetic, Series, Enum<RAG::Map>),		Int8),
  (nCxns,	(Ctor<13>, Mutable, Series, Deflt<0>),		UInt32),
  (nPendingCxns, (Ctor<14>, Mutable, Series, Deflt<0>),	UInt32),
  (failedMeasured, (Ctor<15>, Mutable, Deflt<false>),		Bool));
Zfb::AsTable<"Ztc.fbs.HubTelemetry"> ZfbFmt(HubTelemetry *);

ZuAssert((ZuIsSame<
  ZuStructKeyT<Zfb::View<HubTelemetry>>::Types,
  decltype(ZuDeclVal<const Hub &>().telKey())::Types>{}));

ZfStruct(ZtcAPI, (LinkTelemetry, FB),
  (hubID,	(Ctor<0>, Keys<0>),				String),
  (id,		(Ctor<1>, Keys<0>),				String),
  (rxCalls,	(Ctor<2>, Mutable, Series, Delta),		UInt64),
  (txCalls,	(Ctor<3>, Mutable, Series, Delta),		UInt64),
  (rxBytes,	(Ctor<4>, Mutable, Series, Delta),		UInt64),
  (txBytes,	(Ctor<5>, Mutable, Series, Delta),		UInt64),
  (reconnects,	(Ctor<6>, Mutable, Series, Delta),		UInt32),
  (type,	(Ctor<7>, Keys<0>, Enum<LinkType::Map>),		Int8),
  (state,	(Ctor<8>, Mutable, Enum<LinkState::Map>),	Int8),
  ((rag, RdFn),	(Synthetic, Series, Enum<RAG::Map>),		Int8),
  (trafficMeasured, (Ctor<9>, Mutable, Deflt<false>),		Bool));
Zfb::AsTable<"Ztc.fbs.LinkTelemetry"> ZfbFmt(LinkTelemetry *);

ZuAssert((ZuIsSame<
  ZuStructKeyT<Zfb::View<LinkTelemetry>>::Types,
  decltype(ZuDeclVal<const Link &>().telKey())::Types>{}));

ZfStruct(ZtcAPI, (PoolTelemetry, FB),
  (hubID,	(Ctor<0>, Keys<0>),				String),
  (id,		(Ctor<1>, Keys<0>),				String),
  (rxCalls,	(Ctor<2>, Mutable, Series, Delta),		UInt64),
  (rxBytes,	(Ctor<3>, Mutable, Series, Delta),		UInt64),
  (txCalls,	(Ctor<4>, Mutable, Series, Delta),		UInt64),
  (txBytes,	(Ctor<5>, Mutable, Series, Delta),		UInt64),
  (idle,	(Ctor<6>, Mutable, Series),			UInt16),
  (busy,	(Ctor<7>, Mutable, Series),			UInt16),
  (down,	(Ctor<8>, Mutable, Series),			UInt16),
  (type,	(Ctor<9>, Keys<0>, Enum<LinkType::Map>),		Int8),
  (state,	(Ctor<10>, Mutable, Enum<PoolState::Map>),	Int8),
  ((rag, RdFn),	(Synthetic, Series, Enum<RAG::Map>),		Int8));
Zfb::AsTable<"Ztc.fbs.PoolTelemetry"> ZfbFmt(PoolTelemetry *);

ZuAssert((ZuIsSame<
  ZuStructKeyT<Zfb::View<PoolTelemetry>>::Types,
  decltype(ZuDeclVal<const Pool &>().telKey())::Types>{}));

ZfStruct(ZtcAPI, (AppTelemetry, FB),
  (version,	(Ctor<0>),					String),
  (role,	(Ctor<1>),					String),
  (startTime,	(Ctor<2>),					DateTime),
  (state,	(Ctor<4>, Mutable, Enum<EngineState::Map>),	Int8),
  (degraded,	(Ctor<5>, Mutable),				Bool),
  (rag,		(Ctor<6>, Mutable, Enum<RAG::Map>),		Int8),
  (ztcver,	(Ctor<3>),					UDT));
Zfb::AsTable<"Ztc.fbs.AppTelemetry"> ZfbFmt(AppTelemetry *);

ZfStruct(ZtcAPI, (AlertTelemetry, FB),
  (date,	(Ctor<4>, Keys<0>),	UInt32),
  (seqNo,	(Ctor<2>, Keys<0>),	UInt64),
  (time,	(Ctor<1>),		Time),
  (tid,		(Ctor<3>),		UInt64),
  (severity,	(Ctor<5>),		Int8),
  (message,	(Ctor<0>),		String));
Zfb::AsTable<"Ztc.fbs.AlertTelemetry"> ZfbFmt(AlertTelemetry *);

ZuAssert((ZuIsSame<
  ZuStructKeyT<Zfb::View<AlertTelemetry>>::Types,
  decltype(ZuDeclVal<const AlertTelemetry &>().telKey())::Types>{}));

} // Ztc

#endif /* ZtcFB_HH */
