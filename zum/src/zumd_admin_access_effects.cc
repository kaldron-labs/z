//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_admin_access_put.hh"
#include "saga/zumd_admin_access_state.hh"
#include "saga/zumd_policy_put.hh"
#include <zof/zumd_db.hh>
#include "zumd_admin_access_tbl.hh"
#include "zumd_auth_policy_tbl.hh"
#include "zumd_client_tbl.hh"
#include "zumd_provider_tbl.hh"
#include "zumd_user_tbl.hh"
#include <zof/zumd_saga_admin_ops.hh>
#include "zumd_app_effects.hh"
#include "zumd_saga_request.hh"
#include "zumd_tables.hh"

namespace Zum {

void registerAdminAccess(DB *db)
{
  db->adminAccess = db->initTable<AdminAccess>("zum.admin_access");
}

void registerAuthPolicy(DB *db)
{
  db->authPolicies = db->initTable<AuthPolicy>("zum.auth_policy");
}

bool AdminAccessPutSaga::unchanged() const
{ return false; }

template <bool Fwd> void AdminAccessPutSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void AdminAccessPutSaga::lockApp(CompleteFn complete)
{
  appEditStart<Fwd>(this, ZuMv(complete));
}

template <bool Fwd> void AdminAccessPutSaga::insertAdminAccess(CompleteFn complete)
{
  recordPut<Fwd, true>(this, db()->adminAccess, ZuMv(complete));
}

template <bool Fwd> void AdminAccessPutSaga::updateAdminAccess(CompleteFn complete)
{
  recordPut<Fwd, false>(this, db()->adminAccess, ZuMv(complete));
}

template <bool Fwd> void AdminAccessPutSaga::releaseAdminAccess(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->adminAccess, ZuMv(complete));
}

template <bool Fwd> void AdminAccessPutSaga::publishApp(CompleteFn complete)
{
  appEditPublish<Fwd>(this, app, updated, unchanged(), true, ZuMv(complete));
}

void AdminAccessPutSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned AdminAccessPutSaga::appError(const App &item) const
{
  return appVersionError(app, item);
}

unsigned AdminAccessPutSaga::recordError(const AdminAccess &item) const
{
  return putError(*this, item);
}

AdminAccess AdminAccessPutSaga::result() const { return accessResult(*this); }

void AdminAccessPutSaga::validate(Zdb_::SagaCompleteFn complete)
{
  if (!values.appID || values.appID != app.id || values.appID != before.appID ||
      !values.actorID || values.actorID != before.actorID ||
      values.actorKind != before.actorKind ||
      (values.actorKind != ActorKind::User && values.actorKind != ActorKind::Client) ||
      !uniqueRefs(values.roleIDs) || !uniqueRefs(values.operationIDs, false)) {
    setError(400); complete(false); return;
  }
  for (auto id: values.operationIDs)
    if (id >= MgmtOp::N || !managementRoute(id)) { setError(400); complete(false); return; }
  if (!before.version && (ifMatch || ifNoneMatch != "*")) {
    setError(ifMatch ? 412 : 428); complete(false); return;
  }
  switch (values.actorKind) {
    case ActorKind::User: {
      ZuBox<UserID> id;
      if (id.scan(values.actorID) != int(values.actorID.length()) ||
	  ZuCmp<UserID>::null(id) || !id) {
	setError(400); complete(false); return;
      }
      auto table = db()->users;
      table->run(0, [this, table, id = UserID{id}, complete = ZuMv(complete)]() mutable {
	table->template find<0>(0, ZuFwdTuple(id),
	  [this, complete = ZuMv(complete)](ZdbRowRef<User> row) mutable {
	    if (!row || row->data().owner || row->data().state == State::Revoked ||
		row->data().state == State::Consumed) {
	      setError(400); complete(false); return;
	    }
	    accessRefs(this, 0, ZuMv(complete));
	  });
      });
      return;
    }
    case ActorKind::Client: {
      auto table = db()->clients;
      table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
	table->template find<0>(0, ZuFwdTuple(values.actorID),
	  [this, complete = ZuMv(complete)](ZdbRowRef<Client> row) mutable {
	    if (!row || row->data().owner || row->data().state != State::Active ||
		clientType(row->data().profile) != ClientType::Confidential) {
	      setError(400); complete(false); return;
	    }
	    accessRefs(this, 0, ZuMv(complete));
	  });
      });
      return;
    }
  }
}

constexpr ZdbSagaPhase AdminAccessPutSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.admin_access, Insert, ZdbSagaBoth(insertAdminAccess)),
  ZdbSagaPhase(zum.admin_access, Update, ZdbSagaBoth(updateAdminAccess)),
  ZdbSagaPhase(zum.admin_access, Update, ZdbSagaBoth(releaseAdminAccess)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &AdminAccessPutSaga::def() { return define<adminAccessPut>(); }

bool AdminAccessStateSaga::unchanged() const
{ return state == before.state; }

void AdminAccessStateSaga::edit(AdminAccess &item) const
{
  item.state = state;
}

template <bool Fwd> void AdminAccessStateSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void AdminAccessStateSaga::updateAdminAccess(CompleteFn complete)
{
  recordEdit<Fwd>(this, db()->adminAccess, ZuMv(complete));
}

template <bool Fwd> void AdminAccessStateSaga::releaseAdminAccess(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->adminAccess, ZuMv(complete));
}

void AdminAccessStateSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned AdminAccessStateSaga::recordError(const AdminAccess &item) const
{
  return accessStateError(*this, item);
}

constexpr ZdbSagaPhase AdminAccessStateSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.admin_access, Update, ZdbSagaBoth(updateAdminAccess)),
  ZdbSagaPhase(zum.admin_access, Update, ZdbSagaBoth(releaseAdminAccess)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &AdminAccessStateSaga::def() { return define<adminAccessState>(); }

bool PolicyPutSaga::unchanged() const
{ return false; }

template <bool Fwd> void PolicyPutSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void PolicyPutSaga::lockApp(CompleteFn complete)
{
  appEditStart<Fwd>(this, ZuMv(complete));
}

template <bool Fwd> void PolicyPutSaga::insertAuthPolicy(CompleteFn complete)
{
  recordPut<Fwd, true>(this, db()->authPolicies, ZuMv(complete));
}

template <bool Fwd> void PolicyPutSaga::updateAuthPolicy(CompleteFn complete)
{
  recordPut<Fwd, false>(this, db()->authPolicies, ZuMv(complete));
}

template <bool Fwd> void PolicyPutSaga::releaseAuthPolicy(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->authPolicies, ZuMv(complete));
}

template <bool Fwd> void PolicyPutSaga::publishApp(CompleteFn complete)
{
  appEditPublish<Fwd>(this, app, updated, unchanged(), true, ZuMv(complete));
}

void PolicyPutSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned PolicyPutSaga::appError(const App &item) const
{
  return appVersionError(app, item);
}

unsigned PolicyPutSaga::recordError(const AuthPolicy &item) const
{
  return putError(*this, item);
}

AuthPolicy PolicyPutSaga::result() const
{
  AuthPolicy item = values;
  item.version = before.version + 1;
  item.created = before.version ? before.created : updated;
  item.updated = updated;
  item.owner = 0;
  return item;
}

void PolicyPutSaga::validate(Zdb_::SagaCompleteFn complete)
{
  if (!values.appID || values.appID != before.appID || values.appID != app.id ||
      !values.localFirst ||
      values.eligibilityMode < 0 || values.eligibilityMode >= EligibilityMode::N ||
      values.consentPolicy < 0 || values.consentPolicy >= ConsentPolicy::N ||
      values.state < 0 || values.state >= State::N || !values.assignmentMaxAge ||
      !values.sessionIdle || !values.sessionAbsolute || !values.tokenLifetime ||
      values.sessionIdle > values.sessionAbsolute ||
      (values.providerID && values.eligibilityMode == EligibilityMode::ClaimValues &&
	(!values.eligibilityClaim || !values.eligibilityValues))) {
    setError(400); complete(false); return;
  }
  if (!before.version && (ifMatch || ifNoneMatch != "*")) {
    setError(ifMatch ? 412 : 428); complete(false); return;
  }
  if (!values.providerID) { complete(true); return; }
  auto providers = db()->providers;
  providers->run(0, [this, providers, complete = ZuMv(complete)]() mutable {
    providers->template find<0>(0, ZuFwdTuple(values.providerID),
      [this, complete = ZuMv(complete)](ZdbRowRef<Provider> row) mutable {
	if (!row || row->data().owner || row->data().state != State::Active) {
	  setError(400); complete(false); return;
	}
	complete(true);
      });
  });
}

constexpr ZdbSagaPhase PolicyPutSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.auth_policy, Insert, ZdbSagaBoth(insertAuthPolicy)),
  ZdbSagaPhase(zum.auth_policy, Update, ZdbSagaBoth(updateAuthPolicy)),
  ZdbSagaPhase(zum.auth_policy, Update, ZdbSagaBoth(releaseAuthPolicy)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &PolicyPutSaga::def() { return define<policyPut>(); }

} // namespace Zum
