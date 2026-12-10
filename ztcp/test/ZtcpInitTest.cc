//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>

#include <zof/ZiLog.hh>
#include <zof/ZiMultiplex.hh>

#include <zof/Ztcp.hh>

#include "ZiTestResidue.hh"

using namespace ZuTestUtil;

#define Ztcp_CHECK_RT(x, ...) ZuCheckRT(x, log_(__VA_ARGS__))

struct InitApp : public Ztcp::Hub<InitApp> {
};

static Ztcp::ErrorFn countErrors(ZmAtomic<unsigned> &errors)
{
  return Ztcp::ErrorFn{[&errors](ZeException) { errors.xchAdd(1); }};
}

static ZiMxParams mxParams()
{
  return ZiMxParams()
    .scheduler([](auto &s) {
      s.nThreads(4)
	.thread(1, [](auto &t) { t.isolated(1); })
	.thread(2, [](auto &t) { t.isolated(1); })
	.thread(3, [](auto &t) { t.isolated(1); })
	.thread(4, [](auto &t) { t.isolated(1); }); })
    .rxThread(1).txThread(2);
}

static void testValidation()
{
  ZuTestScopeRT(testValidation);

  ZmAtomic<unsigned> errors{0};

  {
    InitApp app;
    Ztcp_CHECK_RT(!app.init(Ztcp::HubParams(nullptr, "3", "4").
	errorFn(countErrors(errors))),
      "null multiplexer unexpectedly succeeded");
  }

  ZiMultiplex stoppedMx(mxParams());
  {
    InitApp app;
    Ztcp_CHECK_RT(!app.init(Ztcp::HubParams(&stoppedMx, "9", "4").
	errorFn(countErrors(errors))),
      "invalid Rx thread unexpectedly succeeded");
  }
  {
    InitApp app;
    Ztcp_CHECK_RT(!app.init(Ztcp::HubParams(&stoppedMx, "3", "9").
	errorFn(countErrors(errors))),
      "invalid Tx thread unexpectedly succeeded");
  }
  {
    InitApp app;
    Ztcp_CHECK_RT(!app.init(Ztcp::HubParams(&stoppedMx, "3", "3").
	errorFn(countErrors(errors))),
      "same Rx/Tx thread unexpectedly succeeded");
  }
  {
    InitApp app;
    Ztcp_CHECK_RT(!app.init(Ztcp::HubParams(&stoppedMx, "3", "4").
	errorFn(countErrors(errors))),
      "missing TCP allocators unexpectedly succeeded");
  }

  ZiMultiplex mx(mxParams());

  {
    InitApp app;
    Zi::IOBufAllocator *rx = mx.allocator<Zi::IOBufType::Rx, ZiRxQueue::Node>();
    Zi::IOBufAllocator *tx = mx.allocator<Zi::IOBufType::TxTCP, ZiIOBuf>();
    Ztcp_CHECK_RT(app.init(Ztcp::HubParams(&mx, "3", "4").
	rxAllocator(rx).txAllocator(tx).errorFn(countErrors(errors))),
      "valid TCP hub initialization failed");
    Ztcp_CHECK_RT(app.rxThread() == 3, "unexpected Rx thread");
    Ztcp_CHECK_RT(app.txThread() == 4, "unexpected Tx thread");
    Ztcp_CHECK_RT(app.rxAllocator() == rx, "hub replaced the supplied Rx allocator");
    app.final();
  }

  bool mxStarted = mx.start();
  Ztcp_CHECK_RT(mxStarted, "ZiMultiplex start failed");
  if (!mxStarted) return;
  mx.stop();
  Ztcp_CHECK_RT(errors.load_() == 5, "unexpected validation error count");
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZiTestResidue::init("ZtcpInitTest");
  ZiLog::init("ZtcpInitTest");
  ZiLog::level(0);
  ZiTestResidue::setLogSink();
  ZiLog::start();
  ZuTestMain();
  ZuTestCall(testValidation);
  ZiLog::stop();
  return 0;
}
