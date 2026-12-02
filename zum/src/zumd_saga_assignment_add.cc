//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_saga_assignment_add.hh>
#include <zof/zumd_identity_db.hh>
#include <zof/zumd_app_db.hh>
#include <zof/zumd_request_db.hh>

namespace Zum {

struct AssignmentAddSaga : public ZmHeap<AssignmentAddSaga>,
    public ZdbSaga<AssignmentAddSaga, DB> {
friend inline ZuStringT<"Zum.AssignmentAddSaga"> ZmHeapID(AssignmentAddSaga *);
friend Zfb::AsTable<"Zum.fbs.AssignmentAdd"> ZfbFmt(AssignmentAddSaga *);

  using Base = ZdbSaga<AssignmentAddSaga, DB>;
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
  using Type = ZuStringT<"assignmentAdd.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AssignmentAddResult>;

  AppID		appID = 0;
  UserID	userID = 0;
  int64_t	created = 0;
  IdemRequest	request;
  unsigned	error = 503; // Live response only; not recovery state.
  ResultRef	result;

  void setError(unsigned value) {
    error = value;
    if (result) result->error = value;
  }

  template <bool Fwd> void openRequest(CompleteFn complete) {
    requestInsert<Fwd>(this, db()->requests, request, ZuMv(complete));
  }

  template <bool Fwd> void insertAssignment(CompleteFn complete) {
    if constexpr (!Fwd) {
      db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
	this->template findDel<0>(db()->assignments, 0, ZuFwdTuple(appID, userID),
	  ZuMv(complete), [](ZdbRow<Assignment> *row, CompleteFn &&complete) mutable {
	    complete(!row || row->commit());
	  });
      });
      return;
    }
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      db()->apps->template find<0>(0, ZuFwdTuple(appID),
	[this, complete = ZuMv(complete)](ZdbRowRef<App> app) mutable {
	  if (!app || app->data().state != State::Active || app->data().owner) {
	    complete(false);
	    return;
	  }
	  db()->users->template find<0>(0, ZuFwdTuple(userID),
	    [this, complete = ZuMv(complete)](ZdbRowRef<User> user) mutable {
		if (!user || user->data().source != UserSource::Local ||
		    user->data().state == State::Revoked || user->data().owner) {
		  complete(false);
		  return;
		}
		db()->assignments->template find<0>(0, ZuFwdTuple(appID, userID),
		  [this, complete = ZuMv(complete)](
		      ZdbRowRef<Assignment> existing) mutable {
		      if (existing) { setError(409); complete(false); return; }
		      ZdbRowRef<Assignment> row =
			new ZdbRow<Assignment>{db()->assignments, ZdbShard{0}};
		      insert(db()->assignments, ZuMv(row), ZuMv(complete),
			[this](
			    ZdbRow<Assignment> *row, CompleteFn &&complete) mutable {
			  new (row->ptr()) Assignment{.appID = appID, .userID = userID,
			    .state = State::Active, .version = 1, .created = created,
			    .updated = created, .owner = id()};
			  complete(row->commit());
			});
		  });
	    });
	});
    });
  }

  template <bool Fwd> void updateAssignment(CompleteFn complete) {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      this->template findUpd<0>(db()->assignments, 0, ZuFwdTuple(appID, userID),
	ZuMv(complete), [this](ZdbRow<Assignment> *row, CompleteFn &&complete) mutable {
	  if (!row) { complete(!Fwd); return; }
	  row->data().owner = Fwd ? uint128_t{0} : id();
	  complete(row->commit());
	});
    });
  }

  void finish(CompleteFn complete) {
    StringVec ids;
    ids.push(String{} << appID << ':' << userID);
    requestComplete(this, db()->requests, request, ZuMv(ids), created, ZuMv(complete));
  }

  AssignmentAddSaga() = default;
  AssignmentAddSaga(AppID appID_, UserID userID_, int64_t created_,
      IdemRequest request_, ResultRef result_ = {}) :
    appID{appID_}, userID{userID_}, created{created_},
    request{ZuMv(request_)}, result{ZuMv(result_)} { }
  AssignmentAddSaga(AssignmentAddArgs args) :
    AssignmentAddSaga{args.appID, args.userID, args.created,
      ZuMv(args.request), ZuMv(args.result)} { }
  ~AssignmentAddSaga() override;
};

constexpr ZdbSagaPhase AssignmentAddSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.assignment, Insert, ZdbSagaBoth(insertAssignment)),
  ZdbSagaPhase(zum.assignment, Update, ZdbSagaBoth(updateAssignment)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

ZfStruct(, (AssignmentAddSaga, FB),
  (appID,	(Ctor<0>),	UInt64),
  (userID,	(Ctor<1>),	UInt64),
  (created,	(Ctor<2>),	Int64),
  (request,	(Ctor<3>),	UDT));


AssignmentAddSaga::~AssignmentAddSaga() = default;

SagaRef assignmentAdd(ZuBSpan data) {
  return AssignmentAddSaga::load(data);
}

Zdb_::SagaDef assignmentAddDef() {
  return AssignmentAddSaga::def();
}
SagaRef assignmentAdd(AssignmentAddArgs args) {
  return new AssignmentAddSaga{ZuMv(args)};
}

} // namespace Zum
