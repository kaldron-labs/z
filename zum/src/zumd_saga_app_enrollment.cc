//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_saga_app_enrollment.hh>
#include <zof/zumd_identity_db.hh>
#include <zof/zumd_app_db.hh>
#include <zof/zumd_provider_db.hh>
#include <zof/zumd_key_db.hh>
#include <zof/zumd_request_db.hh>
#include <zof/ZtlsSec.hh>
#include <zof/ZmHeap.hh>

namespace Zum {

struct AppEnrollmentSaga : public ZmHeap<AppEnrollmentSaga>,
    public ZdbSaga<AppEnrollmentSaga, DB> {
friend inline ZuStringT<"Zum.AppEnrollmentSaga"> ZmHeapID(AppEnrollmentSaga *);
friend Zfb::AsTable<"Zum.fbs.AppEnrollment"> ZfbFmt(AppEnrollmentSaga *);

  using Base = ZdbSaga<AppEnrollmentSaga, DB>;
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
  using Type = ZuStringT<"appEnrollment.v6">;
  static const ZdbSagaPhase	phases[];

  AppID		appID = 0;
  String	appName;
  String	appLabel;
  String	audience;
  SignKey	signKey;
  String	clientID;
  Bytes		secretDigest;
  int64_t	created = 0;
  ActionID	catalogPublishOp = 0;
  ActionID	operationQueryOp = 0;
  IdemRequest	request;

  template <bool Fwd> void openRequest(CompleteFn complete) {
    requestInsert<Fwd>(this, db()->requests, request, ZuMv(complete));
  }

  template <bool Fwd> void insertApp(CompleteFn complete) {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      if constexpr (Fwd) {
	ZdbRowRef<App> row = new ZdbRow<App>{db()->apps, ZdbShard{0}};
	insert(db()->apps, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	    new (row->ptr()) App{.id = appID, .name = appName,
	      .label = appLabel, .state = State::Pending, .authVersion = 1,
	      .version = 1, .created = created, .updated = created,
	      .owner = id(), .audience = audience};
	    complete(row->commit());
	  });
      } else {
	this->template findDel<0>(db()->apps, 0, ZuFwdTuple(appID),
	  ZuMv(complete), [this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	    if (!row || row->data().owner != id() ||
		row->data().state != State::Pending) { complete(true); return; }
	    complete(row->commit());
	  });
      }
    });
  }

  template <bool Fwd> void insertSignKey(CompleteFn complete) {
    if (!signKey.id) { skip(ZuMv(complete)); return; }
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      if constexpr (Fwd) {
	ZdbRowRef<SignKey> row =
	  new ZdbRow<SignKey>{db()->signKeys, ZdbShard{0}};
	insert(db()->signKeys, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<SignKey> *row, CompleteFn &&complete) mutable {
	    new (row->ptr()) SignKey{signKey};
	    row->data().owner = id();
	    complete(row->commit());
	  });
      } else {
	this->template findDel<0>(db()->signKeys, 0, ZuFwdTuple(signKey.id),
	  ZuMv(complete), [this](ZdbRow<SignKey> *row,
	      CompleteFn &&complete) mutable {
	    if (!row || row->data().owner != id()) {
	      complete(true); return;
	    }
	    complete(row->commit());
	  });
      }
    });
  }

  template <bool Fwd> void insertClient(CompleteFn complete) {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      if constexpr (Fwd) {
	ZdbRowRef<Client> row =
	  new ZdbRow<Client>{db()->clients, ZdbShard{0}};
	insert(db()->clients, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<Client> *row, CompleteFn &&complete) mutable {
	    Client client{.id = clientID,
	      .appID = appID,
	      .label = "default service client",
	      .secretDigest = secretDigest, .secretVersion = 1,
	      .created = created, .updated = created,
	      .profile = ClientProfile::Server,
	      .grants = uint8_t(ClientGrant::ClientCredentials()),
	      .refreshAllowed = false, .state = State::Active,
	      .version = 1, .owner = id()};
	    new (row->ptr()) Client{ZuMv(client)};
	    complete(row->commit());
	  });
      } else {
	this->template findDel<0>(db()->clients, 0, ZuFwdTuple(clientID),
	  ZuMv(complete), [this](ZdbRow<Client> *row,
	      CompleteFn &&complete) mutable {
	    if (!row || row->data().owner != id()) {
	      complete(true); return;
	    }
	    complete(row->commit());
	  });
      }
    });
  }

  template <bool Fwd> void insertAdminAccess(CompleteFn complete) {
    if (!catalogPublishOp || !operationQueryOp ||
	catalogPublishOp == operationQueryOp) {
      complete(false);
      return;
    }
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      if constexpr (Fwd) {
	ActionIDVec operations;
	operations.push(catalogPublishOp);
	operations.push(operationQueryOp);
	ZdbRowRef<AdminAccess> row =
	  new ZdbRow<AdminAccess>{db()->adminAccess, ZdbShard{0}};
	insert(db()->adminAccess, ZuMv(row), ZuMv(complete),
	  [this, operations = ZuMv(operations)](
	      ZdbRow<AdminAccess> *row, CompleteFn &&complete) mutable {
	    new (row->ptr()) AdminAccess{.actorKind = ActorKind::Client,
	      .actorID = clientID, .appID = appID,
	      .operationIDs = ZuMv(operations), .state = State::Active,
	      .version = 1, .created = created, .updated = created,
	      .owner = id()};
	    complete(row->commit());
	  });
      } else {
	this->template findDel<0>(db()->adminAccess, 0,
	  ZuFwdTuple(ActorKind::Client, clientID, appID), ZuMv(complete),
	  [this](ZdbRow<AdminAccess> *row, CompleteFn &&complete) mutable {
	    if (!row || row->data().owner != id()) {
	      complete(true); return;
	    }
	    complete(row->commit());
	  });
      }
    });
  }

  template <bool Fwd> void insertAuthPolicy(CompleteFn complete) {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      if constexpr (Fwd) {
	ZdbRowRef<AuthPolicy> row =
	  new ZdbRow<AuthPolicy>{db()->authPolicies, ZdbShard{0}};
	insert(db()->authPolicies, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<AuthPolicy> *row, CompleteFn &&complete) mutable {
	    new (row->ptr()) AuthPolicy{.appID = appID, .localFirst = true,
	      .assignmentMaxAge = 300, .sessionIdle = 1800,
	      .sessionAbsolute = 43200, .tokenLifetime = 300,
	      .consentPolicy = ConsentPolicy::Explicit, .state = State::Active,
	      .version = 1, .created = created, .updated = created,
	      .owner = id()};
	    complete(row->commit());
	  });
      } else {
	this->template findDel<0>(db()->authPolicies, 0, ZuFwdTuple(appID),
	  ZuMv(complete), [this](ZdbRow<AuthPolicy> *row,
	      CompleteFn &&complete) mutable {
	    if (!row || row->data().owner != id()) {
	      complete(true); return;
	    }
	    complete(row->commit());
	  });
      }
    });
  }

#define ZUM_APP_ENROLL_RELEASE(fn, tableName, keyExpr, optionalExpr) \
  template <bool Fwd> void fn(CompleteFn complete) { \
    if (optionalExpr) { skip(ZuMv(complete)); return; } \
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable { \
      this->template findUpd<0>(db()->tableName, 0, keyExpr, ZuMv(complete), \
	[this](auto *row, CompleteFn &&complete) mutable { \
	  if (!row || row->data().owner != \
	      (Fwd ? id() : uint128_t{0})) { \
	    complete(!Fwd); return; \
	  } \
	  row->data().owner = Fwd ? uint128_t{0} : id(); \
	  complete(row->commit()); \
	}); \
    }); \
  }

  ZUM_APP_ENROLL_RELEASE(releaseSignKey, signKeys,
    ZuFwdTuple(signKey.id), !signKey.id)
  ZUM_APP_ENROLL_RELEASE(releaseClient, clients,
    ZuFwdTuple(clientID), false)
  ZUM_APP_ENROLL_RELEASE(releaseAdminAccess, adminAccess,
    ZuFwdTuple(ActorKind::Client, clientID, appID), false)
  ZUM_APP_ENROLL_RELEASE(releaseAuthPolicy, authPolicies,
    ZuFwdTuple(appID), false)

#undef ZUM_APP_ENROLL_RELEASE

  template <bool Fwd> void updateApp(CompleteFn complete) {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      this->template findUpd<0>(db()->apps, 0, ZuFwdTuple(appID),
	ZuMv(complete), [this](ZdbRow<App> *row,
	    CompleteFn &&complete) mutable {
	if (!row || row->data().state !=
	    (Fwd ? State::Pending : State::Active) ||
	    row->data().owner != (Fwd ? id() : uint128_t{0})) {
	  complete(!Fwd); return;
	}
	row->data().state = Fwd ? State::Active : State::Pending;
	row->data().version = Fwd ? 2 : 1;
	row->data().owner = Fwd ? uint128_t{0} : id();
	complete(row->commit());
      });
    });
  }
  void finish(CompleteFn complete) {
    StringVec ids;
    ids.push(String{} << appID);
    ids.push(clientID);
    requestComplete(this, db()->requests, request, ZuMv(ids), created, ZuMv(complete));
  }

  AppEnrollmentSaga() = default;
  AppEnrollmentSaga(AppID appID_, String appName_, String appLabel_,
      String audience_, SignKey signKey_, String clientID_, Bytes secretDigest_,
      int64_t created_, ActionID catalogPublishOp_, ActionID operationQueryOp_,
      IdemRequest request_) :
    appID{ZuMv(appID_)},
    appName{ZuMv(appName_)},
    appLabel{ZuMv(appLabel_)},
    audience{ZuMv(audience_)},
    signKey{ZuMv(signKey_)},
    clientID{ZuMv(clientID_)},
    secretDigest{ZuMv(secretDigest_)},
    created{ZuMv(created_)},
    catalogPublishOp{ZuMv(catalogPublishOp_)},
    operationQueryOp{ZuMv(operationQueryOp_)},
    request{ZuMv(request_)} { }
  AppEnrollmentSaga(AppEnrollmentArgs args) :
    AppEnrollmentSaga{ZuMv(args.appID), ZuMv(args.appName),
      ZuMv(args.appLabel), ZuMv(args.audience), ZuMv(args.signKey),
      ZuMv(args.clientID), ZuMv(args.secretDigest), ZuMv(args.created),
      ZuMv(args.catalogPublishOp), ZuMv(args.operationQueryOp),
      ZuMv(args.request)} { }
  ~AppEnrollmentSaga() override;
};

constexpr ZdbSagaPhase AppEnrollmentSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Insert, ZdbSagaBoth(insertApp)),
  ZdbSagaPhase(zum.sign_key, Insert, ZdbSagaBoth(insertSignKey)),
  ZdbSagaPhase(zum.client, Insert, ZdbSagaBoth(insertClient)),
  ZdbSagaPhase(zum.admin_access, Insert, ZdbSagaBoth(insertAdminAccess)),
  ZdbSagaPhase(zum.auth_policy, Insert, ZdbSagaBoth(insertAuthPolicy)),
  ZdbSagaPhase(zum.sign_key, Update, ZdbSagaBoth(releaseSignKey)),
  ZdbSagaPhase(zum.client, Update, ZdbSagaBoth(releaseClient)),
  ZdbSagaPhase(zum.admin_access, Update, ZdbSagaBoth(releaseAdminAccess)),
  ZdbSagaPhase(zum.auth_policy, Update, ZdbSagaBoth(releaseAuthPolicy)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(updateApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

ZfStruct(, (AppEnrollmentSaga, FB),
  (appID,		(Ctor<0>),	UInt64),
  (appName,		(Ctor<1>),	String),
  (appLabel,		(Ctor<2>),	String),
  (audience,		(Ctor<3>),	String),
  (signKey,		(Ctor<4>),	UDT),
  (clientID,		(Ctor<5>),	String),
  (secretDigest,	(Ctor<6>),	Bytes),
  (created,		(Ctor<7>),	Int64),
  (catalogPublishOp,	(Ctor<8>),	UInt32),
  (operationQueryOp,	(Ctor<9>),	UInt32),
  (request,		(Ctor<10>),	UDT));

AppEnrollmentSaga::~AppEnrollmentSaga() = default;

SagaRef appEnrollment(ZuBSpan data) {
  return AppEnrollmentSaga::load(data);
}

Zdb_::SagaDef appEnrollmentDef() {
  return AppEnrollmentSaga::def();
}
SagaRef appEnrollment(AppEnrollmentArgs args) {
  return new AppEnrollmentSaga{ZuMv(args)};
}

} // namespace Zum
