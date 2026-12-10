//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_catalog_publish.hh"
#include "saga/zumd_app_enrollment.hh"
#include <zof/zumd_db.hh>
#include "zumd_action_tbl.hh"
#include "zumd_admin_access_tbl.hh"
#include "zumd_app_tbl.hh"
#include "zumd_auth_policy_tbl.hh"
#include "zumd_client_tbl.hh"
#include "zumd_client_access_tbl.hh"
#include "zumd_role_tbl.hh"
#include "zumd_sign_key_tbl.hh"
#include <zof/ZtlsSec.hh>
#include <zof/ZmHeap.hh>
#include "zumd_saga_request.hh"

namespace Zum {

template <bool Fwd>
template <typename Row>
void CatalogPublishSaga::Release<Fwd>::operator ()(Row *row, Zdb_::SagaCompleteFn &&complete) {
  if (!row) { complete(!Fwd); return; }
  if (row->data().owner != (Fwd ? saga->id() : uint128_t{0}) ||
      row->data().version != version) {
    complete(false); return;
  }
  row->data().owner = Fwd ? uint128_t{0} : saga->id();
  complete(row->commit());
}

template <typename T> bool CatalogPublishSaga::valid(const T &item) const
{
  if constexpr (ZuIsSame<T, Client>{})
    return item.appID == before.id && !item.owner && item.version &&
      item.state != State::Pending;
  else if constexpr (ZuIsSame<T, ClientAccess>{})
    return item.appID == before.id && !item.owner && item.version &&
      item.state != State::Pending;
  else
    return item.appID == before.id && !item.owner &&
      item.origin == Origin::Standard && item.version;
}

template <bool Fwd, typename Table>
void CatalogPublishSaga::insertRows(Table *table, const BytesVec &images, CompleteFn complete)
{
  using T = Table::T;
  auto image = &images[iteration()];
  table->run(0, [this, table, image, complete = ZuMv(complete)]() mutable {
    T item;
    if (!SagaImage::load(*image, item) || !valid(item) || item.version != 1) {
      complete(false); return;
    }
    if constexpr (Fwd) {
      auto apply = [this, table, complete = ZuMv(complete)](T item, bool ok) mutable {
	if (!ok) { complete(false); return; }
	ZdbRowRef<T> row = new ZdbRow<T>{table, ZdbShard{0}};
	this->insert(
	  table, ZuMv(row), ZuMv(complete),
	  [this, item = ZuMv(item)](ZdbRow<T> *row, CompleteFn &&complete) mutable {
	    new (row->ptr()) T{ZuMv(item)};
	    row->data().owner = id();
	    complete(row->commit());
	  });
      };
      if constexpr (ZuIsSame<T, Role>{}) {
	auto roleID = item.id;
	auto key = ZuStructKeyT<Role, 1>{ZuStructKey<1>(item)};
	table->template find<1>(0, ZuMv(key),
	  [roleID, item = ZuMv(item), apply = ZuMv(apply)](
	      ZdbRowRef<Role> row) mutable {
	    // A later release can have cleared the owner before this
	    // insertion is replayed.  Let the saga's intended UN decide
	    // whether the insertion already committed.
	    bool ok = !row || row->data().id == roleID;
	    apply(ZuMv(item), ok);
	  });
      } else apply(ZuMv(item), true);
    } else {
      ZuStructKeyT<T, 0> key{ZuStructKey<0>(item)};
      this->template findDel<0>(table, 0, ZuMv(key), ZuMv(complete),
	[this](ZdbRow<T> *row, CompleteFn &&complete) mutable {
	  if (!row) { complete(true); return; }
	  if (row->data().owner != id() || row->data().version != 1) {
	    complete(false); return;
	  }
	  complete(row->commit());
	});
    }
  });
}

template <bool Fwd, typename Table>
void CatalogPublishSaga::change(Table *table, const BytesVec &images, CompleteFn complete)
{
  using T = Table::T;
  auto image = &images[iteration()];
  table->run(0, [this, table, image, complete = ZuMv(complete)]() mutable {
    CatalogEdit edit;
    T old, next;
    if (!SagaImage::load(*image, edit) ||
	!SagaImage::load(edit.before, old) || !SagaImage::load(edit.after, next) ||
	!valid(old) || !valid(next) || old.version == UINT64_MAX ||
	next.version != old.version + 1 ||
	ZuStructKey<0>(old) != ZuStructKey<0>(next) ||
	ZuStructKey<1>(old) != ZuStructKey<1>(next)) {
      complete(false); return;
    }
    ZuStructKeyT<T, 0> key{ZuStructKey<0>(old)};
    this->template findUpd<0>(table, 0, ZuMv(key), ZuMv(complete),
      [this, old = ZuMv(old), next = ZuMv(next)](
	  ZdbRow<T> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(!Fwd); return; }
	auto &item = row->data();
	if (item.owner != (Fwd ? uint128_t{0} : id()) ||
	    item.version != (Fwd ? old.version : next.version)) {
	  complete(false); return;
	}
	item = Fwd ? ZuMv(next) : ZuMv(old);
	item.owner = Fwd ? id() : uint128_t{0};
	complete(row->commit());
      });
  });
}

template <bool Fwd, bool Added, typename Table>
void CatalogPublishSaga::release(Table *table, const BytesVec &images, CompleteFn complete)
{
  using T = Table::T;
  auto image = &images[iteration()];
  table->run(0, [this, table, image, complete = ZuMv(complete)]() mutable {
    T next;
    bool loaded;
    if constexpr (Added) loaded = SagaImage::load(*image, next);
    else {
      CatalogEdit edit;
      loaded = SagaImage::load(*image, edit) && SagaImage::load(edit.after, next);
    }
    if (!loaded || !valid(next)) { complete(false); return; }
    ZuStructKeyT<T, 0> key{ZuStructKey<0>(next)};
    this->template findUpd<0>(table, 0, ZuMv(key), ZuMv(complete),
      Release<Fwd>{this, next.version});
  });
}

template <bool Fwd> void CatalogPublishSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::lockApp(CompleteFn complete)
{
  if (before.version == after.version) {
    skip(ZuMv(complete)); return;
  }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->apps, 0, ZuFwdTuple(before.id), ZuMv(complete),
      [this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(!Fwd); return; }
	auto &app = row->data();
	if (!before.id || before.owner || after.owner || before.id != after.id ||
	    before.state != State::Active || before.version == UINT64_MAX ||
	    before.authVersion == UINT64_MAX || after.version != before.version + 1 ||
	    after.authVersion != before.authVersion + 1 ||
	    after.catalogRevision < before.catalogRevision ||
	    after.nextActionID < before.nextActionID ||
	    app.owner != (Fwd ? uint128_t{0} : id()) ||
	    app.version != before.version || app.authVersion != before.authVersion) {
	  complete(false); return;
	}
	app.owner = Fwd ? id() : uint128_t{0};
	complete(row->commit());
      });
  });
}

template <bool Fwd> void CatalogPublishSaga::insertAction(CompleteFn complete)
{
  insertRows<Fwd>(db()->actions, actions.added, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::updateAction(CompleteFn complete)
{
  change<Fwd>(db()->actions, actions.changed, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::insertRole(CompleteFn complete)
{
  insertRows<Fwd>(db()->roles, roles.added, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::updateRole(CompleteFn complete)
{
  change<Fwd>(db()->roles, roles.changed, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::insertClient(CompleteFn complete)
{
  insertRows<Fwd>(db()->clients, clients.added, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::updateClient(CompleteFn complete)
{
  change<Fwd>(db()->clients, clients.changed, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::insertClientAccess(CompleteFn complete)
{
  insertRows<Fwd>(db()->clientAccess, clientAccess.added, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::updateClientAccess(CompleteFn complete)
{
  change<Fwd>(db()->clientAccess, clientAccess.changed, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::releaseAddedAction(CompleteFn complete)
{
  release<Fwd, true>(db()->actions, actions.added, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::releaseChangedAction(CompleteFn complete)
{
  release<Fwd, false>(db()->actions, actions.changed, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::releaseAddedRole(CompleteFn complete)
{
  release<Fwd, true>(db()->roles, roles.added, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::releaseChangedRole(CompleteFn complete)
{
  release<Fwd, false>(db()->roles, roles.changed, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::releaseAddedClient(CompleteFn complete)
{
  release<Fwd, true>(db()->clients, clients.added, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::releaseChangedClient(CompleteFn complete)
{
  release<Fwd, false>(db()->clients, clients.changed, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::releaseAddedClientAccess(CompleteFn complete)
{
  release<Fwd, true>(db()->clientAccess, clientAccess.added, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::releaseChangedClientAccess(CompleteFn complete)
{
  release<Fwd, false>(db()->clientAccess, clientAccess.changed, ZuMv(complete));
}

template <bool Fwd> void CatalogPublishSaga::publishApp(CompleteFn complete)
{
  if (before.version == after.version) {
    skip(ZuMv(complete)); return;
  }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->apps, 0, ZuFwdTuple(before.id), ZuMv(complete),
      [this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(!Fwd); return; }
	auto &app = row->data();
	const auto &expected = Fwd ? before : after;
	if (app.owner != (Fwd ? id() : uint128_t{0}) ||
	    app.version != expected.version ||
	    app.authVersion != expected.authVersion) { complete(!Fwd); return; }
	app = Fwd ? after : before;
	if constexpr (!Fwd) app.owner = id();
	complete(row->commit());
      });
  });
}

void CatalogPublishSaga::finish(CompleteFn complete)
{
  StringVec ids;
  ids.push(String{} << before.id);
  requestComplete(this, request, ZuMv(ids),
    before.version == after.version ? request.created : after.updated,
    ZuMv(complete));
}

constexpr ZdbSagaPhase CatalogPublishSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaRepeatPhase(zum.action, Insert, saga.actions.added.length(), ZdbSagaBoth(insertAction)),
  ZdbSagaRepeatPhase(zum.action, Update, saga.actions.changed.length(),
    ZdbSagaBoth(updateAction)),
  ZdbSagaRepeatPhase(zum.role, Insert, saga.roles.added.length(), ZdbSagaBoth(insertRole)),
  ZdbSagaRepeatPhase(zum.role, Update, saga.roles.changed.length(), ZdbSagaBoth(updateRole)),
  ZdbSagaRepeatPhase(zum.client, Insert, saga.clients.added.length(), ZdbSagaBoth(insertClient)),
  ZdbSagaRepeatPhase(zum.client, Update, saga.clients.changed.length(),
    ZdbSagaBoth(updateClient)),
  ZdbSagaRepeatPhase(zum.client_access, Insert, saga.clientAccess.added.length(),
    ZdbSagaBoth(insertClientAccess)),
  ZdbSagaRepeatPhase(zum.client_access, Update, saga.clientAccess.changed.length(),
    ZdbSagaBoth(updateClientAccess)),
  ZdbSagaRepeatPhase(zum.action, Update, saga.actions.added.length(),
    ZdbSagaBoth(releaseAddedAction)),
  ZdbSagaRepeatPhase(zum.action, Update, saga.actions.changed.length(),
    ZdbSagaBoth(releaseChangedAction)),
  ZdbSagaRepeatPhase(zum.role, Update, saga.roles.added.length(), ZdbSagaBoth(releaseAddedRole)),
  ZdbSagaRepeatPhase(zum.role, Update, saga.roles.changed.length(),
    ZdbSagaBoth(releaseChangedRole)),
  ZdbSagaRepeatPhase(zum.client, Update, saga.clients.added.length(),
    ZdbSagaBoth(releaseAddedClient)),
  ZdbSagaRepeatPhase(zum.client, Update, saga.clients.changed.length(),
    ZdbSagaBoth(releaseChangedClient)),
  ZdbSagaRepeatPhase(zum.client_access, Update, saga.clientAccess.added.length(),
    ZdbSagaBoth(releaseAddedClientAccess)),
  ZdbSagaRepeatPhase(zum.client_access, Update, saga.clientAccess.changed.length(),
    ZdbSagaBoth(releaseChangedClientAccess)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &CatalogPublishSaga::def() { return define<catalogPublish>(); }

template <bool Fwd> void AppEnrollmentSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void AppEnrollmentSaga::insertApp(CompleteFn complete)
{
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

template <bool Fwd> void AppEnrollmentSaga::insertSignKey(CompleteFn complete)
{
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

template <bool Fwd> void AppEnrollmentSaga::insertClient(CompleteFn complete)
{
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

template <bool Fwd> void AppEnrollmentSaga::insertAdminAccess(CompleteFn complete)
{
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

template <bool Fwd> void AppEnrollmentSaga::insertAuthPolicy(CompleteFn complete)
{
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

template <bool Fwd> void AppEnrollmentSaga::updateApp(CompleteFn complete)
{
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

void AppEnrollmentSaga::finish(CompleteFn complete)
{
  StringVec ids;
  ids.push(String{} << appID);
  ids.push(clientID);
  requestComplete(this, request, ZuMv(ids), created, ZuMv(complete));
}

#define Zum_APP_ENROLL_RELEASE(fn, tableName, keyExpr, optionalExpr) \
  template <bool Fwd> void AppEnrollmentSaga::fn(CompleteFn complete) { \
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

  Zum_APP_ENROLL_RELEASE(releaseSignKey, signKeys,
    ZuFwdTuple(signKey.id), !signKey.id)
  Zum_APP_ENROLL_RELEASE(releaseClient, clients,
    ZuFwdTuple(clientID), false)
  Zum_APP_ENROLL_RELEASE(releaseAdminAccess, adminAccess,
    ZuFwdTuple(ActorKind::Client, clientID, appID), false)
  Zum_APP_ENROLL_RELEASE(releaseAuthPolicy, authPolicies,
    ZuFwdTuple(appID), false)

#undef Zum_APP_ENROLL_RELEASE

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

const Zdb_::SagaDef &AppEnrollmentSaga::def() { return define<appEnrollment>(); }

} // namespace Zum
