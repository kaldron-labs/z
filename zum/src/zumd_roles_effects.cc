//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_role_add.hh"
#include "saga/zumd_role_edit.hh"
#include "saga/zumd_action_edit.hh"
#include "saga/zumd_app_action_add.hh"
#include "saga/zumd_assignment_change.hh"
#include <zof/zumd_db.hh>
#include "zumd_action_tbl.hh"
#include "zumd_app_tbl.hh"
#include "zumd_assignment_tbl.hh"
#include "zumd_role_tbl.hh"
#include "zumd_user_tbl.hh"
#include <zof/zumd_saga_admin_ops.hh>
#include "zumd_app_effects.hh"
#include "zumd_saga_request.hh"
#include "zumd_tables.hh"

namespace Zum {

void registerRole(DB *db)
{
  db->roles = db->initTable<Role>("zum.role");
}

void registerAction(DB *db)
{
  db->actions = db->initTable<Action>("zum.action");
}

bool RoleAddSaga::unchanged() const
{ return false; }

template <bool Fwd> void RoleAddSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void RoleAddSaga::lockApp(CompleteFn complete)
{
  appEditStart<Fwd>(this, ZuMv(complete));
}

template <bool Fwd> void RoleAddSaga::insertRole(CompleteFn complete)
{
  recordPut<Fwd, true>(this, db()->roles, ZuMv(complete));
}

template <bool Fwd> void RoleAddSaga::releaseRole(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->roles, ZuMv(complete));
}

template <bool Fwd> void RoleAddSaga::publishApp(CompleteFn complete)
{
  appEditPublish<Fwd>(this, app, updated, unchanged(), true, ZuMv(complete));
}

void RoleAddSaga::finish(CompleteFn complete)
{
  StringVec ids;
  ids.push(String{} << values.id);
  requestComplete(this, request, ZuMv(ids), updated, ZuMv(complete));
}

unsigned RoleAddSaga::appError(const App &item) const
{
  return appVersionError(app, item);
}

Role RoleAddSaga::result() const
{
  return Role{.appID = values.appID, .id = values.id, .name = values.name,
    .label = values.label, .state = State::Active, .origin = Origin::Custom,
    .version = 1, .created = updated, .updated = updated};
}

void RoleAddSaga::validate(Zdb_::SagaCompleteFn complete)
{
  setError(catalogAddError(*this));
  if (error) { complete(false); return; }
  // The app is owned by this saga until publication. Names, including
  // tombstones, remain reserved throughout that interval.
  auto roles = db()->roles;
  roles->run(0, [this, roles, complete = ZuMv(complete)]() mutable {
    roles->template find<1>(0, ZuFwdTuple(values.appID, values.name),
	[this, complete = ZuMv(complete)](ZdbRowRef<Role> row) mutable {
      // A recovered insert can have reached the later release step before
      // restart, leaving this saga's row with no owner. The saved insert UN
      // still determines whether to replay the insert or skip its effect.
      if (row && !(row->data().id == values.id &&
	  (row->data().owner == id() || !row->data().owner) &&
	  row->data().version == 1)) {
	setError(409); complete(false); return;
      }
      complete(true);
    });
  });
}

constexpr ZdbSagaPhase RoleAddSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.role, Insert, ZdbSagaBoth(insertRole)),
  ZdbSagaPhase(zum.role, Update, ZdbSagaBoth(releaseRole)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &RoleAddSaga::def() { return define<roleAdd>(); }

bool RoleEditSaga::unchanged() const
{ return kind == Status && state == before.state; }

template <bool Fwd> void RoleEditSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void RoleEditSaga::lockApp(CompleteFn complete)
{
  appEditStart<Fwd>(this, ZuMv(complete));
}

template <bool Fwd> void RoleEditSaga::updateRole(CompleteFn complete)
{
  if constexpr (!Fwd)
    if (unchanged()) { skip(ZuMv(complete)); return; }
  auto apply = [this, complete = ZuMv(complete)](bool ok) mutable {
      if (!ok) { complete(false); return; }
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      db()->roles->template find<0>(0, ZuFwdTuple(app.id, before.id),
	[this, complete = ZuMv(complete)](ZdbRowRef<Role> row) mutable {
	  if (!row) { setError(404); complete(!Fwd); return; }
	  if (unchanged()) {
	    setError(roleError(row->data()));
	    if (error) complete(false);
	    else skip(ZuMv(complete));
	    return;
	  }
	  update(db()->roles, ZuMv(row), ZuMv(complete),
	    [this](ZdbRow<Role> *row, CompleteFn &&complete) mutable {
	      if constexpr (Fwd) {
		if (auto code = roleError(row->data())) {
		  setError(code); complete(false); return;
		}
		switch (kind) {
		  case Label: row->data().label = label; break;
		  case Status: row->data().state = state; break;
		  default: row->data().actions = actions; break;
		}
		row->data().version = before.version + 1;
		row->data().updated = updated;
		row->data().owner = id();
	      } else row->data() = before;
	      complete(row->commit());
	    });
	});
    });
  };
  if constexpr (Fwd) validate(0, ZuMv(apply));
  else apply(true);
}

template <bool Fwd> void RoleEditSaga::releaseRole(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->roles, ZuMv(complete));
}

template <bool Fwd> void RoleEditSaga::publishApp(CompleteFn complete)
{
  appEditPublish<Fwd>(this, app, updated, unchanged(), kind != Label, ZuMv(complete));
}

void RoleEditSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned RoleEditSaga::appError(const App &item) const
{
  if (kind < Actions || kind > Status ||
      (kind == Status && (state < 0 || state >= State::N))) return 400;
  return !app.version || item.state != State::Active || item.owner || app.owner ||
    item.updated != app.updated || item.version != app.version ||
    item.authVersion != app.authVersion || item.nextActionID != app.nextActionID ||
    (!unchanged() && (app.version == UINT64_MAX ||
      (kind != Label && app.authVersion == UINT64_MAX))) ? 409 : 0;
}

unsigned RoleEditSaga::roleError(const Role &item) const
{
  String etag{"\"v"};
  etag << item.version << '"';
  if (ifMatch != etag || item.version != before.version) return 412;
  return !before.version || before.appID != app.id || before.owner || item.owner ||
    item.tombstone || (kind == Status && item.state == State::Revoked) ||
    (!unchanged() && before.version == UINT64_MAX) ? 409 : 0;
}

void RoleEditSaga::validate(unsigned offset, Zdb_::SagaCompleteFn complete)
{
  if (kind != Actions) { complete(true); return; }
  if (!offset) {
    actions.length(app.nextActionID);
    actions.zero();
  }
  if (offset == actionIDs.length()) { complete(true); return; }
  auto id = actionIDs[offset];
  if (id >= app.nextActionID) { complete(false); return; }
  for (unsigned i = 0; i < offset; ++i)
    if (actionIDs[i] == id) { complete(false); return; }
  db()->actions->run(0, [this, offset, id, complete = ZuMv(complete)]() mutable {
    db()->actions->template find<0>(0, ZuFwdTuple(app.id, id),
      [this, offset, id, complete = ZuMv(complete)](ZdbRowRef<Action> row) mutable {
	if (!row || row->data().state != State::Active ||
	    row->data().tombstone || row->data().owner) {
	  complete(false); return;
	}
	actions.set(id);
	validate(offset + 1, ZuMv(complete));
      });
  });
}

constexpr ZdbSagaPhase RoleEditSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.role, Update, ZdbSagaBoth(updateRole)),
  ZdbSagaPhase(zum.role, Update, ZdbSagaBoth(releaseRole)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &RoleEditSaga::def() { return define<roleEdit>(); }

bool ActionEditSaga::unchanged() const
{ return state == before.state; }

template <bool Fwd> void ActionEditSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void ActionEditSaga::lockApp(CompleteFn complete)
{
  appEditStart<Fwd>(this, ZuMv(complete));
}

template <bool Fwd> void ActionEditSaga::updateAction(CompleteFn complete)
{
  if constexpr (!Fwd)
    if (unchanged()) { skip(ZuMv(complete)); return; }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    db()->actions->template find<0>(0, ZuFwdTuple(app.id, before.id),
      [this, complete = ZuMv(complete)](ZdbRowRef<Action> row) mutable {
	if (!row) { setError(404); complete(!Fwd); return; }
	if (unchanged()) {
	  setError(actionError(row->data()));
	  if (error) complete(false);
	  else skip(ZuMv(complete));
	  return;
	}
	update(db()->actions, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<Action> *row, CompleteFn &&complete) mutable {
	    if constexpr (Fwd) {
	      if (auto code = actionError(row->data())) {
		setError(code); complete(false); return;
	      }
	      row->data().state = state;
	      row->data().version = before.version + 1;
	      row->data().updated = updated;
	      row->data().owner = id();
	    } else row->data() = before;
	    complete(row->commit());
	  });
      });
  });
}

template <bool Fwd> void ActionEditSaga::releaseAction(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->actions, ZuMv(complete));
}

template <bool Fwd> void ActionEditSaga::publishApp(CompleteFn complete)
{
  appEditPublish<Fwd>(this, app, updated, unchanged(), true, ZuMv(complete));
}

void ActionEditSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned ActionEditSaga::appError(const App &item) const
{
  if (state < 0 || state >= State::N) return 400;
  return !app.version || item.state != State::Active || item.owner || app.owner ||
    item.version != app.version || item.authVersion != app.authVersion ||
    item.updated != app.updated || (!unchanged() &&
      (app.version == UINT64_MAX || app.authVersion == UINT64_MAX)) ? 409 : 0;
}

unsigned ActionEditSaga::actionError(const Action &item) const
{
  String etag{"\"v"};
  etag << item.version << '"';
  if (ifMatch != etag || item.version != before.version) return 412;
  return !before.version || before.appID != app.id || before.owner || item.owner ||
    item.tombstone || item.state == State::Revoked ||
    (!unchanged() && before.version == UINT64_MAX) ? 409 : 0;
}

constexpr ZdbSagaPhase ActionEditSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.action, Update, ZdbSagaBoth(updateAction)),
  ZdbSagaPhase(zum.action, Update, ZdbSagaBoth(releaseAction)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &ActionEditSaga::def() { return define<actionEdit>(); }

template <bool Fwd> void AppActionAddSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void AppActionAddSaga::updateApp(CompleteFn complete)
{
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

template <bool Fwd> void AppActionAddSaga::insertAction(CompleteFn complete)
{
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

template <bool Fwd> void AppActionAddSaga::updateAction(CompleteFn complete)
{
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

template <bool Fwd> void AppActionAddSaga::releaseApp(CompleteFn complete)
{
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

void AppActionAddSaga::finish(CompleteFn complete)
{
  StringVec ids;
  ids.push(String{} << actionID);
  requestComplete(this, request, ZuMv(ids), created, ZuMv(complete));
}

constexpr ZdbSagaPhase AppActionAddSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(updateApp)),
  ZdbSagaPhase(zum.action, Insert, ZdbSagaBoth(insertAction)),
  ZdbSagaPhase(zum.action, Update, ZdbSagaBoth(updateAction)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(releaseApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &AppActionAddSaga::def() { return define<appActionAdd>(); }

bool AssignmentChangeSaga::unchanged() const
{ return oldRoles == newRoles && oldState == newState; }

template <bool Fwd> void AssignmentChangeSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void AssignmentChangeSaga::updateApp(CompleteFn complete)
{
  if constexpr (!Fwd)
    if (unchanged()) { this->skip(ZuMv(complete)); return; }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    db()->apps->template find<0>(0, ZuFwdTuple(appID),
      [this, complete = ZuMv(complete)](ZdbRowRef<App> row) mutable {
	if (!row) { setError(409); complete(!Fwd); return; }
	if (unchanged()) {
	  if (appValid(row->data(), Fwd)) this->skip(ZuMv(complete));
	  else { setError(409); complete(false); }
	  return;
	}
	this->update(db()->apps, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	    if (!appValid(row->data(), Fwd)) {
	      setError(409);
	      complete(!Fwd);
	      return;
	    }
	    row->data().owner = Fwd ? this->id() : uint128_t{0};
	    complete(row->commit());
	  });
      });
  });
}

template <bool Fwd> void AssignmentChangeSaga::updateAssignment(CompleteFn complete)
{
  if constexpr (!Fwd)
    if (unchanged()) { this->skip(ZuMv(complete)); return; }
  auto apply = [this, complete = ZuMv(complete)](bool ok) mutable {
      if (!ok) { complete(false); return; }
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      db()->assignments->template find<0>(0, ZuFwdTuple(appID, userID),
	[this, complete = ZuMv(complete)](ZdbRowRef<Assignment> row) mutable {
	  if (!row) { setError(404); complete(!Fwd); return; }
	  if (unchanged()) {
	    setError(memberError(row->data(), Fwd));
	    if (error) complete(false);
	    else this->skip(ZuMv(complete));
	    return;
	  }
	  this->update(db()->assignments, ZuMv(row), ZuMv(complete),
	    [this](ZdbRow<Assignment> *row, CompleteFn &&complete) mutable {
	      if (auto code = memberError(row->data(), Fwd)) {
		setError(code);
		complete(!Fwd);
		return;
	      }
	      auto &item = row->data();
	      item.roleIDs = Fwd ? newRoles : oldRoles;
	      item.state = Fwd ? newState : oldState;
	      item.version = version + Fwd;
	      item.authVersion = authVersion + Fwd;
	      item.updated = Fwd ? updated : oldUpdated;
	      item.owner = Fwd ? this->id() : uint128_t{0};
	      complete(row->commit());
	    });
	});
    });
  };
  if constexpr (Fwd) validate(ZuMv(apply));
  else apply(true);
}

template <bool Fwd> void AssignmentChangeSaga::releaseAssignment(CompleteFn complete)
{
  if (unchanged()) { this->skip(ZuMv(complete)); return; }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->assignments, 0, ZuFwdTuple(appID, userID),
      ZuMv(complete), [this](ZdbRow<Assignment> *row, CompleteFn &&complete) mutable {
	if (!row || row->data().owner !=
	      (Fwd ? this->id() : uint128_t{0}) ||
	    row->data().version != version + 1 ||
	    row->data().authVersion != authVersion + 1 ||
	    row->data().state != newState || row->data().roleIDs != newRoles) {
	  complete(!Fwd);
	  return;
	}
	row->data().owner = Fwd ? uint128_t{0} : this->id();
	complete(row->commit());
      });
  });
}

template <bool Fwd> void AssignmentChangeSaga::releaseApp(CompleteFn complete)
{
  if (unchanged()) { this->skip(ZuMv(complete)); return; }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->apps, 0, ZuFwdTuple(appID), ZuMv(complete),
      [this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	if (!row || row->data().owner != (Fwd ? this->id() : uint128_t{0}) ||
	    row->data().state != State::Active ||
	    row->data().version != appVersion + !Fwd ||
	    row->data().authVersion != appAuthVersion + !Fwd ||
	    row->data().updated != (Fwd ? appUpdated : updated)) {
	  complete(false);
	  return;
	}
	row->data().version = appVersion + Fwd;
	row->data().authVersion = appAuthVersion + Fwd;
	row->data().updated = Fwd ? updated : appUpdated;
	row->data().owner = Fwd ? uint128_t{0} : this->id();
	complete(row->commit());
      });
  });
}

void AssignmentChangeSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

bool AssignmentChangeSaga::appValid(const App &item, bool fwd) const
{
  return item.state == State::Active && item.version == appVersion &&
    item.authVersion == appAuthVersion && item.updated == appUpdated &&
    item.owner == (fwd ? uint128_t{0} : this->id()) &&
    appVersion != UINT64_MAX && appAuthVersion != UINT64_MAX;
}

unsigned AssignmentChangeSaga::memberError(const Assignment &item, bool fwd) const
{
  if (fwd) {
    if (ifMatch) {
      String etag{"\"v"};
      etag << item.version << '"';
      if (ifMatch != etag) return 412;
    }
    if (item.version != version) return 412;
    if (item.state == State::Revoked) return 409;
  }
  return version == UINT64_MAX || authVersion == UINT64_MAX ||
    item.owner != (fwd ? uint128_t{0} : this->id()) ||
    item.version != version + !fwd ||
    item.authVersion != authVersion + !fwd ||
    item.updated != (fwd ? oldUpdated : updated) ||
    item.state != (fwd ? oldState : newState) ||
    item.roleIDs != (fwd ? oldRoles : newRoles) ? 409 : 0;
}

void AssignmentChangeSaga::validate(Zdb_::SagaCompleteFn complete)
{
  db()->users->run(0, [this, complete = ZuMv(complete)]() mutable {
    db()->users->template find<0>(0, ZuFwdTuple(userID),
      [this, complete = ZuMv(complete)](ZdbRowRef<User> row) mutable {
	if (!row || row->data().source != UserSource::Local || row->data().owner) {
	  setError(409);
	  complete(false);
	  return;
	}
	if (!assignRoles) { complete(true); return; }
	roles(0, [this, complete = ZuMv(complete)](bool ok) mutable {
	  if (!ok) {
	    setError(400);
	    complete(false);
	    return;
	  }
	  complete(true);
	});
      });
  });
}

void AssignmentChangeSaga::roles(unsigned offset, Zdb_::SagaCompleteFn complete)
{
  if (offset == newRoles.length()) { complete(true); return; }
  auto id = newRoles[offset];
  if (!id) { complete(false); return; }
  for (unsigned i = 0; i < offset; ++i)
    if (newRoles[i] == id) { complete(false); return; }
  db()->roles->run(0, [this, offset, id, complete = ZuMv(complete)]() mutable {
    db()->roles->template find<0>(0, ZuFwdTuple(appID, id),
      [this, offset, complete = ZuMv(complete)](ZdbRowRef<Role> row) mutable {
	if (!row || row->data().state != State::Active ||
	    row->data().tombstone || row->data().owner) {
	  complete(false);
	  return;
	}
	roles(offset + 1, ZuMv(complete));
      });
  });
}

constexpr ZdbSagaPhase AssignmentChangeSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(updateApp)),
  ZdbSagaPhase(zum.assignment, Update, ZdbSagaBoth(updateAssignment)),
  ZdbSagaPhase(zum.assignment, Update, ZdbSagaBoth(releaseAssignment)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(releaseApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &AssignmentChangeSaga::def() { return define<assignmentChange>(); }

} // namespace Zum
