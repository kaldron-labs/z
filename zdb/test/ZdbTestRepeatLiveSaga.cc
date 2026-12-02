//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zdb.hh>
#include <zof/ZfbReflect.hh>
#include "ZdbSagaTestDefs.hh"

namespace zdbtest {

struct RepeatLiveSaga : public ZmHeap<RepeatLiveSaga>, public ZdbSaga<RepeatLiveSaga, LiveDB> {
friend inline ZuStringT<"Zdb.Test.RepeatLiveSaga"> ZmHeapID(RepeatLiveSaga *);
friend Zfb::AsTable<"zdbtest.fbs.RepeatLiveSaga"> ZfbFmt(RepeatLiveSaga *);

  using Base = ZdbSaga<RepeatLiveSaga, LiveDB>;
  using Base::db;
  using Type = ZuStringT<"repeatLiveSaga">;
  static const ZdbSagaPhase	phases[];

  uint64_t	orderID;
  uint64_t	count;

  template <unsigned Phase, bool Fwd>
  void begin(CompleteFn complete) {
    db()->deadline = this->deadline();
    ++db()->runs;
    db()->dirs.push(Fwd ? int(this->step()) + 1 : -int(this->step()) - 1);
    if (db()->trace) db()->trace(Trace::Next, Phase);
    if constexpr (Fwd)
      if (Phase == db()->skipStep) {
	this->skip(ZuMv(complete));
	return;
      }
    if constexpr (Fwd)
      if (Phase == db()->failStep) {
	if (db()->absentReverse && Phase) {
	  db()->orders->run(0,
	    [this, complete = ZuMv(complete)]() mutable {
	    db()->orders->template findDel<0>(0, ZuFwdTuple("IBM", orderID),
	      [complete = ZuMv(complete)](ZdbRow<Order> *row) mutable {
		if (row) row->commit();
		complete(false);
	      });
	  });
	  return;
	}
	complete(false);
	return;
      }
    if (this->step() == db()->pauseStep &&
	(!db()->pausedOnce || db()->pauseAll)) {
      db()->pausedOnce = true;
      db()->pause(PauseFn{
	[this, complete = ZuMv(complete)](bool ok) mutable {
	  if (!ok) { complete(false); return; }
	  begin<Phase, Fwd>(ZuMv(complete));
	}});
      return;
    }
    if (db()->read) {
      db()->orders->template count<0>({}, [
	this, complete = ZuMv(complete)
      ](ZuUnion<void, uint64_t> result) mutable {
	  if (!result.is<uint64_t>()) {
	    ++db()->errors;
	    complete(false);
	    return;
	  }
	  ++db()->reads;
	  if (db()->trace) db()->trace(Trace::Read, Phase);
	  effect<Fwd>(ZuMv(complete), ZuUnsigned<Phase>{});
      });
      return;
    }
    effect<Fwd>(ZuMv(complete), ZuUnsigned<Phase>{});
  }

  template <bool Fwd>
  void effect(CompleteFn complete,
      ZuUnsigned<0>) {
	db()->orders->run(0, [
	  this, complete = ZuMv(complete)
	]() mutable {
	if constexpr (Fwd) {
	  ZdbRowRef<Order> order =
	    new ZdbRow<Order>{db()->orders, ZdbShard{0}};
	  this->insert(db()->orders, ZuMv(order), ZuMv(complete),
	  [this](ZdbRow<Order> *row, CompleteFn &&complete) mutable {
	    ++db()->inserts;
	    if (db()->trace) db()->trace(Trace::Enter, 0);
	    new (row->ptr()) Order{
	      "IBM", orderID, "FIX0", "saga", 0,
	      Side::Buy, {100}, {1}};
	    bool ok = row->commit();
	    if (db()->trace) db()->trace(Trace::Return, 0);
	    complete(ok);
	  });
	} else {
	  this->template findDel<0>(db()->orders, 0, ZuFwdTuple("IBM", orderID),
	    ZuMv(complete), [this](ZdbRow<Order> *row, CompleteFn &&complete) mutable {
	      if (db()->failReverse) {
		auto failed = db()->reverseFailed;
		complete(false);
		if (failed) failed->post();
		return;
	      }
	      complete(bool(row->commit()));
	    });
	}
	});
  }

  template <bool Fwd>
  void effect(CompleteFn complete,
      ZuUnsigned<1>) {
	db()->orders->run(0, [
	  this, complete = ZuMv(complete)
	]() mutable {
	auto fn = [this](ZdbRow<Order> *row, CompleteFn &&complete) mutable {
	  ++db()->updates;
	  if (db()->trace) db()->trace(Trace::Enter, 1);
	  row->data().seqNo = Fwd ? this->iteration() + 1 : this->iteration();
	  bool ok = row->commit();
	  if (db()->trace) db()->trace(Trace::Return, 1);
	  complete(ok);
	};
	if (db()->secondary)
	  this->template findUpd<1, ZuSeq<2>>(db()->orders, 0,
	    ZuFwdTuple("FIX0", "saga"), ZuMv(complete), ZuMv(fn));
	else
	  this->template findUpd<0, ZuSeq<2>>(db()->orders, 0,
	    ZuFwdTuple("IBM", orderID), ZuMv(complete), ZuMv(fn));
	});
  }

  template <bool Fwd>
  void effect(CompleteFn complete,
      ZuUnsigned<2>) {
	ZuAssert(Fwd);
	db()->orders->run(0, [
	  this, complete = ZuMv(complete)
	]() mutable {
	auto complete_ = [this, complete = ZuMv(complete)](bool ok) mutable {
	  if (db()->pauseStep == 3 &&
	      (!db()->pausedOnce || db()->pauseAll)) {
	    db()->pausedOnce = true;
	    db()->pause([
	      complete = ZuMv(complete), ok
	    ](bool resume) mutable { complete(resume && ok); });
	    return;
	  }
	  complete(ok);
	};
	auto fn = [this](ZdbRow<Order> *row, CompleteFn &&complete) mutable {
	  ++db()->deletes;
	  if (db()->trace) db()->trace(Trace::Enter, 2);
	  if (!row->commit()) { complete(false); return; }
	  if (db()->trace) db()->trace(Trace::Return, 2);
	  complete(true);
	};
	if (db()->secondary)
	  this->template findDel<1>(db()->orders, 0,
	    ZuFwdTuple("FIX0", "saga"), ZuMv(complete_), ZuMv(fn));
	else
	  this->template findDel<0>(db()->orders, 0,
	    ZuFwdTuple("IBM", orderID), ZuMv(complete_), ZuMv(fn));
	});
  }

  template <bool Fwd> void insertOrder(CompleteFn complete) {
    begin<0, Fwd>(ZuMv(complete));
  }
  void finish(CompleteFn complete) {
    begin<2, true>(ZuMv(complete));
  }

  RepeatLiveSaga(uint64_t orderID_, uint64_t count_) :
    orderID{orderID_}, count{count_} { }
};

constexpr ZdbSagaPhase RepeatLiveSaga::phases[] = {
  ZdbSagaPhase(o, Insert, ZdbSagaBoth(insertOrder)),
  ZdbSagaRepeatPhase(o, Update, saga.count,
    [](ZdbAnySaga *base, CompleteFn complete) {
      static_cast<Self *>(base)->begin<1, true>(ZuMv(complete));
    },
    [](ZdbAnySaga *base, CompleteFn complete) {
      static_cast<Self *>(base)->begin<1, false>(ZuMv(complete));
    }),
  ZdbSagaPhase(o, Delete, ZdbSagaFn(finish))
};

ZfStruct(, (RepeatLiveSaga, FB),
  (orderID, (Ctor<0>),		UInt64),
  (count, (Ctor<1>),		UInt64));

ZmRef<ZdbAnySaga>
repeatLiveSaga(uint64_t orderID_, uint64_t count_) {
  return new RepeatLiveSaga{orderID_, count_};
}

Zdb_::SagaDef repeatLiveSagaDef() {
  return RepeatLiveSaga::def();
}

} // zdbtest
