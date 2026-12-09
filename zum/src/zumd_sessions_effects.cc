//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_session_cleanup.hh"
#include "saga/zumd_consent_code.hh"
#include "saga/zumd_revoke.hh"
#include <zof/zumd_db.hh>
#include "zumd_app_tbl.hh"
#include "zumd_client_tbl.hh"
#include "zumd_consent_tbl.hh"
#include "zumd_grant_tbl.hh"
#include "zumd_session_tbl.hh"
#include "zumd_user_tbl.hh"
#include <zof/zumd_saga_image.hh>
#include "zumd_saga_request.hh"
#include "zumd_tables.hh"

namespace Zum {

void registerSession(DB *db)
{
  db->sessions = db->initTable<Session>("zum.session");
}

void registerConsent(DB *db)
{
  db->consents = db->initTable<Consent>("zum.consent");
}

template <bool Fwd> void SessionCleanupSaga::deleteSession(CompleteFn complete)
{
  if constexpr (!Fwd) { complete(true); return; }
  const auto &before = sessions[iteration()];
  if (before.owner || updated <= 0 ||
      (before.idleDeadline > updated && before.absoluteDeadline > updated)) {
    error = 400; complete(false); return;
  }
  auto table = db()->sessions;
  table->run(0, [this, table, before, complete = ZuMv(complete)]() mutable {
    this->template findDel<0>(table, 0, ZuFwdTuple(before.digest),
      ZuMv(complete), [this, before = ZuMv(before), updated = this->updated](
	  ZdbRow<Session> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(true); return; }
	const auto &item = row->data();
	if (item.owner != before.owner || item.version != before.version ||
	    item.idleDeadline != before.idleDeadline ||
	    item.absoluteDeadline != before.absoluteDeadline ||
	    (item.idleDeadline > updated && item.absoluteDeadline > updated)) {
	  error = 409; complete(false); return;
	}
	complete(row->commit());
      });
  });
}

void SessionCleanupSaga::finish(CompleteFn complete)
{ complete(true); }

constexpr ZdbSagaPhase SessionCleanupSaga::phases[] = {
  ZdbSagaRepeatPhase(zum.session, Delete, saga.sessions.length(), ZdbSagaBoth(deleteSession)),
  ZdbSagaPhase(zum.session, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &SessionCleanupSaga::def() { return define<sessionCleanup>(); }

ZuStructKeyT<Consent, 0> ConsentCodeSaga::consentKey() const
{
  return {beforeGrant.userID, beforeGrant.clientID,
    beforeGrant.appID};
}

Consent ConsentCodeSaga::result() const
{
  Consent item = beforeConsent;
  if (!beforeConsent.version) {
    item.userID = beforeGrant.userID;
    item.clientID = beforeGrant.clientID;
    item.appID = beforeGrant.appID;
    item.created = now;
  }
  // A revoked consent does not carry its former role views into a new approval.
  if (beforeConsent.state != State::Active) item.roleIDs.null();
  for (auto id: roleIDs) {
    bool found = false;
    for (auto existing: item.roleIDs)
      if (existing == id) { found = true; break; }
    if (!found) item.roleIDs.push(id);
  }
  item.state = State::Active;
  item.version = beforeConsent.version + 1;
  item.updated = now;
  return item;
}

template <typename Complete> void ConsentCodeSaga::validate(Complete complete)
{
  if (now <= 0 || beforeGrant.owner || beforeGrant.expires <= now ||
      beforeGrant.kind != GrantKind::Ceremony ||
      beforeGrant.purpose != GrantPurpose::Authorization ||
      beforeGrant.state != State::Pending ||
      beforeGrant.id != afterGrant.id || beforeGrant.appID != afterGrant.appID ||
      beforeGrant.userID != afterGrant.userID || !afterGrant.digest ||
      afterGrant.kind != GrantKind::Code || afterGrant.expires <= now ||
      beforeConsent.owner || beforeConsent.version == UINT64_MAX ||
      (beforeConsent.version && (beforeConsent.userID != beforeGrant.userID ||
	beforeConsent.clientID != beforeGrant.clientID ||
	beforeConsent.appID != beforeGrant.appID))) {
    complete(false); return;
  }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    db()->apps->template find<0>(0, ZuFwdTuple(afterGrant.appID),
      [this, complete = ZuMv(complete)](ZdbRowRef<App> app) mutable {
	if (!app || app->data().owner || app->data().state != State::Active ||
	    app->data().authVersion != afterGrant.authVersion) {
	  complete(false); return;
	}
	db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
	  db()->users->template find<0>(0, ZuFwdTuple(afterGrant.userID),
	    [this, complete = ZuMv(complete)](ZdbRowRef<User> user) mutable {
	      if (!user || user->data().owner || user->data().state != State::Active ||
		  user->data().authVersion != afterGrant.userVersion) {
		complete(false); return;
	      }
	      db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
		db()->clients->template find<0>(0, ZuFwdTuple(afterGrant.clientID),
		  [this, complete = ZuMv(complete)](ZdbRowRef<Client> client) mutable {
		    complete(client && !client->data().owner &&
		      client->data().state == State::Active &&
		      client->data().appID == afterGrant.appID);
		  });
	      });
	    });
	});
      });
  });
}

template <bool Fwd, bool Publish>
void ConsentCodeSaga::grant(CompleteFn complete)
{
  auto table = db()->grants;
  table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0, ZuSeq<1, 2, 3>>(table, 0,
      ZuFwdTuple(beforeGrant.id), ZuMv(complete),
      [this](ZdbRow<Grant> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(false); return; }
	if constexpr (Fwd && !Publish) {
	  const auto &item = row->data();
	  if (item.owner || item.state != beforeGrant.state ||
	      item.kind != beforeGrant.kind || item.userID != beforeGrant.userID ||
	      item.appID != beforeGrant.appID || item.clientID != beforeGrant.clientID ||
	      item.expires != beforeGrant.expires ||
	      item.authVersion != beforeGrant.authVersion ||
	      item.authTime != beforeGrant.authTime ||
	      item.requestedRoleIDs != beforeGrant.requestedRoleIDs ||
	      item.userVersion != beforeGrant.userVersion ||
	      item.bindingDigest != beforeGrant.bindingDigest ||
	      item.digest != beforeGrant.digest) {
	    complete(false); return;
	  }
	  row->data().owner = id();
	} else if constexpr (Fwd) {
	  row->data() = afterGrant;
	  row->data().owner = 0;
	} else {
	  row->data() = beforeGrant;
	  if constexpr (Publish) row->data().owner = id();
	}
	complete(row->commit());
      });
  });
}

template <bool Fwd> void ConsentCodeSaga::updateGrant(CompleteFn complete)
{
  if constexpr (Fwd) {
    validate([this, complete = ZuMv(complete)](bool ok) mutable {
      if (!ok) { complete(false); return; }
      grant<true, false>(ZuMv(complete));
    });
  } else grant<false, false>(ZuMv(complete));
}

template <bool Fwd> void ConsentCodeSaga::insertConsent(CompleteFn complete)
{
  if (beforeConsent.version) { skip(ZuMv(complete)); return; }
  auto table = db()->consents;
  table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
    if constexpr (Fwd) {
      table->template find<0>(0, consentKey(),
	[this, table, complete = ZuMv(complete)](ZdbRowRef<Consent> existing) mutable {
	  ZdbRowRef<Consent> row = new ZdbRow<Consent>{table, ZdbShard{0}};
	  insert(table, ZuMv(row), ZuMv(complete),
	    [this, duplicate = bool(existing)](
		ZdbRow<Consent> *row, CompleteFn &&complete) mutable {
	      new (row->ptr()) Consent{result()};
	      if (duplicate) { complete(false); return; }
	      row->data().owner = id();
	      complete(row->commit());
	    });
	});
    } else {
      this->template findDel<0>(table, 0, consentKey(),
	ZuMv(complete), [](ZdbRow<Consent> *row, CompleteFn &&complete) mutable {
	  complete(!row || row->commit());
	});
    }
  });
}

template <bool Fwd> void ConsentCodeSaga::updateConsent(CompleteFn complete)
{
  if (!beforeConsent.version) { skip(ZuMv(complete)); return; }
  auto table = db()->consents;
  table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(table, 0, consentKey(),
      ZuMv(complete), [this](ZdbRow<Consent> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(false); return; }
	if constexpr (Fwd) {
	  if (row->data().owner || row->data().version != beforeConsent.version) {
	    complete(false); return;
	  }
	  row->data() = result();
	  row->data().owner = id();
	} else row->data() = beforeConsent;
	complete(row->commit());
      });
  });
}

template <bool Fwd> void ConsentCodeSaga::releaseGrant(CompleteFn complete)
{
  grant<Fwd, true>(ZuMv(complete));
}

void ConsentCodeSaga::finish(CompleteFn complete)
{
  auto table = db()->consents;
  table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(table, 0, consentKey(),
      ZuMv(complete), [](ZdbRow<Consent> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(false); return; }
	row->data().owner = 0;
	complete(row->commit());
      });
  });
}

constexpr ZdbSagaPhase ConsentCodeSaga::phases[] = {
  ZdbSagaPhase(zum.grant, Update, ZdbSagaBoth(updateGrant)),
  ZdbSagaPhase(zum.consent, Insert, ZdbSagaBoth(insertConsent)),
  ZdbSagaPhase(zum.consent, Update, ZdbSagaBoth(updateConsent)),
  ZdbSagaPhase(zum.grant, Update, ZdbSagaBoth(releaseGrant)),
  ZdbSagaPhase(zum.consent, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &ConsentCodeSaga::def() { return define<consentCode>(); }

template <bool Fwd, bool Release, typename Table>
void RevokeSaga::change(Table *table, const BytesVec &images, CompleteFn complete)
{
  using T = Table::T;
  T before;
  if (!SagaImage::load(images[iteration()], before)) {
    setError(400); complete(false); return;
  }
  if (!revokeEligible(before)) { skip(ZuMv(complete)); return; }
  table->run(0, [this, table, before = ZuMv(before), complete = ZuMv(complete)]() mutable {
    ZuStructKeyT<T, 0> key{ZuStructKey<0>(before)};
    table->template find<0>(0, ZuMv(key),
      [this, table, before = ZuMv(before), complete = ZuMv(complete)](
	  ZdbRowRef<T> row) mutable {
	if (!row) { setError(409); complete(!Fwd); return; }
	update(table, ZuMv(row), ZuMv(complete),
	  [this, before = ZuMv(before)](ZdbRow<T> *row, CompleteFn &&complete) mutable {
	    auto &item = row->data();
	    if constexpr (Release) {
	      item.owner = Fwd ? uint128_t{0} : id();
	    } else {
	      if constexpr (Fwd) {
		bool valid = !item.owner && item.state == before.state;
		if constexpr (ZuIsSame<T, Grant>{})
		  valid &= item.expires == before.expires && item.digest == before.digest;
		else valid &= item.version == before.version && before.version != UINT64_MAX;
		if (!valid) { setError(409); complete(false); return; }
	      }
	      item.state = Fwd ? State::Revoked : before.state;
	      item.owner = Fwd ? id() : before.owner;
	      if constexpr (!ZuIsSame<T, Grant>{}) {
		item.version = before.version + Fwd;
		item.updated = Fwd ? updated : before.updated;
	      }
	    }
	    complete(row->commit());
	  });
      });
  });
}

template <bool Fwd> void RevokeSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void RevokeSaga::changeSession(CompleteFn complete)
{
  change<Fwd, false>(db()->sessions, sessions, ZuMv(complete));
}

template <bool Fwd> void RevokeSaga::changeConsent(CompleteFn complete)
{
  change<Fwd, false>(db()->consents, consents, ZuMv(complete));
}

template <bool Fwd> void RevokeSaga::changeGrant(CompleteFn complete)
{
  change<Fwd, false>(db()->grants, grants, ZuMv(complete));
}

template <bool Fwd> void RevokeSaga::releaseSession(CompleteFn complete)
{
  change<Fwd, true>(db()->sessions, sessions, ZuMv(complete));
}

template <bool Fwd> void RevokeSaga::releaseConsent(CompleteFn complete)
{
  change<Fwd, true>(db()->consents, consents, ZuMv(complete));
}

template <bool Fwd> void RevokeSaga::releaseGrant(CompleteFn complete)
{
  change<Fwd, true>(db()->grants, grants, ZuMv(complete));
}

void RevokeSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

template <typename T> static bool revokeEligible(const T &item)
{
  return !item.owner && item.state != State::Revoked &&
    item.state != State::Consumed;
}

template <typename T> static unsigned revokeCount(const BytesVec &images)
{
  unsigned n = 0;
  for (const auto &image: images) {
    T item;
    if (SagaImage::load(image, item) && revokeEligible(item)) ++n;
  }
  return n;
}

unsigned RevokeArgs::count() const
{
  return revokeCount<Session>(sessions) + revokeCount<Consent>(consents) +
    revokeCount<Grant>(grants);
}

constexpr ZdbSagaPhase RevokeSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaRepeatPhase(zum.session, Update, saga.sessions.length(), ZdbSagaBoth(changeSession)),
  ZdbSagaRepeatPhase(zum.consent, Update, saga.consents.length(), ZdbSagaBoth(changeConsent)),
  ZdbSagaRepeatPhase(zum.grant, Update, saga.grants.length(), ZdbSagaBoth(changeGrant)),
  ZdbSagaRepeatPhase(zum.session, Update, saga.sessions.length(), ZdbSagaBoth(releaseSession)),
  ZdbSagaRepeatPhase(zum.consent, Update, saga.consents.length(), ZdbSagaBoth(releaseConsent)),
  ZdbSagaRepeatPhase(zum.grant, Update, saga.grants.length(), ZdbSagaBoth(releaseGrant)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &RevokeSaga::def() { return define<revoke>(); }

} // namespace Zum
