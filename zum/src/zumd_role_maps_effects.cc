//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_role_map_put.hh"
#include "saga/zumd_role_map_delete.hh"
#include "saga/zumd_role_delete.hh"
#include <zof/zumd_db.hh>
#include "zumd_admin_access_tbl.hh"
#include "zumd_app_tbl.hh"
#include "zumd_assignment_tbl.hh"
#include "zumd_client_access_tbl.hh"
#include "zumd_provider_tbl.hh"
#include "zumd_role_tbl.hh"
#include "zumd_role_map_tbl.hh"
#include <zof/zumd_saga_admin_ops.hh>
#include <zof/zumd_saga_image.hh>
#include "zumd_app_effects.hh"
#include "zumd_saga_request.hh"
#include "zumd_tables.hh"

namespace Zum {

void registerRoleMap(DB *db)
{
  db->roleMaps = db->initTable<RoleMap>("zum.role_map");
}

bool RoleMapPutSaga::unchanged() const
{ return false; }

template <bool Fwd> void RoleMapPutSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void RoleMapPutSaga::lockApp(CompleteFn complete)
{
  appEditStart<Fwd>(this, ZuMv(complete));
}

template <bool Fwd> void RoleMapPutSaga::insertRoleMap(CompleteFn complete)
{
  recordPut<Fwd, true>(this, db()->roleMaps, ZuMv(complete));
}

template <bool Fwd> void RoleMapPutSaga::updateRoleMap(CompleteFn complete)
{
  recordPut<Fwd, false>(this, db()->roleMaps, ZuMv(complete));
}

template <bool Fwd> void RoleMapPutSaga::releaseRoleMap(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->roleMaps, ZuMv(complete));
}

template <bool Fwd> void RoleMapPutSaga::publishApp(CompleteFn complete)
{
  appEditPublish<Fwd>(this, app, updated, unchanged(), true, ZuMv(complete));
}

void RoleMapPutSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned RoleMapPutSaga::appError(const App &item) const
{
  return appVersionError(app, item);
}

unsigned RoleMapPutSaga::recordError(const RoleMap &item) const
{
  return putError(*this, item);
}

RoleMap RoleMapPutSaga::result() const
{
  return RoleMap{.appID = before.appID, .providerID = before.providerID,
    .value = before.value, .roleID = roleID, .state = State::Active,
    .version = before.version + 1, .created = before.version ? before.created : updated,
    .updated = updated};
}

void RoleMapPutSaga::validate(Zdb_::SagaCompleteFn complete)
{
  if (!before.appID || before.appID != app.id || !before.providerID || !before.value || !roleID) {
    setError(400); complete(false); return;
  }
  if (!before.version && (ifMatch || ifNoneMatch != "*")) {
    setError(ifMatch ? 412 : 428); complete(false); return;
  }
  auto providers = db()->providers;
  providers->run(0, [this, providers, complete = ZuMv(complete)]() mutable {
    providers->template find<0>(0, ZuFwdTuple(before.providerID),
      [this, complete = ZuMv(complete)](ZdbRowRef<Provider> row) mutable {
	if (!row || row->data().owner || row->data().state != State::Active) {
	  setError(400); complete(false); return;
	}
	auto roles = db()->roles;
	roles->run(0, [this, roles, complete = ZuMv(complete)]() mutable {
	  roles->template find<0>(0, ZuFwdTuple(before.appID, roleID),
	    [this, complete = ZuMv(complete)](ZdbRowRef<Role> row) mutable {
	      if (!row || row->data().owner || row->data().tombstone ||
		  row->data().state != State::Active) {
		setError(400); complete(false); return;
	      }
	      complete(true);
	    });
	});
      });
  });
}

constexpr ZdbSagaPhase RoleMapPutSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.role_map, Insert, ZdbSagaBoth(insertRoleMap)),
  ZdbSagaPhase(zum.role_map, Update, ZdbSagaBoth(updateRoleMap)),
  ZdbSagaPhase(zum.role_map, Update, ZdbSagaBoth(releaseRoleMap)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &RoleMapPutSaga::def() { return define<roleMapPut>(); }

bool RoleMapDeleteSaga::unchanged() const
{ return false; }

template <bool Fwd> void RoleMapDeleteSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void RoleMapDeleteSaga::lockApp(CompleteFn complete)
{
  appEditStart<Fwd>(this, ZuMv(complete));
}

template <bool Fwd> void RoleMapDeleteSaga::deleteRoleMap(CompleteFn complete)
{
  auto table = db()->roleMaps;
  table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
    if constexpr (Fwd) {
      RoleMapTable::Key<0> key{ZuStructKey<0>(before)};
      this->template findDel<0>(table, 0, key, ZuMv(complete),
	[this](ZdbRow<RoleMap> *row, CompleteFn &&complete) mutable {
	  if (!row) { setError(404); complete(false); return; }
	  if (auto code = recordError(row->data())) {
	    setError(code); complete(false); return;
	  }
	  complete(row->commit());
	});
    } else {
      ZdbRowRef<RoleMap> row = new ZdbRow<RoleMap>{table, ZdbShard{0}};
      insert(table, ZuMv(row), ZuMv(complete),
	[this](ZdbRow<RoleMap> *row, CompleteFn &&complete) mutable {
	  new (row->ptr()) RoleMap{before};
	  complete(row->commit());
	});
    }
  });
}

template <bool Fwd> void RoleMapDeleteSaga::publishApp(CompleteFn complete)
{
  appEditPublish<Fwd>(this, app, updated, unchanged(), true, ZuMv(complete));
}

void RoleMapDeleteSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned RoleMapDeleteSaga::appError(const App &item) const
{
  return appVersionError(app, item);
}

unsigned RoleMapDeleteSaga::recordError(const RoleMap &item) const
{
  String etag{"\"v"};
  etag << item.version << '"';
  if (ifMatch != etag || item.version != before.version) return 412;
  return !before.version || before.appID != app.id || before.owner || item.owner ? 409 : 0;
}

constexpr ZdbSagaPhase RoleMapDeleteSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.role_map, Delete, ZdbSagaBoth(deleteRoleMap)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &RoleMapDeleteSaga::def() { return define<roleMapDelete>(); }

template <typename T>
auto RoleDeleteSaga::authVersion(const T &item)
{
  if constexpr (ZuIsSame<T, Assignment>{} || ZuIsSame<T, ClientAccess>{})
    return item.authVersion;
  else
    return uint64_t{0};
}

template <typename T>
void RoleDeleteSaga::authVersion(T &item, uint64_t value)
{
  if constexpr (ZuIsSame<T, Assignment>{} || ZuIsSame<T, ClientAccess>{})
    item.authVersion = value;
}

template <bool Fwd, bool Release, typename Table>
void RoleDeleteSaga::refs(Table *table, const BytesVec &images, CompleteFn complete)
{
  using T = Table::T;
  // Decode on the destination shard; the immutable image remains saga-owned.
  auto image = &images[iteration()];
  table->run(0, [this, table, image, complete = ZuMv(complete)]() mutable {
    T old;
    if (!SagaImage::load(*image, old) || old.appID != app.id || old.owner ||
	old.version == UINT64_MAX || authVersion(old) == UINT64_MAX) {
      complete(false);
      return;
    }
    IDVec next;
    next.size(old.roleIDs.length());
    bool found = false;
    for (auto id: old.roleIDs) {
      if (id == role.id) found = true;
      else next.push(id);
    }
    if (!found) { complete(false); return; }
    ZuStructKeyT<T, 0> key{ZuStructKey<0>(old)};
    this->template findUpd<0>(table, 0, ZuMv(key), ZuMv(complete),
      [this, old = ZuMv(old), next = ZuMv(next)](
	  ZdbRow<T> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(!Fwd); return; }
	auto &item = row->data();
	constexpr bool changed = Release || !Fwd;
	const auto owner = (Release ? Fwd : !Fwd) ? id() : uint128_t{0};
	if (item.owner != owner || item.version != old.version + changed ||
	    authVersion(item) != authVersion(old) +
	      (changed && (ZuIsSame<T, Assignment>{} || ZuIsSame<T, ClientAccess>{})) ||
	    item.updated != (changed ? updated : old.updated) ||
	    item.roleIDs != (changed ? next : old.roleIDs)) {
	  complete(!Fwd);
	  return;
	}
	if constexpr (Release) {
	  item.owner = Fwd ? uint128_t{0} : id();
	} else {
	  item.roleIDs = Fwd ? ZuMv(next) : ZuMv(old.roleIDs);
	  item.version = old.version + Fwd;
	  authVersion(item, authVersion(old) + Fwd);
	  item.updated = Fwd ? updated : old.updated;
	  item.owner = Fwd ? id() : uint128_t{0};
	}
	complete(row->commit());
      });
  });
}

template <bool Fwd> void RoleDeleteSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void RoleDeleteSaga::updateApp(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->apps, 0, ZuFwdTuple(app.id), ZuMv(complete),
      [this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	if (!row || app.owner || app.version == UINT64_MAX ||
	    app.authVersion == UINT64_MAX || role.appID != app.id ||
	    row->data().owner != (Fwd ? uint128_t{0} : id()) ||
	    row->data().version != app.version ||
	    row->data().authVersion != app.authVersion ||
	    row->data().state != app.state || row->data().updated != app.updated) {
	  complete(!Fwd);
	  return;
	}
	row->data().owner = Fwd ? id() : uint128_t{0};
	complete(row->commit());
      });
  });
}

template <bool Fwd> void RoleDeleteSaga::updateRole(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->roles, 0, ZuFwdTuple(app.id, role.id),
      ZuMv(complete), [this](ZdbRow<Role> *row, CompleteFn &&complete) mutable {
	if (!row || role.owner || role.tombstone || role.version == UINT64_MAX ||
	    row->data().owner != (Fwd ? uint128_t{0} : id()) ||
	    row->data().version != role.version + !Fwd ||
	    row->data().tombstone != !Fwd) {
	  complete(!Fwd);
	  return;
	}
	auto &item = row->data();
	item.actions = Fwd ? ActionBitmap{} : role.actions;
	item.state = Fwd ? State::Revoked : role.state;
	item.tombstone = Fwd;
	item.version = role.version + Fwd;
	item.updated = Fwd ? updated : role.updated;
	item.owner = Fwd ? id() : uint128_t{0};
	complete(row->commit());
      });
  });
}

template <bool Fwd> void RoleDeleteSaga::changeAssignment(CompleteFn complete)
{
  refs<Fwd, false>(db()->assignments, members, ZuMv(complete));
}

template <bool Fwd> void RoleDeleteSaga::changeClientAccess(CompleteFn complete)
{
  refs<Fwd, false>(db()->clientAccess, clients, ZuMv(complete));
}

template <bool Fwd> void RoleDeleteSaga::changeAdminAccess(CompleteFn complete)
{
  refs<Fwd, false>(db()->adminAccess, admins, ZuMv(complete));
}

template <bool Fwd> void RoleDeleteSaga::deleteRoleMap(CompleteFn complete)
{
  auto image = &maps[iteration()];
  db()->shardRun(0, [this, image, complete = ZuMv(complete)]() mutable {
    RoleMap old;
    if (!SagaImage::load(*image, old) || old.appID != app.id ||
	old.roleID != role.id || old.owner) {
      complete(false);
      return;
    }
    if constexpr (Fwd) {
      ZuStructKeyT<RoleMap, 0> key{ZuStructKey<0>(old)};
      this->template findDel<0>(db()->roleMaps, 0, ZuMv(key), ZuMv(complete),
	[old = ZuMv(old)](ZdbRow<RoleMap> *row, CompleteFn &&complete) mutable {
	  if (!row || row->data().owner || row->data().version != old.version ||
	      row->data().roleID != old.roleID) {
	    complete(false);
	    return;
	  }
	  complete(row->commit());
	});
    } else {
      ZdbRowRef<RoleMap> row = new ZdbRow<RoleMap>{db()->roleMaps, ZdbShard{0}};
      insert(db()->roleMaps, ZuMv(row), ZuMv(complete),
	[old = ZuMv(old)](ZdbRow<RoleMap> *row, CompleteFn &&complete) mutable {
	  if (!row) { complete(false); return; }
	  new (row->ptr()) RoleMap{ZuMv(old)};
	  complete(row->commit());
	});
    }
  });
}

template <bool Fwd> void RoleDeleteSaga::releaseAssignment(CompleteFn complete)
{
  refs<Fwd, true>(db()->assignments, members, ZuMv(complete));
}

template <bool Fwd> void RoleDeleteSaga::releaseClientAccess(CompleteFn complete)
{
  refs<Fwd, true>(db()->clientAccess, clients, ZuMv(complete));
}

template <bool Fwd> void RoleDeleteSaga::releaseAdminAccess(CompleteFn complete)
{
  refs<Fwd, true>(db()->adminAccess, admins, ZuMv(complete));
}

template <bool Fwd> void RoleDeleteSaga::releaseRole(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->roles, 0, ZuFwdTuple(app.id, role.id),
      ZuMv(complete), [this](ZdbRow<Role> *row, CompleteFn &&complete) mutable {
	if (!row || row->data().owner != (Fwd ? id() : uint128_t{0}) ||
	    row->data().version != role.version + 1 || !row->data().tombstone) {
	  complete(!Fwd);
	  return;
	}
	row->data().owner = Fwd ? uint128_t{0} : id();
	complete(row->commit());
      });
  });
}

template <bool Fwd> void RoleDeleteSaga::releaseApp(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->apps, 0, ZuFwdTuple(app.id), ZuMv(complete),
      [this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	if (!row || row->data().owner != (Fwd ? id() : uint128_t{0}) ||
	    row->data().version != app.version + !Fwd ||
	    row->data().authVersion != app.authVersion + !Fwd) {
	  complete(!Fwd);
	  return;
	}
	row->data().version = app.version + Fwd;
	row->data().authVersion = app.authVersion + Fwd;
	row->data().updated = Fwd ? updated : app.updated;
	row->data().owner = Fwd ? uint128_t{0} : id();
	complete(row->commit());
      });
  });
}

void RoleDeleteSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

constexpr ZdbSagaPhase RoleDeleteSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(updateApp)),
  ZdbSagaPhase(zum.role, Update, ZdbSagaBoth(updateRole)),
  ZdbSagaRepeatPhase(zum.assignment, Update, saga.members.length(),
    ZdbSagaBoth(changeAssignment)),
  ZdbSagaRepeatPhase(zum.client_access, Update, saga.clients.length(),
    ZdbSagaBoth(changeClientAccess)),
  ZdbSagaRepeatPhase(zum.admin_access, Update, saga.admins.length(),
    ZdbSagaBoth(changeAdminAccess)),
  ZdbSagaRepeatPhase(zum.role_map, Delete, saga.maps.length(), ZdbSagaBoth(deleteRoleMap)),
  ZdbSagaRepeatPhase(zum.assignment, Update, saga.members.length(),
    ZdbSagaBoth(releaseAssignment)),
  ZdbSagaRepeatPhase(zum.client_access, Update, saga.clients.length(),
    ZdbSagaBoth(releaseClientAccess)),
  ZdbSagaRepeatPhase(zum.admin_access, Update, saga.admins.length(),
    ZdbSagaBoth(releaseAdminAccess)),
  ZdbSagaPhase(zum.role, Update, ZdbSagaBoth(releaseRole)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(releaseApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &RoleDeleteSaga::def() { return define<roleDelete>(); }

} // namespace Zum
