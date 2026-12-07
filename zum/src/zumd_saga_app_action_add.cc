//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_saga_app_action_add.hh>
#include <zof/zumd_identity_db.hh>
#include <zof/zumd_app_db.hh>
#include <zof/zumd_provider_db.hh>
#include <zof/zumd_key_db.hh>
#include <zof/zumd_request_db.hh>

namespace Zum {

struct AppActionAddSaga : public ZmHeap<AppActionAddSaga>,
    public ZdbSaga<AppActionAddSaga, DB> {
friend inline ZuStringT<"Zum.AppActionAddSaga"> ZmHeapID(AppActionAddSaga *);
friend Zfb::AsTable<"Zum.fbs.AppActionAdd"> ZfbFmt(AppActionAddSaga *);

  using Base = ZdbSaga<AppActionAddSaga, DB>;
  using Base::db;
  using Base::id;
  using Base::iteration;
  using Base::skip;
  using Base::insert;
  using Base::update;
  using Base::findUpd;
  using Base::findDel;
  using Base::result_;
  using Base::shard;
  using Type = ZuStringT<"appActionAdd.v2">;
  static const ZdbSagaPhase	phases[];

  AppID		appID = 0;
  ActionID	actionID = 0;
  String	name;
  String	label;
  int64_t	created = 0;
  uint64_t	oldAppVersion = 0;
  uint64_t	oldAuthVersion = 0;
  int64_t	oldUpdated = 0;
  IdemRequest	request;

  template <bool Fwd> void openRequest(CompleteFn complete) {
    requestInsert<Fwd>(this, db()->requests, request, ZuMv(complete));
  }

  template <bool Fwd> void updateApp(CompleteFn complete) {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      db()->apps->template find<0>(0, ZuFwdTuple(appID),
	[this, complete = ZuMv(complete)](ZdbRowRef<App> row) mutable {
	  if (!row) { complete(!Fwd); return; }
	  this->update(db()->apps, ZuMv(row), ZuMv(complete),
	    [this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	if constexpr (Fwd) {
	  if (!appID || !name || created <= 0 || row->data().owner ||
	      row->data().state != State::Active ||
	      row->data().nextActionID != actionID ||
	      row->data().version != oldAppVersion ||
	      row->data().authVersion != oldAuthVersion ||
	      row->data().updated != oldUpdated || actionID == UINT32_MAX ||
	      oldAppVersion == UINT64_MAX || oldAuthVersion == UINT64_MAX) {
	    complete(false);
	    return;
	  }
	  ++row->data().nextActionID;
	  ++row->data().version;
	  ++row->data().authVersion;
	  row->data().updated = created;
	  row->data().owner = this->id();
	} else {
	  if (!row || row->data().owner != this->id() ||
	      row->data().state != State::Active ||
	      row->data().nextActionID != actionID + 1 ||
	      row->data().version != oldAppVersion + 1 ||
	      row->data().authVersion != oldAuthVersion + 1 ||
	      row->data().updated != created) {
	    complete(true);
	    return;
	  }
	  row->data().nextActionID = actionID;
	  row->data().version = oldAppVersion;
	  row->data().authVersion = oldAuthVersion;
	  row->data().updated = oldUpdated;
	  row->data().owner = 0;
	}
	complete(row->commit());
	  });
      });
    });
  }

  template <bool Fwd> void insertAction(CompleteFn complete) {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      if constexpr (Fwd) {
	// Name uniqueness is a business constraint. Apply it only when Zdb
	// executes the insertion; replay handling belongs to the native wrapper.
	db()->actions->template find<1>(0, ZuFwdTuple(appID, name),
	  [this, complete = ZuMv(complete)](
	      ZdbRowRef<Action> existing) mutable {
	  ZdbRowRef<Action> row =
	    new ZdbRow<Action>{db()->actions, ZdbShard{0}};
	  this->insert(db()->actions, ZuMv(row), ZuMv(complete),
	    [this, duplicate = bool(existing)](ZdbRow<Action> *row,
		CompleteFn &&complete) mutable {
	      new (row->ptr()) Action{.appID = appID, .id = actionID,
		.name = name, .label = label, .state = State::Active,
		.origin = Origin::Custom, .version = 1,
		.created = created, .updated = created, .owner = this->id()};
	      if (duplicate) { complete(false); return; }
	      complete(row->commit());
	    });
	});
      } else {
	this->template findDel<0>(db()->actions, 0,
	  ZuFwdTuple(appID, actionID), ZuMv(complete),
	  [this](ZdbRow<Action> *row, CompleteFn &&complete) mutable {
	    if (!row || row->data().owner != this->id()) {
	      complete(true);
	      return;
	    }
	    complete(row->commit());
	  });
      }
    });
  }

  template <bool Fwd> void updateAction(CompleteFn complete) {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      this->template findUpd<0>(db()->actions, 0,
	ZuFwdTuple(appID, actionID), ZuMv(complete),
	[this](ZdbRow<Action> *row, CompleteFn &&complete) mutable {
	  if (!row || row->data().name != name ||
	      row->data().origin != Origin::Custom ||
	      row->data().state != State::Active ||
	      row->data().owner !=
		(Fwd ? this->id() : uint128_t{0})) {
	    complete(!Fwd);
	    return;
	  }
	  row->data().owner = Fwd ? uint128_t{0} : this->id();
	  complete(row->commit());
	});
    });
  }

  template <bool Fwd> void releaseApp(CompleteFn complete) {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      this->template findUpd<0>(db()->apps, 0, ZuFwdTuple(appID),
	ZuMv(complete), [this](ZdbRow<App> *row,
	    CompleteFn &&complete) mutable {
	if (!row || row->data().state != State::Active ||
	    row->data().nextActionID != actionID + 1 ||
	    row->data().version != oldAppVersion + 1 ||
	    row->data().authVersion != oldAuthVersion + 1 ||
	    row->data().updated != created ||
	    row->data().owner != (Fwd ? this->id() : uint128_t{0})) {
	  complete(!Fwd);
	  return;
	}
	row->data().owner = Fwd ? uint128_t{0} : this->id();
	complete(row->commit());
      });
    });
  }
  void finish(CompleteFn complete) {
    StringVec ids;
    ids.push(String{} << actionID);
    requestComplete(this, db()->requests, request, ZuMv(ids), created, ZuMv(complete));
  }

  AppActionAddSaga() = default;
  AppActionAddSaga(
    AppID appID_, ActionID actionID_, String name_, String label_, int64_t created_,
    uint64_t oldAppVersion_, uint64_t oldAuthVersion_, int64_t oldUpdated_,
    IdemRequest request_)
  :
    appID{ZuMv(appID_)},
    actionID{ZuMv(actionID_)},
    name{ZuMv(name_)},
    label{ZuMv(label_)},
    created{ZuMv(created_)},
    oldAppVersion{ZuMv(oldAppVersion_)},
    oldAuthVersion{ZuMv(oldAuthVersion_)},
    oldUpdated{ZuMv(oldUpdated_)},
    request{ZuMv(request_)} { }
  AppActionAddSaga(AppActionAddArgs args) :
    AppActionAddSaga{
      ZuMv(args.appID), ZuMv(args.actionID), ZuMv(args.name), ZuMv(args.label),
      ZuMv(args.created), ZuMv(args.oldAppVersion), ZuMv(args.oldAuthVersion),
      ZuMv(args.oldUpdated), ZuMv(args.request)}
  {
  }
  ~AppActionAddSaga() override;
};

constexpr ZdbSagaPhase AppActionAddSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(updateApp)),
  ZdbSagaPhase(zum.action, Insert, ZdbSagaBoth(insertAction)),
  ZdbSagaPhase(zum.action, Update, ZdbSagaBoth(updateAction)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(releaseApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

ZfStruct(, (AppActionAddSaga, FB),
  (appID,		(Ctor<0>),	UInt64),
  (actionID,		(Ctor<1>),	UInt32),
  (name,		(Ctor<2>),	String),
  (label,		(Ctor<3>),	String),
  (created,		(Ctor<4>),	Int64),
  (oldAppVersion,	(Ctor<5>),	UInt64),
  (oldAuthVersion,	(Ctor<6>),	UInt64),
  (oldUpdated,		(Ctor<7>),	Int64),
  (request,		(Ctor<8>),	UDT));

AppActionAddSaga::~AppActionAddSaga() = default;

SagaRef appActionAdd(ZuBSpan data) {
  return AppActionAddSaga::load(data);
}

Zdb_::SagaDef appActionAddDef() {
  return AppActionAddSaga::def();
}
SagaRef appActionAdd(AppActionAddArgs args) {
  return new AppActionAddSaga{ZuMv(args)};
}

} // namespace Zum
