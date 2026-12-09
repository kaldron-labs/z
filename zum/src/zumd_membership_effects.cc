//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_assignment_add.hh"
#include "saga/zumd_user_edit.hh"
#include "saga/zumd_app_change.hh"
#include <zof/zumd_db.hh>
#include "zumd_app_tbl.hh"
#include "zumd_assignment_tbl.hh"
#include "zumd_user_tbl.hh"
#include <zof/zumd_saga_admin_ops.hh>
#include "zumd_saga_request.hh"
#include "zumd_tables.hh"

namespace Zum {

void registerApp(DB *db)
{
  db->apps = db->initTable<App>("zum.app");
}

void registerUser(DB *db)
{
  db->users = db->initTable<User>("zum.user");
}

void registerAssignment(DB *db)
{
  db->assignments = db->initTable<Assignment>("zum.assignment");
}

template <bool Fwd>
void appEditPublish(ZdbAnySaga *saga, const App &app, int64_t updated,
    bool unchanged, bool authority, SagaFn complete)
{
  if (unchanged) { saga->skip(ZuMv(complete)); return; }
  auto table = static_cast<DB *>(saga->db())->apps;
  table->run(0, [saga, table, &app, updated, authority, complete = ZuMv(complete)]() mutable {
    saga->findUpd<0>(table, 0, ZuFwdTuple(app.id),
      ZuMv(complete), [saga, &app, updated, authority](
	  ZdbRow<App> *row, SagaFn &&complete) mutable {
	if (!row) { complete(!Fwd); return; }
	row->data().version = app.version + Fwd;
	row->data().authVersion = app.authVersion + (Fwd && authority);
	row->data().updated = Fwd ? updated : app.updated;
	row->data().owner = Fwd ? uint128_t{0} : saga->id();
	complete(row->commit());
      });
  });
}

template void appEditPublish<true>(
  ZdbAnySaga *, const App &, int64_t, bool, bool, SagaFn);
template void appEditPublish<false>(
  ZdbAnySaga *, const App &, int64_t, bool, bool, SagaFn);

template <bool Fwd> void AssignmentAddSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void AssignmentAddSaga::insertAssignment(CompleteFn complete)
{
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

template <bool Fwd> void AssignmentAddSaga::updateAssignment(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->assignments, 0, ZuFwdTuple(appID, userID),
      ZuMv(complete), [this](ZdbRow<Assignment> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(!Fwd); return; }
	row->data().owner = Fwd ? uint128_t{0} : id();
	complete(row->commit());
      });
  });
}

void AssignmentAddSaga::finish(CompleteFn complete)
{
  StringVec ids;
  ids.push(String{} << appID << ':' << userID);
  requestComplete(this, request, ZuMv(ids), created, ZuMv(complete));
}

constexpr ZdbSagaPhase AssignmentAddSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.assignment, Insert, ZdbSagaBoth(insertAssignment)),
  ZdbSagaPhase(zum.assignment, Update, ZdbSagaBoth(updateAssignment)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &AssignmentAddSaga::def() { return define<assignmentAdd>(); }

bool UserEditSaga::unchanged() const
{ return stateOnly && state == before.state; }

template <bool Fwd> void UserEditSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void UserEditSaga::updateUser(CompleteFn complete)
{
  if constexpr (!Fwd)
    if (unchanged()) { this->skip(ZuMv(complete)); return; }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    db()->users->template find<0>(0, ZuFwdTuple(before.id),
      [this, complete = ZuMv(complete)](ZdbRowRef<User> row) mutable {
	if (!row) { setError(404); complete(!Fwd); return; }
	if (unchanged()) {
	  setError(userError(row->data()));
	  if (error) complete(false);
	  else this->skip(ZuMv(complete));
	  return;
	}
	this->update(db()->users, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<User> *row, CompleteFn &&complete) mutable {
	    if constexpr (Fwd) {
	      if (auto code = userError(row->data())) {
		setError(code); complete(false); return;
	      }
	      if (stateOnly) row->data().state = state;
	      else {
		if (fields & 1U) row->data().profile = profile;
		if (fields & 2U) row->data().email = email;
	      }
	      row->data().version = before.version + 1;
	      row->data().authVersion = before.authVersion + stateOnly;
	      row->data().updated = updated;
	      row->data().owner = this->id();
	    } else row->data() = before;
	    complete(row->commit());
	  });
      });
  });
}

template <bool Fwd> void UserEditSaga::releaseUser(CompleteFn complete)
{
  if (unchanged()) { this->skip(ZuMv(complete)); return; }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->users, 0, ZuFwdTuple(before.id),
      ZuMv(complete), [this](ZdbRow<User> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(!Fwd); return; }
	row->data().owner = Fwd ? uint128_t{0} : this->id();
	complete(row->commit());
      });
  });
}

void UserEditSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned UserEditSaga::userError(const User &item) const
{
  if (stateOnly ? state < 0 || state >= State::N : !fields || (fields & ~3U))
    return 400;
  String etag{"\"v"};
  etag << item.version << '"';
  if (ifMatch != etag || item.version != before.version) return 412;
  return !before.version || before.owner || item.owner ||
    item.authVersion != before.authVersion ||
    (stateOnly && (item.source != UserSource::Local ||
      item.state == State::Revoked ||
      (state == State::Active && (item.state == State::Pending || !item.handle)))) ||
    (!unchanged() && (before.version == UINT64_MAX ||
      (stateOnly && before.authVersion == UINT64_MAX))) ? 409 : 0;
}

constexpr ZdbSagaPhase UserEditSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(updateUser)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(releaseUser)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &UserEditSaga::def() { return define<userEdit>(); }

bool AppChangeSaga::unchanged() const
{ return stateOnly && state == before.state; }

template <bool Fwd> void AppChangeSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void AppChangeSaga::updateApp(CompleteFn complete)
{
  if constexpr (!Fwd)
    if (unchanged()) { this->skip(ZuMv(complete)); return; }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    db()->apps->template find<0>(0, ZuFwdTuple(before.id),
      [this, complete = ZuMv(complete)](ZdbRowRef<App> row) mutable {
	if (!row) { setError(404); complete(!Fwd); return; }
	if (unchanged()) {
	  setError(appError(row->data()));
	  if (error) complete(false);
	  else this->skip(ZuMv(complete));
	  return;
	}
	this->update(db()->apps, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	    if constexpr (Fwd) {
	      if (auto code = appError(row->data())) {
		setError(code); complete(false); return;
	      }
	      if (stateOnly) row->data().state = state;
	      else row->data().label = label;
	      row->data().version = before.version + 1;
	      row->data().authVersion = before.authVersion + stateOnly;
	      row->data().updated = updated;
	      row->data().owner = this->id();
	    } else row->data() = before;
	    complete(row->commit());
	  });
      });
  });
}

template <bool Fwd> void AppChangeSaga::releaseApp(CompleteFn complete)
{
  if (unchanged()) { this->skip(ZuMv(complete)); return; }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->apps, 0, ZuFwdTuple(before.id),
      ZuMv(complete), [this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(!Fwd); return; }
	row->data().owner = Fwd ? uint128_t{0} : this->id();
	complete(row->commit());
      });
  });
}

void AppChangeSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned AppChangeSaga::appError(const App &item) const
{
  if (stateOnly && (state < 0 || state >= State::N)) return 400;
  String etag{"\"v"};
  etag << item.version << '"';
  if (ifMatch != etag || item.version != before.version) return 412;
  return !before.version || before.owner || item.owner ||
    item.authVersion != before.authVersion ||
    (stateOnly && item.state == State::Revoked) ||
    (!unchanged() && (before.version == UINT64_MAX ||
      (stateOnly && before.authVersion == UINT64_MAX))) ? 409 : 0;
}

constexpr ZdbSagaPhase AppChangeSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(updateApp)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(releaseApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &AppChangeSaga::def() { return define<appChange>(); }

} // namespace Zum
