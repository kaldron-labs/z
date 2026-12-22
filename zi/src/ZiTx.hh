//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// IO Tx
// - CRTP sender

#ifndef ZiTx_HH
#define ZiTx_HH

#ifndef ZiLib_HH
#include <zof/ZiLib.hh>
#endif

#include <zof/ZiIOContext.hh>
#include <zof/ZiIOBuf.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZmList.hh>

// CRTP - implementation must conform to the following interface:
#if 0
struct Impl : public ZiTx<Impl> {
  ZiConnection *cxn();				// optional
  unsigned maxQueueLen();			// ''
  void txQueueFull(ZiTxContext &, ZmRef<ZiIOBuf>); // ''
  void sent(ZmRef<ZiIOBuf>, bool ok);		// ''
  void sending(ZiTxContext &);			// '' - per-buffer address/TOS
  void aborted(ZmRef<ZiIOBuf> buf, bool ok);	// ''
};
#endif
template <typename Impl_>
struct ZiTx {
  Zi::IOQueue	txQueue;
  bool		txFinal = false; // physical Tx owner; the admitted tail is final

  using Impl = Impl_;

  auto impl() const { return static_cast<const Impl *>(this); }
  auto impl() { return static_cast<Impl *>(this); }

  static auto impl(const ZiIOBuf *buf) {
    return static_cast<Impl *>(buf->owner);
  }

  ZiConnection *cxn() { return static_cast<ZiConnection *>(impl()); }

  void send(ZmRef<ZiIOBuf> buf, bool finish = false) {
    send(impl()->cxn(), ZuMv(buf), finish);
  }

  // Bind an already prepared wire representation to its physical connection.
  template <typename Cxn>
  void send(Cxn *cxn, ZmRef<ZiIOBuf> buf, bool finish = false) {
    if (ZuUnlikely(!cxn)) return;
    if (ZuUnlikely(!buf || !buf->length)) {
      // The physical Tx owner drains its callbacks before releasing the producer.
      // @z{push; disable: escaping_callback_borrow}
      if (finish)
	cxn->send(ZiTxFn{this, [](ZiTx *tx, ZiTxContext &io) {
	  return tx->send_({}, io, true);
	}});
      // @z{pop}
      return;
    }
    buf->owner = impl();
    auto submit = [cxn, &buf]<bool Finish>() {
      cxn->send(ZiTxFn::mvFn(ZuMv(buf), [](ZmRef<ZiIOBuf> buf, ZiTxContext &io) {
	return impl(buf)->ZiTx::send_(ZuMv(buf), io, Finish);
      }));
    };
    if (finish) submit.template operator ()<true>();
    else submit.template operator ()<false>();
  }

  // Queue prepared output while already inside the physical Tx setup callback.
  bool send_(ZmRef<ZiIOBuf> buf, ZiTxContext &io, bool finish = false) {
    // A queued setup can run after abrupt close and physical-queue handoff.
    auto impl_ = impl();
    if (ZuUnlikely(!io.cxn->up())) {
      if (buf) impl_->txRejected(ZuMv(buf));
      return false;
    }
    if (ZuUnlikely(txFinal)) {
      if (buf) impl_->sent(ZuMv(buf), false);
      return false;
    }
    auto count = txQueue.count_();
    if (ZuUnlikely(!buf)) {
      if (!finish) return false;
      txFinal = true;
      if (!count || (count == 1 && io.buf.ptr() == txQueue.headPtr()))
	io.disconnect();
      return false;
    }
    if (count && count >= impl_->maxQueueLen()) {
      impl_->txQueueFull(io, ZuMv(buf));
      return false;
    }
    if (finish) txFinal = true;
    auto buf_ = buf.ptr();
    txQueue.pushNode(ZuMv(buf));
    impl_->txEnqueued(buf_);
    if (count) return false;
    io.init(ZiTxFn{buf_,
      [](ZiIOBuf *buf, ZiTxContext &io) {
	auto impl_ = impl(buf);
	auto &queue = impl_->ZiTx::txQueue;
	if (ZuUnlikely(io.length < 0)) {
	  impl_->sent(queue.shift(), false);
	  impl_->txFailed();
	  io.complete();
	  return true;
	}
	if (ZuUnlikely((io.offset += io.length) < io.buf->length)) return true;
	impl_->sent(queue.shift(), true);
	if (ZuUnlikely(io.closed() || io.buf.ptr() != buf)) return true;
	if (queue.count_()) {
	  io.buf = queue.headNode();
	  io.fn.object(io.buf.ptr());
	  io.offset = 0;
	  io.resetMetadata();
	  if (impl_->ZiTx::txFinal && queue.count_() == 1) io.disconnect();
	  impl_->sending(io);
	} else {
	  io.complete();
	}
	return true;
      }}, ZmRef<ZiIOBuf>{buf_});
    if (finish) io.disconnect();
    impl_->sending(io);
    return true;
  }

  unsigned maxQueueLen() { return 1<<10; } // can be overridden
  void txQueueFull(ZiTxContext &, ZmRef<ZiIOBuf> buf) { impl()->sent(ZuMv(buf), false); }

  void resetTxQueue() { txQueue.clean(); txFinal = false; }

  void txEnqueued(ZiIOBuf *) { } // optional physical admission hook
  void txRejected(ZmRef<ZiIOBuf>) { } // connection closed before setup
  void txFailed() { txQueue.clean(); }

  void sent(ZmRef<ZiIOBuf>, bool ok) { } // can be overridden
  void sending(ZiTxContext &) { } // optional per-buffer address/TOS setup

  void abort(ZmRef<ZiIOBuf> buf) {
    auto cxn = impl()->cxn();
    if constexpr (!ZuIsSame<decltype(&Impl::cxn), decltype(&ZiTx::cxn)>{})
      if (ZuUnlikely(!cxn)) return;
    cxn->mx()->txInvoke([buf = ZuMv(buf)]() mutable {
      auto impl_ = impl(buf);
      auto &queue = impl_->ZiTx::txQueue;
      if (queue.headPtr() == buf.ptr() ||
	  (impl_->ZiTx::txFinal && queue.tailPtr() == buf.ptr())) {
	impl_->aborted(ZuMv(buf), false); // active or committed final buffer
	return;
      }
	bool ok = !!queue.delNode(buf);
	impl_->aborted(ZuMv(buf), ok);
    });
  }

  void aborted(ZmRef<ZiIOBuf> buf, bool ok) { } // can be overridden
};

#endif /* ZiTx_HH */
