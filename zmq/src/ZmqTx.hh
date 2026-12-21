//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Publication and completion ownership

#ifndef ZmqTx_HH
#define ZmqTx_HH

#ifndef ZmqLib_HH
#include <zof/ZmqLib.hh>
#endif

#include <zof/ZiTxStream.hh>
#include <zof/ZmqRx.hh>

namespace Zmq {

struct ZmqAPI Pub_ : public ZmObject {
  ZmScheduler::Timer	timer;
  Feed			*feed = nullptr;
  void			*owner = nullptr;
  ZmAtomic<unsigned>	closed = 0;
  bool			expired = false;

  void close();
};
ZmListDerive(Pubs, Pub_, ZmListNode<Pub_, ZmListHeapID<"Zmq.Pub">>);
using Pub = Pubs::Node;

using SendFn = ZmFn<void(Pub *, Topic *, Outcome::T),
  ZmFnHeapID<"Zmq.Send">>;

struct Fragment {
  unsigned	offset;
  unsigned	total;
};

struct Batch_ : public ZmObject {
  Zi::IOQueue	bufs;
  SendFn	done;
  Pub		*pub = nullptr;
  Topic		*topic = nullptr;
  unsigned	bytes = 0;
  bool		attempted = false;
};
ZmListDerive(Batches, Batch_, ZmListNode<Batch_, ZmListHeapID<"Zmq.Batch">>);
using Batch = Batches::Node;

} // Zmq

#endif
