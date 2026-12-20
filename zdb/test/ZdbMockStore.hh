//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// mock data store for Zdb automated testing
// - based on in-memory data store
// - optionally defers work with a work queue
// - optionally defers callbacks with a callback queue

#ifndef ZdbMockStore_HH
#define ZdbMockStore_HH

#include <zof/ZdbMemStore.hh>

namespace zdbtest {

using namespace Zdb_;

class Store;

class StoreTbl : public ZdbMem::StoreTbl {
public:
  StoreTbl(
    Store *store, bool internal, IDString id, unsigned nShards,
    ZfVFieldSpan fields, ZfVKeyFieldSpan keyFields,
    Schema schema, IOBufAllocFn bufAllocFn
  ) : ZdbMem::StoreTbl{
    store, internal, ZuMv(id), nShards,
    ZuMv(fields), ZuMv(keyFields), schema, ZuMv(bufAllocFn)
  } { }

  zdbtest::Store *store() const;
  auto count() { return ZdbMem::StoreTbl::count(); }

  void count(KeyID keyID, ZmRef<IOBuf>, CountFn);

  void select(
    bool selectRow, bool selectNext, bool inclusive,
    KeyID keyID, ZmRef<IOBuf>,
    unsigned limit, TupleFn);

  void find(KeyID keyID, ZmRef<IOBuf>, RowFn);

  void recover(Shard shard, UN, RowFn);

  void write(ZmRef<IOBuf>, CommitFn);
};

// --- mock data store

class Store : public ZdbMem::Store_<StoreTbl> {
  using Base = ZdbMem::Store_<StoreTbl>;

public:
  using Base::Base;
  using FindFn = ZmFn<void(ZuCSpan)>;
  using FindResultFn = ZmFn<void(ZuCSpan, RowResult &)>;
  using WriteFn = ZmFn<void(ZuCSpan)>;
  using CommitObserve = ZmFn<void(ZuCSpan, IOBuf *, IOBuf *, bool)>;
  using SelectFn = ZmFn<void(ZuCSpan)>;
  using SelectResultFn = ZmFn<void(ZuCSpan, TupleResult &)>;

  void findFn(FindFn fn) { m_findFn = ZuMv(fn); }
  void found(ZuCSpan id) { if (m_findFn) m_findFn(id); }
  void findResultFn(FindResultFn fn) { m_findResultFn = ZuMv(fn); }
  void foundResult(ZuCSpan id, RowResult &result) {
    if (m_findResultFn) m_findResultFn(id, result);
  }
  void failWrites(bool v) { m_failWrites = v; }
  bool failWrites() const { return m_failWrites; }
  void latchWriteFailure() { m_failed = true; }
  void writeFn(WriteFn fn) { m_writeFn = ZuMv(fn); }
  void wrote(ZuCSpan id) { if (m_writeFn) m_writeFn(id); }
  void commitObserve(CommitObserve fn) { m_commitObserve = ZuMv(fn); }
  void committed(ZuCSpan id, IOBuf *original, IOBuf *buf, bool ok) {
    if (m_commitObserve) m_commitObserve(id, original, buf, ok);
  }
  void selectFn(SelectFn fn) { m_selectFn = ZuMv(fn); }
  void selected(ZuCSpan id) { if (m_selectFn) m_selectFn(id); }
  void selectResultFn(SelectResultFn fn) { m_selectResultFn = ZuMv(fn); }
  void selectedResult(ZuCSpan id, TupleResult &result) {
    if (m_selectResultFn) m_selectResultFn(id, result);
  }

  void openFn(FindFn fn) { m_openFn = ZuMv(fn); }
  void open(
    bool internal, IDString id, ZfVFieldSpan fields, ZfVKeyFieldSpan keyFields,
    Schema schema, IOBufAllocFn bufAllocFn, OpenFn openFn) override {
    Base::open(internal, id, ZuMv(fields), ZuMv(keyFields), schema,
      ZuMv(bufAllocFn),
      [this, id, openFn = ZuMv(openFn)](OpenResult result) mutable {
	if (m_openFn) m_openFn(id);
	addCallback([
	  openFn = ZuMv(openFn), result = ZuMv(result)
	]() mutable { openFn(ZuMv(result)); });
      });
  }

  void stopFn(ZmFn<> fn) { m_stopFn = ZuMv(fn); }
  void failStop() { m_failStop = true; }
  void stop(StopFn stopFn) override {
    run([this, stopFn = ZuMv(stopFn)]() mutable {
      if (m_stopFn) m_stopFn();
      addCallback([this, stopFn = ZuMv(stopFn)]() mutable {
	invoke([this, stopFn = ZuMv(stopFn)]() mutable {
	  if (m_failStop) {
	    m_failStop = false;
	    stopFn(ZeEXCEPT(Fatal, "ZdbTest", "injected close failure"));
	  } else
	    Base::stop(ZuMv(stopFn));
	});
      });
    });
  }

  void sync() {
    ZmBlock<>{}([this](auto wake) {
      run([wake = ZuMv(wake)]() mutable { wake(); });
    });
  }

  bool deferWork() const { return m_deferWork; }
  void deferWork(bool v) { m_deferWork = v; }
  void addWork(ZmFn<> fn) {
    if (m_deferWork)
      m_work.push(ZuMv(fn));
    else
      fn();
  }
  void performWork() {
    /* ZiLOG(Debug, "ZdbMock", ([n = m_work.count_()](auto &s) {
      s << "performWork() count=" << n;
    })); */
    while (auto fn = m_work.shift()) fn();
    sync();
  }

  bool deferCallbacks() const { return m_deferCallbacks; }
  void deferCallbacks(bool v) { m_deferCallbacks = v; }
  void addCallback(ZmFn<> fn) {
    if (m_deferCallbacks)
       m_callbacks.push(ZuMv(fn));
    else
      fn();
  }
  void performCallbacks() {
    /* ZiLOG(Debug, "ZdbMock", ([n = m_callbacks.count_()](auto &s) {
      s << "performCallbacks() count=" << n;
    })); */
    while (auto fn = m_callbacks.shift()) fn();
    sync();
  }

private:
  ZmQueueDerive(Queue, ZmFn<>, ZmQueueLock<ZmPLock>);

  bool			m_deferWork = false;
  bool			m_deferCallbacks = false;
  FindFn		m_findFn;
  FindFn		m_openFn;
  ZmFn<>		m_stopFn;
  FindResultFn		m_findResultFn;
  bool			m_failWrites = false;
  bool			m_failStop = false;
  WriteFn		m_writeFn;
  CommitObserve		m_commitObserve;
  SelectFn		m_selectFn;
  SelectResultFn	m_selectResultFn;
  Queue			m_work;
  Queue			m_callbacks;
};

inline zdbtest::Store *StoreTbl::store() const
{
  return static_cast<zdbtest::Store *>(ZdbMem::StoreTbl::store());
}

inline void StoreTbl::count(
  KeyID keyID, ZmRef<IOBuf> buf, CountFn countFn)
{
  auto work_ = [
    this, keyID, buf = ZuMv(buf), countFn = ZuMv(countFn)
  ]() mutable {
    ZdbMem::StoreTbl::count(keyID, ZuMv(buf), ZuMv(countFn));
  };
  store()->addWork(ZuMv(work_));
}

inline void StoreTbl::select(
  bool selectRow, bool selectNext, bool inclusive,
  KeyID keyID, ZmRef<IOBuf> buf,
  unsigned limit, TupleFn tupleFn)
{
  store()->selected(id());
  // ZiLOG(Debug, "ZdbMock", "select() work enqueue");
  auto work_ = [
    this, selectRow, selectNext, inclusive,
    keyID, buf = ZuMv(buf), limit, tupleFn = ZuMv(tupleFn)
  ]() mutable {
    // ZiLOG(Debug, "ZdbMock", "select() work dequeue");
    ZdbMem::StoreTbl::select(
      selectRow, selectNext, inclusive,
      keyID, ZuMv(buf), limit, [
	this, tupleFn = ZuMv(tupleFn)
      ](TupleResult result) mutable {
	// ZiLOG(Debug, "ZdbMock", "select() callback enqueue");
	store()->selectedResult(id(), result);
	auto callback = [
	  tupleFn, result = ZuMv(result) // tupleFn is called repeatedly
	]() mutable {
	  // ZiLOG(Debug, "ZdbMock", "select() callback dequeue");
	  tupleFn(ZuMv(result));
	};
	store()->addCallback(ZuMv(callback));
      });
  };
  store()->addWork(ZuMv(work_));
}

inline void StoreTbl::find(
  KeyID keyID, ZmRef<IOBuf> buf, RowFn rowFn)
{
  store()->found(id());
  // ZiLOG(Debug, "ZdbMock", "find() work enqueue");
  auto work_ = [
    this, keyID, buf = ZuMv(buf), rowFn = ZuMv(rowFn)
  ]() mutable {
    // ZiLOG(Debug, "ZdbMock", "find() work dequeue");
    ZdbMem::StoreTbl::find(keyID, ZuMv(buf), [
      this, rowFn = ZuMv(rowFn)
    ](RowResult result) mutable {
      // ZiLOG(Debug, "ZdbMock", "find() callback enqueue");
      store()->foundResult(id(), result);
      auto callback = [
	rowFn = ZuMv(rowFn), result = ZuMv(result)
      ]() mutable {
	// ZiLOG(Debug, "ZdbMock", "find() callback dequeue");
	rowFn(ZuMv(result));
      };
      store()->addCallback(ZuMv(callback));
    });
  };
  store()->addWork(ZuMv(work_));
}

inline void StoreTbl::recover(Shard shard, UN un, RowFn rowFn) {
  // ZiLOG(Debug, "ZdbMock", "recover() work enqueue");
  auto work_ = [this, shard, un, rowFn = ZuMv(rowFn)]() mutable {
    // ZiLOG(Debug, "ZdbMock", "recover() work dequeue");
    ZdbMem::StoreTbl::recover(shard, un, [
      this, rowFn = ZuMv(rowFn)
    ](RowResult result) mutable {
      // ZiLOG(Debug, "ZdbMock", "recover() callback enqueue");
      auto callback = [
	rowFn = ZuMv(rowFn), result = ZuMv(result)
      ]() mutable {
	// ZiLOG(Debug, "ZdbMock", "recover() callback dequeue");
	rowFn(ZuMv(result));
      };
      store()->addCallback(ZuMv(callback));
    });
  };
  store()->addWork(ZuMv(work_));
}

inline void StoreTbl::write(ZmRef<IOBuf> buf, CommitFn commitFn) {
  store()->wrote(id());
  // ZiLOG(Debug, "ZdbMock", "write() work enqueue");
  auto work_ = [
    this, fail = store()->failWrites(), buf = ZuMv(buf), commitFn = ZuMv(commitFn)
  ]() mutable {
    // ZiLOG(Debug, "ZdbMock", "write() work dequeue");
    auto original = buf.ptr();
    auto done = [
      this, original, commitFn = ZuMv(commitFn)
    ](ZmRef<IOBuf> buf, CommitResult result) mutable {
      // ZiLOG(Debug, "ZdbMock", "write() callback enqueue");
      auto callback = [
	this, original, commitFn = ZuMv(commitFn), buf = ZuMv(buf), result = ZuMv(result)
      ]() mutable {
	// ZiLOG(Debug, "ZdbMock", "write() callback dequeue");
	store()->committed(id(), original, buf.ptr(), !result.is<Event>());
	commitFn(ZuMv(buf), ZuMv(result));
      };
      store()->addCallback(ZuMv(callback));
    };
    if (fail)
      store()->run([this, buf = ZuMv(buf), done = ZuMv(done)]() mutable {
	store()->latchWriteFailure();
	done(ZuMv(buf), ZeEXCEPT(Fatal, "ZdbTest", "injected write failure"));
      });
    else
      ZdbMem::StoreTbl::write(ZuMv(buf), ZuMv(done));
  };
  store()->addWork(ZuMv(work_));
}

} // zdbtest

#endif /* ZdbMockStore_HH */
