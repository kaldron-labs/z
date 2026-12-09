//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_client_add.hh"
#include "saga/zumd_client_edit.hh"
#include "saga/zumd_client_access_put.hh"
#include "saga/zumd_client_access_state.hh"
#include <zof/zumd_db.hh>
#include "zumd_client_tbl.hh"
#include "zumd_client_access_tbl.hh"
#include <zof/zumd_saga_admin_ops.hh>
#include <zof/ZtlsSec.hh>
#include "zumd_app_effects.hh"
#include "zumd_saga_request.hh"
#include "zumd_tables.hh"

namespace Zum {

void registerClient(DB *db)
{
  db->clients = db->initTable<Client>("zum.client");
}

void registerClientAccess(DB *db)
{
  db->clientAccess = db->initTable<ClientAccess>("zum.client_access");
}

bool ClientAddSaga::unchanged() const
{ return false; }

template <bool Fwd> void ClientAddSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void ClientAddSaga::lockApp(CompleteFn complete)
{
  appEditStart<Fwd>(this, ZuMv(complete));
}

template <bool Fwd> void ClientAddSaga::insertClient(CompleteFn complete)
{
  recordPut<Fwd, true>(this, db()->clients, ZuMv(complete));
}

template <bool Fwd> void ClientAddSaga::releaseClient(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->clients, ZuMv(complete));
}

template <bool Fwd> void ClientAddSaga::publishApp(CompleteFn complete)
{
  appEditPublish<Fwd>(this, app, updated, unchanged(), true, ZuMv(complete));
}

void ClientAddSaga::finish(CompleteFn complete)
{
  StringVec ids;
  ids.push(values.id);
  requestComplete(this, request, ZuMv(ids), updated, ZuMv(complete));
}

unsigned ClientAddSaga::appError(const App &item) const
{
  return appVersionError(app, item);
}

Client ClientAddSaga::result() const
{
  Client item = values;
  item.state = State::Active;
  item.version = item.secretVersion = 1;
  item.created = item.updated = updated;
  item.owner = 0;
  return item;
}

void ClientAddSaga::validate(Zdb_::SagaCompleteFn complete)
{
  if (!values.id || values.id != before.id || !values.appID ||
      values.appID != app.id || values.appID != before.appID ||
      !clientConfigValid(values.profile, values.grants, values.refreshAllowed,
        values.redirects)) {
    setError(400); complete(false); return;
  }
  if (clientType(values.profile) == ClientType::Confidential ?
      values.secretDigest.length() != Ztls::SecretHash::Size :
      bool(values.secretDigest)) {
    setError(400); complete(false); return;
  }
  if (before.version) { setError(409); complete(false); return; }
  complete(true);
}

constexpr ZdbSagaPhase ClientAddSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.client, Insert, ZdbSagaBoth(insertClient)),
  ZdbSagaPhase(zum.client, Update, ZdbSagaBoth(releaseClient)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &ClientAddSaga::def() { return define<clientAdd>(); }

bool ClientEditSaga::unchanged() const
{ return stateOnly && state == before.state; }

template <bool Fwd> void ClientEditSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void ClientEditSaga::updateClient(CompleteFn complete)
{
  recordEdit<Fwd>(this, db()->clients, ZuMv(complete));
}

template <bool Fwd> void ClientEditSaga::releaseClient(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->clients, ZuMv(complete));
}

void ClientEditSaga::finish(CompleteFn complete)
{
  StringVec ids;
  if (fields == Secret) ids.push(before.id);
  requestComplete(this, request, ZuMv(ids), updated, ZuMv(complete));
}

void ClientEditSaga::edit(Client &item) const
{
  if (fields == Secret) {
    if (overlapSeconds) {
	item.previousSecretDigest = item.secretDigest;
	item.previousSecretExpires = updated + overlapSeconds;
    } else {
	item.previousSecretDigest.null();
	item.previousSecretExpires = 0;
    }
    item.secretDigest = values.secretDigest;
    item.secretVersion = before.secretVersion + 1;
    return;
  }
  if (fields & 1) item.label = values.label;
  if (fields & 2) item.redirects = values.redirects;
  if (fields & 4) item.grants = values.grants;
  if (fields & 8) item.identityScopes = values.identityScopes;
}

unsigned ClientEditSaga::recordError(const Client &item) const
{
  if (stateOnly ? state < 0 || state >= State::N :
      !fields || (fields != Secret && (fields & ~15U)))
    return 400;
  String etag{"\"v"};
  etag << item.version << '"';
  if (ifMatch != etag || item.version != before.version) return 412;
  if (!before.version || before.owner || item.owner || item.state == State::Revoked ||
      (!unchanged() && before.version == UINT64_MAX)) return 409;
  if (!stateOnly && fields == Secret) {
    if (values.secretDigest.length() != Ztls::SecretHash::Size ||
        updated > INT64_MAX - overlapSeconds) return 400;
    return clientType(item.profile) != ClientType::Confidential ||
      item.secretVersion != before.secretVersion || before.secretVersion == UINT64_MAX ? 409 : 0;
  }
  if (!stateOnly && !clientConfigValid(item.profile,
      (fields & 4) ? values.grants : item.grants,
      item.refreshAllowed,
      (fields & 2) ? values.redirects : item.redirects)) return 409;
  return 0;
}

Client ClientEditSaga::result() const
{
  Client item = before;
  if (!unchanged()) {
    if (stateOnly) item.state = state;
    else edit(item);
    item.version = before.version + 1;
    item.updated = updated;
  }
  item.owner = 0;
  return item;
}

constexpr ZdbSagaPhase ClientEditSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.client, Update, ZdbSagaBoth(updateClient)),
  ZdbSagaPhase(zum.client, Update, ZdbSagaBoth(releaseClient)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &ClientEditSaga::def() { return define<clientEdit>(); }

bool ClientAccessPutSaga::unchanged() const
{ return false; }

template <bool Fwd> void ClientAccessPutSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void ClientAccessPutSaga::lockApp(CompleteFn complete)
{
  appEditStart<Fwd>(this, ZuMv(complete));
}

template <bool Fwd> void ClientAccessPutSaga::insertClientAccess(CompleteFn complete)
{
  recordPut<Fwd, true>(this, db()->clientAccess, ZuMv(complete));
}

template <bool Fwd> void ClientAccessPutSaga::updateClientAccess(CompleteFn complete)
{
  recordPut<Fwd, false>(this, db()->clientAccess, ZuMv(complete));
}

template <bool Fwd> void ClientAccessPutSaga::releaseClientAccess(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->clientAccess, ZuMv(complete));
}

template <bool Fwd> void ClientAccessPutSaga::publishApp(CompleteFn complete)
{
  appEditPublish<Fwd>(this, app, updated, unchanged(), true, ZuMv(complete));
}

void ClientAccessPutSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned ClientAccessPutSaga::appError(const App &item) const
{
  return appVersionError(app, item);
}

unsigned ClientAccessPutSaga::recordError(const ClientAccess &item) const
{
  if (auto code = putError(*this, item)) return code;
  return item.authVersion != before.authVersion || before.authVersion == UINT64_MAX ? 409 : 0;
}

ClientAccess ClientAccessPutSaga::result() const { return accessResult(*this); }

void ClientAccessPutSaga::validate(Zdb_::SagaCompleteFn complete)
{
  if (!values.appID || values.appID != app.id || values.appID != before.appID ||
      !values.clientID || values.clientID != before.clientID ||
      !uniqueRefs(values.roleIDs)) {
    setError(400); complete(false); return;
  }
  if (!before.version && (ifMatch || ifNoneMatch != "*")) {
    setError(ifMatch ? 412 : 428); complete(false); return;
  }
  auto clients = db()->clients;
  clients->run(0, [this, clients, complete = ZuMv(complete)]() mutable {
    clients->template find<0>(0, ZuFwdTuple(values.clientID),
      [this, complete = ZuMv(complete)](ZdbRowRef<Client> row) mutable {
	if (!row || row->data().owner || row->data().state != State::Active) {
	  setError(400); complete(false); return;
	}
	accessRefs(this, 0, ZuMv(complete));
      });
  });
}

constexpr ZdbSagaPhase ClientAccessPutSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.client_access, Insert, ZdbSagaBoth(insertClientAccess)),
  ZdbSagaPhase(zum.client_access, Update, ZdbSagaBoth(updateClientAccess)),
  ZdbSagaPhase(zum.client_access, Update, ZdbSagaBoth(releaseClientAccess)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &ClientAccessPutSaga::def() { return define<clientAccessPut>(); }

bool ClientAccessStateSaga::unchanged() const
{ return state == before.state; }

void ClientAccessStateSaga::edit(ClientAccess &item) const
{
  item.state = state;
  item.authVersion = before.authVersion + 1;
}

template <bool Fwd> void ClientAccessStateSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void ClientAccessStateSaga::updateClientAccess(CompleteFn complete)
{
  recordEdit<Fwd>(this, db()->clientAccess, ZuMv(complete));
}

template <bool Fwd> void ClientAccessStateSaga::releaseClientAccess(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->clientAccess, ZuMv(complete));
}

void ClientAccessStateSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned ClientAccessStateSaga::recordError(const ClientAccess &item) const
{
  return accessStateError(*this, item);
}

constexpr ZdbSagaPhase ClientAccessStateSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.client_access, Update, ZdbSagaBoth(updateClientAccess)),
  ZdbSagaPhase(zum.client_access, Update, ZdbSagaBoth(releaseClientAccess)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &ClientAccessStateSaga::def() { return define<clientAccessState>(); }

} // namespace Zum
