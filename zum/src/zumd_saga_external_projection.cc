//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_saga_external_projection.hh>
#include <zof/zumd_identity_db.hh>
#include <zof/zumd_app_db.hh>
#include <zof/zumd_provider_db.hh>
#include <zof/zumd_key_db.hh>
#include <zof/zumd_request_db.hh>
#include <zof/ZtlsSec.hh>
#include <zof/ZmHeap.hh>

namespace Zum {

struct ExternalProjectionSaga : public ZmHeap<ExternalProjectionSaga>,
    public ZdbSaga<ExternalProjectionSaga, DB> {
friend inline ZuStringT<"Zum.ExternalProjectionSaga"> ZmHeapID(ExternalProjectionSaga *);
friend Zfb::AsTable<"Zum.fbs.ExternalProjection"> ZfbFmt(ExternalProjectionSaga *);

  using Base = ZdbSaga<ExternalProjectionSaga, DB>;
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
  using Type = ZuStringT<"externalProjection.v1">;
  static const ZdbSagaPhase	phases[];

  ProviderID	providerID = 0;
  String	issuer;
  String	subject;
  UserID	userID = 0;
  String	name;
  Bytes		handle;
  int64_t	created = 0;

  template <bool Fwd> void insertExtIdentity(CompleteFn complete) {
    db()->shardRun(0, [this,
        complete = ZuMv(complete)]() mutable {
      auto key = ZuFwdTuple(providerID, issuer, subject);
      if constexpr (Fwd) {
	ZdbRowRef<ExtIdentity> row = new ZdbRow<ExtIdentity>{
	  db()->extIdentities, ZdbShard{0}};
	insert(db()->extIdentities, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<ExtIdentity> *row, CompleteFn &&complete) mutable {
	    new (row->ptr()) ExtIdentity{.providerID = providerID,
	      .issuer = issuer, .subject = subject, .userID = userID,
	      .created = created, .updated = created, .owner = id()};
	    complete(row->commit());
	  });
      } else {
	this->template findDel<0>(db()->extIdentities, 0, ZuMv(key),
	  ZuMv(complete), [this](ZdbRow<ExtIdentity> *row,
	      CompleteFn &&complete) mutable {
	    if (!row || row->data().owner != id()) {
	      complete(true);
	      return;
	    }
	    complete(row->commit());
	  });
      }
    });
  }

  template <bool Fwd> void insertUser(CompleteFn complete) {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      if constexpr (Fwd) {
	ZdbRowRef<User> row = new ZdbRow<User>{db()->users, ZdbShard{0}};
	insert(db()->users, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<User> *row, CompleteFn &&complete) mutable {
	    new (row->ptr()) User{.id = userID, .source = UserSource::External,
	      .name = name, .handle = handle, .created = created, .updated = created,
	      .state = State::Pending, .owner = id()};
	    complete(row->commit());
	  });
      } else {
	this->template findDel<0>(db()->users, 0, ZuFwdTuple(userID),
	  ZuMv(complete), [this](ZdbRow<User> *row,
	      CompleteFn &&complete) mutable {
	    if (!row || row->data().owner != id() ||
		row->data().state != State::Pending) {
	      complete(true);
	      return;
	    }
	    complete(row->commit());
	  });
      }
    });
  }

  template <bool Fwd> void updateUser(CompleteFn complete) {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      this->template findUpd<0>(db()->users, 0, ZuFwdTuple(userID),
	ZuMv(complete), [this](ZdbRow<User> *row,
	    CompleteFn &&complete) mutable {
	if (!row || row->data().owner != id() ||
	    row->data().state != (Fwd ? State::Pending : State::Active)) {
	  complete(!Fwd);
	  return;
	}
	row->data().state = Fwd ? State::Active : State::Pending;
	complete(row->commit());
      });
    });
  }

  template <bool Fwd> void releaseUser(CompleteFn complete) {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      this->template findUpd<0>(db()->users, 0, ZuFwdTuple(userID),
	ZuMv(complete), [this](ZdbRow<User> *row,
	    CompleteFn &&complete) mutable {
	if (!row || row->data().state != State::Active ||
	    row->data().owner != (Fwd ? id() : uint128_t{0})) {
	  complete(!Fwd);
	  return;
	}
	row->data().owner = Fwd ? uint128_t{0} : id();
	complete(row->commit());
      });
    });
  }

  void finish(CompleteFn complete) {
    db()->shardRun(0, [this,
        complete = ZuMv(complete)]() mutable {
      this->template findUpd<0>(db()->extIdentities, 0,
	ZuFwdTuple(providerID, issuer, subject), ZuMv(complete),
	[this](ZdbRow<ExtIdentity> *row, CompleteFn &&complete) mutable {
	  if (!row || row->data().owner != id()) {
	    complete(false);
	    return;
	  }
	  row->data().owner = 0;
	  complete(row->commit());
	});
    });
  }

  ExternalProjectionSaga() = default;
  ExternalProjectionSaga(
      ProviderID providerID_, String issuer_,
      String subject_, UserID userID_,
      String name_, Bytes handle_,
      int64_t created_) :
    providerID{ZuMv(providerID_)},
    issuer{ZuMv(issuer_)},
    subject{ZuMv(subject_)},
    userID{ZuMv(userID_)},
    name{ZuMv(name_)},
    handle{ZuMv(handle_)},
    created{ZuMv(created_)} { }
  ExternalProjectionSaga(ExternalProjectionArgs args) :
    ExternalProjectionSaga{
      ZuMv(args.providerID), ZuMv(args.issuer), ZuMv(args.subject),
      ZuMv(args.userID), ZuMv(args.name), ZuMv(args.handle),
      ZuMv(args.created)} { }
  ~ExternalProjectionSaga() override;
};

constexpr ZdbSagaPhase ExternalProjectionSaga::phases[] = {
  ZdbSagaPhase(zum.ext_identity, Insert, ZdbSagaBoth(insertExtIdentity)),
  ZdbSagaPhase(zum.user, Insert, ZdbSagaBoth(insertUser)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(updateUser)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(releaseUser)),
  ZdbSagaPhase(zum.ext_identity, Update, ZdbSagaFn(finish))
};

ZfStruct(, (ExternalProjectionSaga, FB),
  (providerID,	(Ctor<0>),	UInt64),
  (issuer,	(Ctor<1>),	String),
  (subject,	(Ctor<2>),	String),
  (userID,	(Ctor<3>),	UInt64),
  (name,	(Ctor<4>),	String),
  (handle,	(Ctor<5>),	Bytes),
  (created,	(Ctor<6>),	Int64));

ExternalProjectionSaga::~ExternalProjectionSaga() = default;

SagaRef externalProjection(ZuBSpan data) {
  return ExternalProjectionSaga::load(data);
}

Zdb_::SagaDef externalProjectionDef() {
  return ExternalProjectionSaga::def();
}
SagaRef externalProjection(ExternalProjectionArgs args) {
  return new ExternalProjectionSaga{ZuMv(args)};
}

} // namespace Zum
