//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_recovery_start.hh"
#include "saga/zumd_recovery_enroll.hh"
#include <zof/zumd_db.hh>
#include "zumd_cred_tbl.hh"
#include "zumd_grant_tbl.hh"
#include "zumd_refresh_tbl.hh"
#include "zumd_user_tbl.hh"
#include <zof/zumd_webauthn.hh>
#include <zof/ZtlsSec.hh>
#include <zof/ZmHeap.hh>
#include <zof/zumd_saga_grant_delete.hh>
#include "zumd_saga_request.hh"

namespace Zum {

template <bool Fwd> void RecoveryStartSaga::openRequest(CompleteFn complete)
{
  if constexpr (Fwd) {
    validate([this, complete = ZuMv(complete)](bool ok) mutable {
      if (!ok) { complete(false); return; }
      requestInsert<Fwd>(this, request, ZuMv(complete));
    });
  } else requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void RecoveryStartSaga::updateUser(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->users, 0, ZuFwdTuple(userID),
      ZuMv(complete), [this](
	ZdbRow<User> *row, CompleteFn &&complete) mutable {
      if constexpr (Fwd) {
	if (!row || row->data().owner ||
	    (row->data().state != State::Active &&
	     row->data().state != State::Suspended) ||
	    !userVersion || row->data().authVersion == UINT64_MAX ||
	    row->data().authVersion + 1 != userVersion ||
	    row->data().state != oldState || row->data().updated != oldUpdated ||
	    row->data().source != UserSource::Local ||
	    !version || version == UINT64_MAX ||
	    row->data().version != version) {
	  complete(false);
	  return;
	}
	row->data().state = State::Suspended;
	row->data().authVersion = userVersion;
	row->data().version = version + 1;
	row->data().updated = created;
	row->data().owner = id();
      } else {
	row->data().state = oldState;
	row->data().authVersion = userVersion - 1;
	row->data().version = version;
	row->data().updated = oldUpdated;
	row->data().owner = 0;
      }
      complete(row->commit());
    });
  });
}

template <bool Fwd> void RecoveryStartSaga::insertGrant(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    if constexpr (Fwd) {
      db()->grants->template find<0>(0, ZuFwdTuple(capabilityID),
	[this, complete = ZuMv(complete)](ZdbRowRef<Grant> existing) mutable {
	  db()->shardRun(0, [this, existing = ZuMv(existing),
	      complete = ZuMv(complete)]() mutable {
	    db()->refresh->template find<0>(0, ZuFwdTuple(capabilityID),
	      [this, existing = ZuMv(existing), complete = ZuMv(complete)](
		  ZdbRowRef<Refresh> refresh) mutable {
	      if (refresh) { complete(false); return; }
	  ZdbRowRef<Grant> row =
	    new ZdbRow<Grant>{db()->grants, ZdbShard{0}};
	  insert(db()->grants, ZuMv(row), ZuMv(complete),
	    [this, duplicate = bool(existing)](
		ZdbRow<Grant> *row, CompleteFn &&complete) mutable {
	      new (row->ptr()) Grant{
		.id = capabilityID,
		.owner = id(),
		.userVersion = userVersion,
		.userID = userID,
		.created = created,
		.expires = expires,
		.kind = GrantKind::Capability,
		.purpose = GrantPurpose::Recovery,
		.state = State::Pending,
		.issuer = issuer,
		.digest = digest,
		.actor = actor
	      };
	      if (duplicate) { complete(false); return; }
	      complete(row->commit());
	    });
	    });
	  });
	});
    } else {
      this->template findDel<0>(db()->grants, 0, ZuFwdTuple(capabilityID),
	ZuMv(complete), [](
	  ZdbRow<Grant> *row, CompleteFn &&complete) mutable {
	complete(!row || row->commit());
      });
    }
  });
}

template <bool Fwd> void RecoveryStartSaga::releaseUser(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->users, 0, ZuFwdTuple(userID),
      ZuMv(complete), [this](
	ZdbRow<User> *row, CompleteFn &&complete) mutable {
      if (!row) { complete(!Fwd); return; }
      row->data().owner = Fwd ? uint128_t{0} : id();
      complete(row->commit());
    });
  });
}

template <bool Fwd> void RecoveryStartSaga::updateGrant(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->grants, 0, ZuFwdTuple(capabilityID),
      ZuMv(complete), [this](
	ZdbRow<Grant> *row, CompleteFn &&complete) mutable {
      if (!row) { complete(!Fwd); return; }
      row->data().state = Fwd ? State::Active : State::Pending;
      row->data().owner = Fwd ? uint128_t{0} : id();
      complete(row->commit());
    });
  });
}

void RecoveryStartSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, created, ZuMv(complete));
}

void RecoveryStartSaga::validate(Zdb_::SagaCompleteFn complete)
{
  if (!issuer || !actor || !userID || !capabilityID || !digest || created <= 0 ||
      expires <= created || !version || version == UINT64_MAX || !userVersion) {
    complete(false); return;
  }
  complete(true);
}

constexpr ZdbSagaPhase RecoveryStartSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(updateUser)),
  ZdbSagaPhase(zum.grant, Insert, ZdbSagaBoth(insertGrant)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(releaseUser)),
  ZdbSagaPhase(zum.grant, Update, ZdbSagaBoth(updateGrant)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &RecoveryStartSaga::def() { return define<recoveryStart>(); }

template <bool Fwd>
void RecoveryEnrollSaga::consume(CompleteFn complete)
{
  auto table = db()->grants;
  table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(table, 0, ZuFwdTuple(ceremonyID), ZuMv(complete),
      [this](ZdbRow<Grant> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(false); return; }
	auto &grant = row->data();
	if constexpr (Fwd) {
	  if (beforeGrant.id != ceremonyID || beforeGrant.state != State::Active ||
	      beforeGrant.owner || grant.kind != GrantKind::Ceremony ||
	      grant.purpose != GrantPurpose::Recovery ||
	      grant.state != State::Active || grant.owner ||
	      grant.issuer != issuer || grant.userID != userID ||
	      grant.userVersion != userVersion || grant.userHandle != newHandle ||
	      grant.expires <= created ||
	      grant.challenge != beforeGrant.challenge ||
	      grant.bindingDigest != beforeGrant.bindingDigest) {
	    complete(false); return;
	  }
	}
	grant.state = Fwd ? State::Consumed : beforeGrant.state;
	grant.owner = Fwd ? id() : beforeGrant.owner;
	complete(row->commit());
      });
  });
}

template <bool Fwd> void RecoveryEnrollSaga::updateGrant(CompleteFn complete)
{
  if constexpr (!Fwd) {
    consume<Fwd>(ZuMv(complete));
  } else {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      db()->users->template find<0>(0, ZuFwdTuple(userID), [
	this, complete = ZuMv(complete)](ZdbRowRef<User> user) mutable {
	if (!user || user->data().owner || user->data().state != State::Suspended ||
	    user->data().handle != oldHandle || user->data().authVersion != userVersion) {
	  complete(false); return;
	}
	consume<Fwd>(ZuMv(complete));
      });
    });
  }
}

template <bool Fwd> void RecoveryEnrollSaga::insertCred(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    if constexpr (Fwd) {
      ZdbRowRef<Cred> row =
	new ZdbRow<Cred>{db()->creds, ZdbShard{0}};
      db()->creds->template find<0>(0, ZuFwdTuple(credentialID), [
	this, row = ZuMv(row), complete = ZuMv(complete)
      ](ZdbRowRef<Cred> existing) mutable {
      insert(db()->creds, ZuMv(row), ZuMv(complete),
	[this, duplicate = bool(existing)](ZdbRow<Cred> *row, CompleteFn &&complete) mutable {
	new (row->ptr()) Cred{
	  .id = credentialID,
	  .userID = userID,
	  .publicKey = publicKey,
	  .signCount = signCount,
	  .created = created,
	  .updated = created,
	  .state = State::Pending,
	  .backupEligible = backupEligible,
	  .backedUp = backedUp,
	  .label = label,
	  .owner = id(),
	  .userVersion = userVersion
	};
	if (duplicate) { complete(false); return; }
	complete(row->commit());
      });
      });
    } else {
      this->template findDel<0>(db()->creds, 0, ZuFwdTuple(credentialID),
	ZuMv(complete), [this](
	  ZdbRow<Cred> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(true); return; }
	if (row->data().owner != id() ||
	    row->data().state != State::Pending) {
	  complete(true);
	  return;
	}
	complete(row->commit());
      });
    }
  });
}

template <bool Fwd> void RecoveryEnrollSaga::updateCred(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->creds, 0, ZuFwdTuple(credentialID),
      ZuMv(complete), [this](
	ZdbRow<Cred> *row, CompleteFn &&complete) mutable {
      if (!row) { complete(false); return; }
      if (Fwd && (row->data().owner != id() ||
	  row->data().state != State::Pending)) {
	complete(false); return;
      }
      row->data().state = Fwd ? State::Active : State::Pending;
      complete(row->commit());
    });
  });
}

template <bool Fwd> void RecoveryEnrollSaga::updateUser(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0, ZuSeq<1>>(db()->users, 0, ZuFwdTuple(userID),
      ZuMv(complete), [this](
	ZdbRow<User> *row, CompleteFn &&complete) mutable {
      if (!row) { complete(false); return; }
      if constexpr (Fwd) {
	if (beforeUser.id != userID || beforeUser.version == UINT64_MAX ||
	    row->data().version != beforeUser.version ||
	    row->data().updated != beforeUser.updated ||
	    row->data().state != State::Suspended ||
	    row->data().owner || row->data().authVersion != userVersion ||
	    row->data().handle != oldHandle) {
	  complete(false);
	  return;
	}
	row->data().handle = newHandle;
	row->data().state = State::Active;
	row->data().owner = id();
	row->data().updated = created;
	row->data().version = beforeUser.version + 1;
      } else {
	row->data() = beforeUser;
      }
      complete(row->commit());
    });
  });
}

template <bool Fwd> void RecoveryEnrollSaga::releaseCred(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->creds, 0, ZuFwdTuple(credentialID),
      ZuMv(complete), [this](
	ZdbRow<Cred> *row, CompleteFn &&complete) mutable {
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

template <bool Fwd> void RecoveryEnrollSaga::releaseUser(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->users, 0, ZuFwdTuple(userID),
      ZuMv(complete), [this](
	ZdbRow<User> *row, CompleteFn &&complete) mutable {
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

void RecoveryEnrollSaga::finish(CompleteFn complete)
{
  deleteConsumedGrant(this, ceremonyID, ZuMv(complete));
}

int recoveryPrepare(
    const Grant &ceremony, const User &user, ZuBSpan bindingDigest,
    RegistrationInput &input, ZuCSpan origin, ZuCSpan rpID,
    unsigned credentialIDMax,
    int64_t now, RecoveryEnrollArgs &recovery)
{
  if (ceremony.kind != GrantKind::Ceremony ||
      ceremony.purpose != GrantPurpose::Recovery ||
      ceremony.state != State::Active || ceremony.owner ||
      !ceremony.challenge || ceremony.expires <= now ||
      !Ztls::ctEqual(ceremony.bindingDigest, bindingDigest))
    return WebAuthnError::Ceremony;
  if (!ceremony.issuer || !ceremony.actor || !ceremony.userID ||
      !ceremony.userHandle || now <= 0 ||
      user.id != ceremony.userID || user.state != State::Suspended ||
      user.owner || user.authVersion != ceremony.userVersion || !user.handle)
    return WebAuthnError::Fields;

  RegistrationResult result;
  int error = verifyRegistration(input,
    RegistrationState{ceremony.challenge, origin, rpID},
    credentialIDMax, result);
  if (error) return error;

  recovery = RecoveryEnrollArgs{
    .ceremonyID = ceremony.id,
    .issuer = ceremony.issuer,
    .actor = ceremony.actor,
    .userID = ceremony.userID,
    .userVersion = ceremony.userVersion,
    .oldHandle = user.handle,
    .newHandle = ceremony.userHandle,
    .credentialID = ZuMv(result.credentialID),
    .publicKey = ZuMv(result.publicKey),
    .signCount = result.signCount,
    .created = now,
    .backupEligible = result.backupEligible,
    .backedUp = result.backedUp,
    .label = ceremony.label,
    .beforeGrant = ceremony,
    .beforeUser = user
  };
  return WebAuthnError::OK;
}

constexpr ZdbSagaPhase RecoveryEnrollSaga::phases[] = {
  ZdbSagaPhase(zum.grant, Update, ZdbSagaBoth(updateGrant)),
  ZdbSagaPhase(zum.cred, Insert, ZdbSagaBoth(insertCred)),
  ZdbSagaPhase(zum.cred, Update, ZdbSagaBoth(updateCred)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(updateUser)),
  ZdbSagaPhase(zum.cred, Update, ZdbSagaBoth(releaseCred)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(releaseUser)),
  ZdbSagaPhase(zum.grant, Delete, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &RecoveryEnrollSaga::def() { return define<recoveryEnroll>(); }

} // namespace Zum
