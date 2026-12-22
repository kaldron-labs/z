//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Messaging transport interface

#ifndef ZmqProtocol_HH
#define ZmqProtocol_HH

#ifndef ZmqLib_HH
#include <zof/ZmqLib.hh>
#endif

#include <zof/ZuSpan.hh>

#include <zof/ZmFn.hh>
#include <zof/ZmPolymorph.hh>

#include <zof/ZtEnum.hh>

#include <zof/ZfCf.hh>

#include <zof/ZiMultiplex.hh>

namespace Zmq {

class Hub;
struct Batch_;
ZtEnumNS(ZmqAPI, Outcome, uint8_t, Pending, Accepted, NotSent, Unknown);
using Done = ZmFn<void(), ZmFnHeapID<"Zmq.Done">>;

class Protocol : public ZmPolymorph {
public:
  virtual bool init(Hub *, const ZfCf::AnyNode *, ZiMultiplex *) = 0;
  virtual void addFeed(ZuCSpan) { }
  virtual void addTopic(ZuCSpan, ZuCSpan) { }
  virtual bool start() = 0;
  virtual void activate() { }
  virtual unsigned limit() const { return UINT32_MAX; }
  virtual unsigned mps() { return 0; }
  virtual Outcome::T send(Batch_ &) { return Outcome::NotSent; }
  virtual void cancel() { }
  virtual void stop(Done) = 0;

protected:
  // For transports requiring exclusive Rx and Tx workers on a multiplexer.
  ZmqAPI bool reserveWorkers(Hub *, ZiMultiplex *);
  ZmqAPI void releaseWorkers();
};

using FactoryFn = Protocol *(*)();

}

extern "C" { using ZmqProtocolFn = Zmq::FactoryFn; }
#define ZmqProtocolFnSym "ZmqProtocol"

#endif
