//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// telemetry service application values

#ifndef ZtcAppTypes_HH
#define ZtcAppTypes_HH

#ifndef ZtcLib_HH
#include <zof/ZtcLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuID.hh>
#include <zof/ZuSemVer.hh>
#include <zof/ZuCmp.hh>
#include <zof/ZuTime.hh>
#include <zof/ZuDateTime.hh>
#include <zof/ZuTuple.hh>

#include <zof/ZmEngine.hh>

#include <zof/ZtString.hh>

#include <zof/ZfStruct.hh>

#include <zof/ZtcTypes.hh>

namespace Ztc {

using RequestFilter =
  ZtString<ZtStringHeapID<"Ztc.Request.Filter">>;

struct Request {
  RequestFilter	filter;
  ZuID		id;
  uint64_t	seqNo = ZuCmp<uint64_t>::null();
  uint64_t	alertSeqNo = 0;
  uint32_t	interval = 0;
  uint32_t	alertDate = 0;
  uint8_t	group = 0;
  bool		subscribe = false;

  friend ZfStructPrint ZuPrintType(Request *);
};

struct Ack {
  ZuID id;
  uint64_t seqNo = 0;
  uint32_t interval = 0;
  uint8_t status = 0;
};

struct EOS {
  ZuID id;
  uint64_t seqNo = 0;
  bool incomplete = false;
  uint64_t captureNs = 0;
  uint32_t recordCount = ZuCmp<uint32_t>::null();
};

using ErrorMessage =
  ZtString<ZtStringHeapID<"Ztc.Error.Message">>;

struct Error {
  ErrorMessage	message;
  ZuID		id;
  uint64_t	seqNo = ZuCmp<uint64_t>::null();
  int32_t	code = 0;

  friend ZfStructPrint ZuPrintType(Error *);
};

// display sequence: version, role, startTime, state, degraded, rag, ztcver
struct AppTelemetry {
  ZuID			version;
  ZuID			role;
  ZuDateTime		startTime;
  ZuSemVer		ztcver{Z_VERSION};
  ZmEngineState::T	state = ZmEngineState::Stopped;
  bool			degraded = false;
  RAG::T		rag = RAG::Off;

  friend ZfStructPrint ZuPrintType(AppTelemetry *);
};

using AlertMessage =
  ZtString<ZtStringHeapID<"Ztc.App.AlertMsg">>;

// display sequence: date, seqNo, time, tid, severity, message
struct AlertTelemetry {
  AlertMessage	message;
  ZuTime	time;
  uint64_t	seqNo = 0;
  uint64_t	tid = 0;
  uint32_t	date = 0;
  int8_t	severity = 0;

  ZuDerive(TelKey, (ZuTuple<uint32_t, uint64_t>));
  TelKey telKey() const { return {date, seqNo}; }

  friend ZfStructPrint ZuPrintType(AlertTelemetry *);
};

} // Ztc

#endif /* ZtcAppTypes_HH */
