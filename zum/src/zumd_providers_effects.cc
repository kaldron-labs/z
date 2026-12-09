//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_provider_add.hh"
#include "saga/zumd_provider_edit.hh"
#include "saga/zumd_external_projection.hh"
#include "saga/zumd_app_cleanup.hh"
#include <zof/zumd_db.hh>
#include "zumd_consent_tbl.hh"
#include "zumd_evidence_tbl.hh"
#include "zumd_ext_identity_tbl.hh"
#include "zumd_provider_tbl.hh"
#include "zumd_user_tbl.hh"
#include <zof/zumd_saga_admin_ops.hh>
#include <zof/ZtlsSec.hh>
#include <zof/ZmHeap.hh>
#include "zumd_app_effects.hh"
#include "zumd_saga_request.hh"
#include "zumd_tables.hh"

namespace Zum {

void registerProvider(DB *db)
{
  db->providers = db->initTable<Provider>("zum.provider");
}

void registerExtIdentity(DB *db)
{
  db->extIdentities = db->initTable<ExtIdentity>("zum.ext_identity");
}

void registerEvidence(DB *db)
{
  db->evidence = db->initTable<Evidence>("zum.evidence");
}

bool ProviderAddSaga::unchanged() const
{ return false; }

template <bool Fwd> void ProviderAddSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void ProviderAddSaga::insertProvider(CompleteFn complete)
{
  recordPut<Fwd, true>(this, db()->providers, ZuMv(complete));
}

template <bool Fwd> void ProviderAddSaga::releaseProvider(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->providers, ZuMv(complete));
}

void ProviderAddSaga::finish(CompleteFn complete)
{
  StringVec ids;
  ids.push(String{} << values.id);
  requestComplete(this, request, ZuMv(ids), updated, ZuMv(complete));
}

Provider ProviderAddSaga::result() const
{
  Provider item = values;
  item.state = State::Active;
  item.version = 1;
  item.created = item.updated = updated;
  item.owner = 0;
  return item;
}

void ProviderAddSaga::validate(Zdb_::SagaCompleteFn complete)
{
  if (!values.id || values.id == UINT64_MAX || values.id != before.id ||
      !values.name || !values.issuer || !values.clientID || !values.roleClaim ||
      values.claimSource < 0 || values.claimSource >= ClaimSource::N) {
    setError(400); complete(false); return;
  }
  if (before.version) { setError(409); complete(false); return; }
  complete(true);
}

constexpr ZdbSagaPhase ProviderAddSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.provider, Insert, ZdbSagaBoth(insertProvider)),
  ZdbSagaPhase(zum.provider, Update, ZdbSagaBoth(releaseProvider)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &ProviderAddSaga::def() { return define<providerAdd>(); }

bool ProviderEditSaga::unchanged() const
{ return stateOnly && state == before.state; }

template <bool Fwd> void ProviderEditSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void ProviderEditSaga::updateProvider(CompleteFn complete)
{
  recordEdit<Fwd>(this, db()->providers, ZuMv(complete));
}

template <bool Fwd> void ProviderEditSaga::releaseProvider(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->providers, ZuMv(complete));
}

void ProviderEditSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

void ProviderEditSaga::edit(Provider &item) const
{
  if (fields & 1) item.issuer = values.issuer;
  if (fields & 2) item.clientID = values.clientID;
  if (fields & 4) item.clientSecret = values.clientSecret;
  if (fields & 8) item.scopes = values.scopes;
  if (fields & 16) item.roleClaim = values.roleClaim;
  if (fields & 32) item.claimSource = values.claimSource;
}

unsigned ProviderEditSaga::recordError(const Provider &item) const
{
  if (stateOnly ? state < 0 || state >= State::N : !fields || (fields & ~63U))
    return 400;
  String etag{"\"v"};
  etag << item.version << '"';
  if (ifMatch != etag || item.version != before.version) return 412;
  if (!before.version || before.owner || item.owner || item.state == State::Revoked ||
      (!unchanged() && before.version == UINT64_MAX)) return 409;
  if (stateOnly) return 0;
  if (!((fields & 1) ? values.issuer : item.issuer) ||
      !((fields & 2) ? values.clientID : item.clientID) ||
      !((fields & 16) ? values.roleClaim : item.roleClaim) ||
      ((fields & 4) && !values.clientSecret) ||
      ((fields & 32) && (values.claimSource < 0 || values.claimSource >= ClaimSource::N)))
    return 409;
  return 0;
}

constexpr ZdbSagaPhase ProviderEditSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.provider, Update, ZdbSagaBoth(updateProvider)),
  ZdbSagaPhase(zum.provider, Update, ZdbSagaBoth(releaseProvider)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &ProviderEditSaga::def() { return define<providerEdit>(); }

template <bool Fwd> void ExternalProjectionSaga::insertExtIdentity(CompleteFn complete)
{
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

template <bool Fwd> void ExternalProjectionSaga::insertUser(CompleteFn complete)
{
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

template <bool Fwd> void ExternalProjectionSaga::updateUser(CompleteFn complete)
{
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

template <bool Fwd> void ExternalProjectionSaga::releaseUser(CompleteFn complete)
{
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

void ExternalProjectionSaga::finish(CompleteFn complete)
{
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

constexpr ZdbSagaPhase ExternalProjectionSaga::phases[] = {
  ZdbSagaPhase(zum.ext_identity, Insert, ZdbSagaBoth(insertExtIdentity)),
  ZdbSagaPhase(zum.user, Insert, ZdbSagaBoth(insertUser)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(updateUser)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(releaseUser)),
  ZdbSagaPhase(zum.ext_identity, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &ExternalProjectionSaga::def() { return define<externalProjection>(); }

template <bool Fwd> void AppCleanupSaga::deleteEvidence(CompleteFn complete)
{
  if constexpr (!Fwd) { complete(true); return; }
  const auto &before = evidence[iteration()];
  if (!before.appID || before.appID != appID || before.owner || updated <= 0) {
    error = 400; complete(false); return;
  }
  auto table = db()->evidence;
  table->run(0, [this, table, before, complete = ZuMv(complete)]() mutable {
    this->template findDel<0>(table, 0,
      ZuFwdTuple(before.appID, before.userID, before.providerID),
      ZuMv(complete), [this, before = ZuMv(before)](
	  ZdbRow<Evidence> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(true); return; }
	const auto &item = row->data();
	if (item.owner != before.owner || item.appID != before.appID ||
	    item.version != before.version || item.updated != before.updated ||
	    item.deadline != before.deadline) {
	  error = 409; complete(false); return;
	}
	complete(row->commit());
      });
  });
}

template <bool Fwd> void AppCleanupSaga::deleteConsent(CompleteFn complete)
{
  if constexpr (!Fwd) { complete(true); return; }
  const auto &before = consents[iteration()];
  if (!before.appID || before.appID != appID || before.owner || updated <= 0) {
    error = 400; complete(false); return;
  }
  auto table = db()->consents;
  table->run(0, [this, table, before, complete = ZuMv(complete)]() mutable {
    this->template findDel<0>(table, 0,
      ZuFwdTuple(before.userID, before.clientID, before.appID),
      ZuMv(complete), [this, before = ZuMv(before)](
	  ZdbRow<Consent> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(true); return; }
	const auto &item = row->data();
	if (item.owner != before.owner || item.appID != before.appID ||
	    item.version != before.version || item.updated != before.updated ||
	    item.state != before.state) {
	  error = 409; complete(false); return;
	}
	complete(row->commit());
      });
  });
}

void AppCleanupSaga::finish(CompleteFn complete)
{ complete(true); }

constexpr ZdbSagaPhase AppCleanupSaga::phases[] = {
  ZdbSagaRepeatPhase(zum.evidence, Delete, saga.evidence.length(), ZdbSagaBoth(deleteEvidence)),
  ZdbSagaRepeatPhase(zum.consent, Delete, saga.consents.length(), ZdbSagaBoth(deleteConsent)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &AppCleanupSaga::def() { return define<appCleanup>(); }

} // namespace Zum
