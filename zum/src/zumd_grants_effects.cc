//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_grant_cleanup.hh"
#include "saga/zumd_refresh_cleanup.hh"
#include "saga/zumd_code_family.hh"
#include <zof/zumd_db.hh>
#include <zof/zumd_oauth.hh>
#include "zumd_app_tbl.hh"
#include "zumd_grant_tbl.hh"
#include "zumd_refresh_tbl.hh"
#include "zumd_user_tbl.hh"
#include <zof/zumd_saga_grant_delete.hh>
#include <zof/ZtlsSec.hh>
#include <zof/ZmHeap.hh>
#include "zumd_saga_request.hh"
#include "zumd_tables.hh"

namespace Zum {

void registerGrant(DB *db)
{
  db->grants = db->initTable<Grant>("zum.grant");
}

void registerRefresh(DB *db)
{
  db->refresh = db->initTable<Refresh>("zum.refresh");
}

void deleteConsumedGrant(ZdbAnySaga *saga, Bytes id, SagaFn complete)
{
  auto table = static_cast<DB *>(saga->db())->grants;
  table->run(0, [saga, table, id = ZuMv(id), complete = ZuMv(complete)]() mutable {
    saga->findDel<0>(table, 0, ZuFwdTuple(ZuMv(id)), ZuMv(complete),
      [saga](ZdbRow<Grant> *row, SagaFn &&complete) mutable {
	if (!row || row->data().owner != saga->id() ||
	    row->data().state != State::Consumed) { complete(false); return; }
	complete(row->commit());
      });
  });
}

template <bool Fwd> void GrantCleanupSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void GrantCleanupSaga::deleteGrant(CompleteFn complete)
{
  if constexpr (!Fwd) { complete(true); return; }
  const auto &before = grants[iteration()];
  if (before.owner || before.state == State::Pending ||
      before.expires > updated || updated <= 0) {
    setError(400); complete(false); return;
  }
  auto table = db()->grants;
  table->run(0, [this, table, before, complete = ZuMv(complete)]() mutable {
    this->template findDel<0>(table, 0, ZuFwdTuple(before.id),
      ZuMv(complete), [this, before = ZuMv(before)](
	  ZdbRow<Grant> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(true); return; }
	const auto &item = row->data();
	if (item.owner != before.owner || item.expires != before.expires ||
	    item.state != before.state || item.digest != before.digest) {
	  setError(409); complete(false); return;
	}
	complete(row->commit());
      });
  });
}

void GrantCleanupSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

constexpr ZdbSagaPhase GrantCleanupSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaRepeatPhase(zum.grant, Delete, saga.grants.length(), ZdbSagaBoth(deleteGrant)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &GrantCleanupSaga::def() { return define<grantCleanup>(); }

template <bool Fwd> void RefreshCleanupSaga::deleteRefresh(CompleteFn complete)
{
  if constexpr (!Fwd) { complete(true); return; }
  const auto &before = refreshes[iteration()];
  if (before.owner || updated <= 0 || before.expires > updated) {
    error = 400; complete(false); return;
  }
  auto table = db()->refresh;
  table->run(0, [this, table, before, complete = ZuMv(complete)]() mutable {
    this->template findDel<0>(table, 0, ZuFwdTuple(before.id),
      ZuMv(complete), [this, before = ZuMv(before)](
	  ZdbRow<Refresh> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(true); return; }
	const auto &item = row->data();
	if (item.owner != before.owner || item.version != before.version ||
	    item.expires != before.expires || item.state != before.state) {
	  error = 409; complete(false); return;
	}
	complete(row->commit());
      });
  });
}

void RefreshCleanupSaga::finish(CompleteFn complete)
{ complete(true); }

constexpr ZdbSagaPhase RefreshCleanupSaga::phases[] = {
  ZdbSagaRepeatPhase(zum.refresh, Delete, saga.refreshes.length(), ZdbSagaBoth(deleteRefresh)),
  ZdbSagaPhase(zum.refresh, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &RefreshCleanupSaga::def() { return define<refreshCleanup>(); }

template <bool Fwd> void CodeFamilySaga::updateGrant(CompleteFn complete)
{
  db()->shardRun(0, [
    this, complete = ZuMv(complete)
  ]() mutable {
    this->template findUpd<0>(db()->grants, 0, ZuFwdTuple(codeID),
      ZuMv(complete), [this](ZdbRow<Grant> *row, CompleteFn &&complete) mutable {
      if (!row) { complete(false); return; }
      auto &code = row->data();
      if constexpr (Fwd) {
      if (beforeGrant.id != codeID || beforeGrant.state != State::Active ||
	  beforeGrant.owner || code.kind != GrantKind::Code ||
	  !Ztls::ctEqual(code.digest, codeDigest) || code.issuer != issuer ||
	  code.userID != userID || code.clientID != clientID ||
	  code.credentialID != credentialID || code.audience != audience ||
	  code.scope != beforeGrant.scope ||
	  code.requestedRoleIDs != beforeGrant.requestedRoleIDs ||
	  code.actions != beforeGrant.actions || code.nonce != nonce ||
	  code.appID != appID ||
	  code.authorityProviderID != authorityProviderID ||
	  code.policyVersion != policyVersion ||
	  code.evidenceVersion != evidenceVersion ||
	  code.authoritySource != authoritySource || code.roleIDs != roleIDs ||
	  code.userVersion != userVersion || code.expires <= created ||
	  code.state != State::Active || code.owner) {
	complete(false);
	return;
      }
      }
      code.state = Fwd ? State::Consumed : beforeGrant.state;
      code.owner = Fwd ? id() : beforeGrant.owner;
      complete(row->commit());
    });
  });
}

template <bool Fwd> void CodeFamilySaga::insertRefresh(CompleteFn complete)
{
  db()->shardRun(0, [
    this, complete = ZuMv(complete)
  ]() mutable {
    if constexpr (Fwd) {
      db()->refresh->template find<0>(0, ZuFwdTuple(familyID), [
	this, complete = ZuMv(complete)
      ](ZdbRowRef<Refresh> existing) mutable {
      ZdbRowRef<Refresh> row =
	new ZdbRow<Refresh>{db()->refresh, ZdbShard{0}};
      insert(db()->refresh, ZuMv(row), ZuMv(complete),
	[this, duplicate = bool(existing)](
	    ZdbRow<Refresh> *row, CompleteFn &&complete) mutable {
	new (row->ptr()) Refresh{
	  .id = familyID,
	  .owner = id(),
	  .authVersion = authVersion,
	  .userVersion = userVersion,
	  .clientVersion = clientVersion,
	  .assignmentVersion = assignmentVersion,
	  .policyVersion = policyVersion,
	  .evidenceVersion = evidenceVersion,
	  .appID = appID,
	  .userID = userID,
	  .created = created,
	  .expires = expires,
	  .state = State::Pending,
	  .issuer = issuer,
	  .clientID = clientID,
	  .audience = audience,
	  .authoritySource = authoritySource,
	  .authTime = authTime,
	  .requestedRoleIDs = requestedRoleIDs,
	  .roleIDs = roleIDs,
	  .actions = actions,
	  .credentialID = credentialID,
	  .digest = digest,
	  .scope = scope,
	  .nonce = nonce,
	  .authorityProviderID = authorityProviderID,
	  .updated = created
	};
	if (duplicate) { complete(false); return; }
	complete(row->commit());
      });
      });
    } else {
      this->template findDel<0>(db()->refresh, 0, ZuFwdTuple(familyID),
	ZuMv(complete), [](ZdbRow<Refresh> *row, CompleteFn &&complete) mutable {
	complete(!row || row->commit());
      });
    }
  });
}

template <bool Fwd> void CodeFamilySaga::updateRefresh(CompleteFn complete)
{
  db()->shardRun(0, [
    this, complete = ZuMv(complete)
  ]() mutable {
    db()->apps->template find<0>(0, ZuFwdTuple(appID), [
      this, complete = ZuMv(complete)
    ](ZdbRowRef<App> app) mutable {
      if constexpr (Fwd)
	if (!appID || !app || app->data().state != State::Active ||
	    app->data().owner || app->data().authVersion != authVersion) {
	  complete(false);
	  return;
	}
      db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
	db()->users->template find<0>(0, ZuFwdTuple(userID), [
	  this, complete = ZuMv(complete)
	](ZdbRowRef<User> user) mutable {
	  if constexpr (Fwd)
	    if (!user || user->data().state != State::Active ||
		user->data().authVersion != userVersion) {
	      complete(false);
	      return;
	    }
	  db()->shardRun(0, [
	    this, complete = ZuMv(complete)
	  ]() mutable {
	    this->template findUpd<0>(db()->refresh, 0, ZuFwdTuple(familyID),
	      ZuMv(complete), [this](
		ZdbRow<Refresh> *row, CompleteFn &&complete) mutable {
	      if (!row) { complete(false); return; }
	      auto &family = row->data();
	      if (Fwd && (family.owner != id() || family.state != State::Pending)) {
		complete(false); return;
	      }
	      family.state = Fwd ? State::Active : State::Pending;
	      complete(row->commit());
	    });
	  });
	});
      });
    });
  });
}

template <bool Fwd> void CodeFamilySaga::releaseRefresh(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->refresh, 0, ZuFwdTuple(familyID),
      ZuMv(complete), [this](
	ZdbRow<Refresh> *row, CompleteFn &&complete) mutable {
      if (!row) { complete(false); return; }
      if constexpr (Fwd) {
	if (row->data().state != State::Active || row->data().owner != id()) {
	  complete(false); return;
	}
      }
      row->data().owner = Fwd ? uint128_t{0} : id();
      complete(row->commit());
    });
  });
}

void CodeFamilySaga::finish(CompleteFn complete)
{
  deleteConsumedGrant(this, codeID, ZuMv(complete));
}

bool codeFamilyPrepare(
    Ztls::Random &rng, const Grant &code, ZuBSpan codeDigest,
    String scope, IDVec requestedRoleIDs, ActionBitmap actions, uint64_t authVersion,
    int64_t now, int64_t expires, CodeFamilyArgs &family, String &refreshToken)
{
  OpaqueToken refresh;
  if (!opaqueIssue(rng, refresh)) return false;
  CodeFamilyArgs next;
  next.codeID = code.id;
  next.codeDigest = codeDigest;
  next.familyID = ZuMv(refresh.id);
  next.issuer = code.issuer;
  next.appID = code.appID;
  next.authorityProviderID = code.authorityProviderID;
  next.userID = code.userID;
  next.clientID = code.clientID;
  next.credentialID = code.credentialID;
  next.audience = code.audience;
  next.scope = ZuMv(scope);
  next.nonce = code.nonce;
  next.requestedRoleIDs = ZuMv(requestedRoleIDs);
  next.roleIDs = code.roleIDs;
  next.actions = ZuMv(actions);
  next.digest = ZuMv(refresh.digest);
  next.authVersion = authVersion;
  next.userVersion = code.userVersion;
  next.clientVersion = code.clientVersion;
  next.assignmentVersion = code.assignmentVersion;
  next.policyVersion = code.policyVersion;
  next.evidenceVersion = code.evidenceVersion;
  next.authoritySource = code.authoritySource;
  next.authTime = code.authTime;
  next.created = now;
  next.expires = expires;
  next.beforeGrant = code;
  family = ZuMv(next);
  refreshToken = ZuMv(refresh.token);
  return true;
}

constexpr ZdbSagaPhase CodeFamilySaga::phases[] = {
  ZdbSagaPhase(zum.grant, Update, ZdbSagaBoth(updateGrant)),
  ZdbSagaPhase(zum.refresh, Insert, ZdbSagaBoth(insertRefresh)),
  ZdbSagaPhase(zum.refresh, Update, ZdbSagaBoth(updateRefresh)),
  ZdbSagaPhase(zum.refresh, Update, ZdbSagaBoth(releaseRefresh)),
  ZdbSagaPhase(zum.grant, Delete, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &CodeFamilySaga::def() { return define<codeFamily>(); }

} // namespace Zum
