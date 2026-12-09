//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_credential_add.hh"
#include "saga/zumd_cred_edit.hh"
#include "saga/zumd_user_invite.hh"
#include "saga/zumd_enrollment.hh"
#include <zof/zumd_db.hh>
#include "zumd_cred_tbl.hh"
#include "zumd_grant_tbl.hh"
#include "zumd_user_tbl.hh"
#include <zof/zumd_saga_grant_delete.hh>
#include <zof/zumd_webauthn.hh>
#include <zof/ZtlsSec.hh>
#include <zof/ZmHeap.hh>
#include <zof/zumd_saga_admin_ops.hh>
#include "zumd_app_effects.hh"
#include "zumd_saga_request.hh"
#include "zumd_tables.hh"

namespace Zum {

void registerCred(DB *db)
{
  db->creds = db->initTable<Cred>("zum.cred");
}

template <bool Fwd>
void CredentialAddSaga::consume(CompleteFn complete)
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
	      grant.purpose != GrantPurpose::AddCredential ||
	      grant.state != State::Active || grant.owner ||
	      grant.issuer != issuer || grant.userID != userID ||
	      grant.userVersion != userVersion || grant.expires <= created ||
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

template <bool Fwd> void CredentialAddSaga::updateGrant(CompleteFn complete)
{
  if constexpr (!Fwd) {
    consume<Fwd>(ZuMv(complete));
  } else {
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      db()->users->template find<0>(0, ZuFwdTuple(userID), [
	this, complete = ZuMv(complete)](ZdbRowRef<User> user) mutable {
	if (!user || user->data().owner || user->data().state != State::Active ||
	    user->data().handle != userHandle || user->data().authVersion != userVersion) {
	  complete(false); return;
	}
	consume<Fwd>(ZuMv(complete));
      });
    });
  }
}

template <bool Fwd> void CredentialAddSaga::insertCred(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    if constexpr (Fwd) {
      db()->creds->template find<0>(0, ZuFwdTuple(credentialID),
	[this, complete = ZuMv(complete)](ZdbRowRef<Cred> existing) mutable {
	  ZdbRowRef<Cred> row =
	    new ZdbRow<Cred>{db()->creds, ZdbShard{0}};
	  insert(db()->creds, ZuMv(row), ZuMv(complete),
	    [this, duplicate = bool(existing)](
		ZdbRow<Cred> *row, CompleteFn &&complete) mutable {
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
	ZuMv(complete), [](ZdbRow<Cred> *row, CompleteFn &&complete) mutable {
	complete(!row || row->commit());
      });
    }
  });
}

template <bool Fwd> void CredentialAddSaga::updateCred(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->creds, 0, ZuFwdTuple(credentialID),
      ZuMv(complete), [this](
	ZdbRow<Cred> *row, CompleteFn &&complete) mutable {
      if (!row) { complete(false); return; }
      auto &cred = row->data();
      if (Fwd && (cred.owner != id() || cred.state != State::Pending)) {
	complete(false); return;
      }
      cred.state = Fwd ? State::Active : State::Pending;
      complete(row->commit());
    });
  });
}

template <bool Fwd> void CredentialAddSaga::releaseCred(CompleteFn complete)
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

void CredentialAddSaga::finish(CompleteFn complete)
{
  deleteConsumedGrant(this, ceremonyID, ZuMv(complete));
}

int credentialPrepare(
    const Grant &ceremony, ZuBSpan bindingDigest, RegistrationInput &input,
    ZuCSpan origin, ZuCSpan rpID,
    unsigned credentialIDMax,
    int64_t now, CredentialAddArgs &add)
{
  if (ceremony.kind != GrantKind::Ceremony ||
      ceremony.purpose != GrantPurpose::AddCredential ||
      ceremony.state != State::Active || ceremony.owner ||
      !ceremony.challenge || ceremony.expires <= now ||
      !Ztls::ctEqual(ceremony.bindingDigest, bindingDigest))
    return WebAuthnError::Ceremony;
  if (!ceremony.issuer || !ceremony.userID || !ceremony.userHandle || now <= 0)
    return WebAuthnError::Fields;

  RegistrationResult result;
  int error = verifyRegistration(input,
    RegistrationState{ceremony.challenge, origin, rpID},
    credentialIDMax, result);
  if (error) return error;

  CredentialAddArgs next{
    .ceremonyID = ceremony.id,
    .issuer = ceremony.issuer,
    .userID = ceremony.userID,
    .userHandle = ceremony.userHandle,
    .credentialID = ZuMv(result.credentialID),
    .publicKey = ZuMv(result.publicKey),
    .signCount = result.signCount,
    .created = now,
    .backupEligible = result.backupEligible,
    .backedUp = result.backedUp,
    .label = ceremony.label,
    .userVersion = ceremony.userVersion,
    .beforeGrant = ceremony
  };
  add = ZuMv(next);
  return WebAuthnError::OK;
}

constexpr ZdbSagaPhase CredentialAddSaga::phases[] = {
  ZdbSagaPhase(zum.grant, Update, ZdbSagaBoth(updateGrant)),
  ZdbSagaPhase(zum.cred, Insert, ZdbSagaBoth(insertCred)),
  ZdbSagaPhase(zum.cred, Update, ZdbSagaBoth(updateCred)),
  ZdbSagaPhase(zum.cred, Update, ZdbSagaBoth(releaseCred)),
  ZdbSagaPhase(zum.grant, Delete, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &CredentialAddSaga::def() { return define<credentialAdd>(); }

bool CredEditSaga::unchanged() const
{ return stateOnly && state == before.state; }

template <bool Fwd> void CredEditSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void CredEditSaga::updateCred(CompleteFn complete)
{
  if constexpr (!Fwd)
    if (unchanged()) { this->skip(ZuMv(complete)); return; }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    db()->creds->template find<0>(0, ZuFwdTuple(before.id),
      [this, complete = ZuMv(complete)](ZdbRowRef<Cred> row) mutable {
	if (!row) { setError(404); complete(!Fwd); return; }
	if (unchanged()) {
	  setError(credError(row->data()));
	  if (error) complete(false);
	  else this->skip(ZuMv(complete));
	  return;
	}
	this->update(db()->creds, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<Cred> *row, CompleteFn &&complete) mutable {
	    if constexpr (Fwd) {
	      if (auto code = credError(row->data())) {
		setError(code); complete(false); return;
	      }
	      if (stateOnly) row->data().state = state;
	      else row->data().label = label;
	      row->data().version = before.version + 1;
	      row->data().updated = updated;
	      row->data().owner = this->id();
	    } else {
	      if (stateOnly) row->data().state = before.state;
	      else row->data().label = before.label;
	      row->data().version = before.version;
	      row->data().updated = before.updated;
	      row->data().owner = before.owner;
	    }
	    complete(row->commit());
	  });
      });
  });
}

template <bool Fwd> void CredEditSaga::releaseCred(CompleteFn complete)
{
  if (unchanged()) { this->skip(ZuMv(complete)); return; }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(db()->creds, 0, ZuFwdTuple(before.id),
      ZuMv(complete), [this](ZdbRow<Cred> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(!Fwd); return; }
	row->data().owner = Fwd ? uint128_t{0} : this->id();
	complete(row->commit());
      });
  });
}

void CredEditSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned CredEditSaga::credError(const Cred &item) const
{
  if (stateOnly && (state < 0 || state >= State::N)) return 400;
  String etag{"\"v"};
  etag << item.version << '"';
  if (ifMatch != etag || item.version != before.version) return 412;
  return !before.version || before.owner || item.owner ||
    item.updated != before.updated ||
    (stateOnly && item.state == State::Revoked) ||
    (!unchanged() && before.version == UINT64_MAX) ? 409 : 0;
}

constexpr ZdbSagaPhase CredEditSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.cred, Update, ZdbSagaBoth(updateCred)),
  ZdbSagaPhase(zum.cred, Update, ZdbSagaBoth(releaseCred)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &CredEditSaga::def() { return define<credEdit>(); }

bool UserInviteSaga::unchanged() const
{ return false; }

template <bool Fwd, bool Release> void UserInviteSaga::invalidate(Zdb_::SagaCompleteFn complete)
{
  if (!external.id) { this->skip(ZuMv(complete)); return; }
  auto users = db()->users;
  users->run(0, [this, users, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(users, 0, ZuFwdTuple(external.id), ZuMv(complete),
      [this](ZdbRow<User> *row, CompleteFn &&complete) mutable {
	if (!row) { setError(409); complete(!Fwd); return; }
	auto &item = row->data();
	if constexpr (Release) {
	  item.owner = Fwd ? uint128_t{0} : this->id();
	} else if constexpr (Fwd) {
	  if (item.owner || item.source != UserSource::External ||
	      item.name != values.name || item.version != external.version ||
	      item.authVersion != external.authVersion ||
	      !item.authVersion || item.authVersion == UINT64_MAX ||
	      !item.version || item.version == UINT64_MAX) {
	    setError(409); complete(false); return;
	  }
	  ++item.authVersion;
	  ++item.version;
	  item.updated = updated;
	  item.owner = this->id();
	} else item = external;
	complete(row->commit());
      });
  });
}

template <bool Fwd> void UserInviteSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void UserInviteSaga::insertUser(CompleteFn complete)
{
  recordPut<Fwd, true>(this, db()->users, ZuMv(complete));
}

template <bool Fwd> void UserInviteSaga::insertGrant(CompleteFn complete)
{
  auto table = db()->grants;
  table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
    if constexpr (Fwd) {
      table->template find<0>(0, ZuFwdTuple(grant.id),
	[this, table, complete = ZuMv(complete)](ZdbRowRef<Grant> existing) mutable {
	  ZdbRowRef<Grant> row = new ZdbRow<Grant>{table, ZdbShard{0}};
	  this->insert(table, ZuMv(row), ZuMv(complete),
	    [this, duplicate = bool(existing)](
		ZdbRow<Grant> *row, CompleteFn &&complete) mutable {
	      new (row->ptr()) Grant{grant};
	      if (duplicate) { setError(409); complete(false); return; }
	      row->data().owner = this->id();
	      complete(row->commit());
	    });
	});
    } else {
      this->template findDel<0>(table, 0, ZuFwdTuple(grant.id), ZuMv(complete),
	[](ZdbRow<Grant> *row, CompleteFn &&complete) mutable {
	  complete(!row || row->commit());
	});
    }
  });
}

template <bool Fwd> void UserInviteSaga::invalidateUser(CompleteFn complete)
{
  invalidate<Fwd, false>(ZuMv(complete));
}

template <bool Fwd> void UserInviteSaga::releaseInvalidation(CompleteFn complete)
{
  invalidate<Fwd, true>(ZuMv(complete));
}

template <bool Fwd> void UserInviteSaga::releaseUser(CompleteFn complete)
{
  appEditRelease<Fwd>(this, db()->users, ZuMv(complete));
}

template <bool Fwd> void UserInviteSaga::updateGrant(CompleteFn complete)
{
  auto table = db()->grants;
  table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(table, 0, ZuFwdTuple(grant.id), ZuMv(complete),
      [this](ZdbRow<Grant> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(!Fwd); return; }
	row->data().owner = Fwd ? uint128_t{0} : this->id();
	complete(row->commit());
      });
  });
}

void UserInviteSaga::finish(CompleteFn complete)
{
  StringVec ids;
  ids.push(String{} << values.id);
  requestComplete(this, request, ZuMv(ids), updated, ZuMv(complete));
}

User UserInviteSaga::result() const
{
  return User{.id = values.id, .source = UserSource::Local, .name = values.name,
    .profile = values.profile, .email = values.email, .created = updated,
    .updated = updated, .state = State::Pending, .version = 1};
}

void UserInviteSaga::validate(Zdb_::SagaCompleteFn complete)
{
  if (!values.id || values.id == UINT64_MAX || values.id != before.id || !values.name ||
      !grant.id || !grant.digest || !grant.issuer || grant.userID != values.id ||
      grant.userName != values.name || grant.kind != GrantKind::Capability ||
      grant.purpose != GrantPurpose::Enrollment || grant.state != State::Active ||
      grant.expires <= updated || grant.actor != "precreated") {
    setError(400); complete(false); return;
  }
  if (before.version) { setError(409); complete(false); return; }
  complete(true);
}

constexpr ZdbSagaPhase UserInviteSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.user, Insert, ZdbSagaBoth(insertUser)),
  ZdbSagaPhase(zum.grant, Insert, ZdbSagaBoth(insertGrant)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(invalidateUser)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(releaseInvalidation)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(releaseUser)),
  ZdbSagaPhase(zum.grant, Update, ZdbSagaBoth(updateGrant)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &UserInviteSaga::def() { return define<userInvite>(); }

template <bool Fwd> void EnrollmentSaga::updateGrant(CompleteFn complete)
{
  db()->shardRun(0, [
    this, complete = ZuMv(complete)
  ]() mutable {
    this->template findUpd<0>(db()->grants, 0, ZuFwdTuple(ceremonyID),
      ZuMv(complete), [this](ZdbRow<Grant> *row, CompleteFn &&complete) mutable {
      if (!row) { complete(false); return; }
      auto &grant = row->data();
      if constexpr (Fwd) {
	if (beforeGrant.id != ceremonyID || beforeGrant.state != State::Active ||
	    beforeGrant.owner || grant.kind != GrantKind::Ceremony ||
	    (grant.purpose != GrantPurpose::Enrollment &&
	     grant.purpose != GrantPurpose::Bootstrap) ||
	    grant.state != State::Active || grant.owner || grant.expires <= created ||
	    grant.digest != beforeGrant.digest || grant.challenge != beforeGrant.challenge ||
	    grant.bindingDigest != beforeGrant.bindingDigest) {
	  complete(false);
	  return;
	}
      }
      grant.state = Fwd ? State::Consumed : beforeGrant.state;
      grant.owner = Fwd ? id() : beforeGrant.owner;
      complete(row->commit());
    });
  });
}

template <bool Fwd> void EnrollmentSaga::updateUser(CompleteFn complete)
{
  if (!precreated) { skip(ZuMv(complete)); return; }
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      this->template findUpd<0, ZuSeq<1>>(db()->users, 0, ZuFwdTuple(userID),
	ZuMv(complete), [this](
	  ZdbRow<User> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(false); return; }
	if constexpr (Fwd) {
	  if (beforeUser.id != userID || row->data().owner ||
	      row->data().version != beforeUser.version ||
	      row->data().authVersion != beforeUser.authVersion ||
	      row->data().updated != beforeUser.updated ||
	      beforeUser.version == UINT64_MAX ||
	      row->data().state != State::Pending ||
	      row->data().source != UserSource::Local ||
	      row->data().name != name || row->data().handle) {
	    complete(false);
	    return;
	  }
	  row->data().handle = handle;
	  row->data().updated = created;
	  row->data().version = beforeUser.version + 1;
	  row->data().owner = id();
	} else {
	  row->data() = beforeUser;
	}
	complete(row->commit());
      });
  });
}

template <bool Fwd> void EnrollmentSaga::insertUser(CompleteFn complete)
{
  if (precreated) { skip(ZuMv(complete)); return; }
  // Duplicate rejection is business validation in the mutation callback;
  // native saga replay can suppress that callback after an applied insert.
  db()->shardRun(0, [
    this, complete = ZuMv(complete)
  ]() mutable {
    if constexpr (Fwd) {
      db()->users->template find<0>(0, ZuFwdTuple(userID),
	[this, complete = ZuMv(complete)](ZdbRowRef<User> existing) mutable {
	  ZdbRowRef<User> row =
	    new ZdbRow<User>{db()->users, ZdbShard{0}};
	  insert(db()->users, ZuMv(row), ZuMv(complete),
	    [this, duplicate = bool(existing)](
		ZdbRow<User> *row, CompleteFn &&complete) mutable {
	      new (row->ptr()) User{
		.id = userID,
		.name = name,
		.handle = handle,
		.created = created,
		.updated = created,
		.state = State::Pending,
		.owner = id()
	      };
	      if (duplicate) { complete(false); return; }
	      complete(row->commit());
	    });
      });
    } else {
      this->template findDel<0>(db()->users, 0, ZuFwdTuple(userID),
	ZuMv(complete), [](ZdbRow<User> *row, CompleteFn &&complete) mutable {
	complete(!row || row->commit());
      });
    }
  });
}

template <bool Fwd> void EnrollmentSaga::insertCred(CompleteFn complete)
{
  db()->shardRun(0, [
    this, complete = ZuMv(complete)
  ]() mutable {
    if constexpr (Fwd) {
      db()->creds->template find<0>(0, ZuFwdTuple(credentialID),
	[this, complete = ZuMv(complete)](ZdbRowRef<Cred> existing) mutable {
	  ZdbRowRef<Cred> row =
	    new ZdbRow<Cred>{db()->creds, ZdbShard{0}};
	  insert(db()->creds, ZuMv(row), ZuMv(complete),
	    [this, duplicate = bool(existing)](
		ZdbRow<Cred> *row, CompleteFn &&complete) mutable {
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
		.userVersion = precreated ? beforeUser.authVersion : 1
	      };
	      if (duplicate) { complete(false); return; }
	      complete(row->commit());
	    });
      });
    } else {
      this->template findDel<0>(db()->creds, 0, ZuFwdTuple(credentialID),
	ZuMv(complete), [](ZdbRow<Cred> *row, CompleteFn &&complete) mutable {
	complete(!row || row->commit());
      });
    }
  });
}

template <bool Fwd> void EnrollmentSaga::updateCred(CompleteFn complete)
{
  db()->shardRun(0, [
    this, complete = ZuMv(complete)
  ]() mutable {
    this->template findUpd<0>(db()->creds, 0, ZuFwdTuple(credentialID),
      ZuMv(complete), [this](ZdbRow<Cred> *row, CompleteFn &&complete) mutable {
      if (!row) { complete(false); return; }
      auto &cred = row->data();
      if (Fwd && (cred.owner != id() || cred.state != State::Pending)) {
	complete(false); return;
      }
      cred.state = Fwd ? State::Active : State::Pending;
      complete(row->commit());
    });
  });
}

template <bool Fwd> void EnrollmentSaga::releaseUser(CompleteFn complete)
{
  db()->shardRun(0, [
    this, complete = ZuMv(complete)
  ]() mutable {
    this->template findUpd<0>(db()->users, 0, ZuFwdTuple(userID),
      ZuMv(complete), [this](ZdbRow<User> *row, CompleteFn &&complete) mutable {
      if (!row) { complete(false); return; }
      auto &user = row->data();
      if (Fwd && (user.owner != id() || user.state != State::Pending)) {
	complete(false); return;
      }
      user.state = Fwd ? State::Active : State::Pending;
      complete(row->commit());
    });
  });
}

template <bool Fwd> void EnrollmentSaga::releaseCred(CompleteFn complete)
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

template <bool Fwd> void EnrollmentSaga::publishUser(CompleteFn complete)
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

void EnrollmentSaga::finish(CompleteFn complete)
{
  deleteConsumedGrant(this, ceremonyID, ZuMv(complete));
}

int enrollmentPrepare(
    const Grant &ceremony, ZuBSpan bindingDigest, RegistrationInput &input,
    ZuCSpan origin, ZuCSpan rpID,
    unsigned credentialIDMax,
    int64_t now, EnrollmentArgs &enrollment)
{
  if (ceremony.kind != GrantKind::Ceremony ||
      (ceremony.purpose != GrantPurpose::Enrollment &&
       ceremony.purpose != GrantPurpose::Bootstrap) ||
      ceremony.state != State::Active || ceremony.owner ||
      !ceremony.challenge || ceremony.expires <= now ||
      !Ztls::ctEqual(ceremony.bindingDigest, bindingDigest))
    return WebAuthnError::Ceremony;
  if (!ceremony.userID || !ceremony.userName ||
      !ceremony.userHandle || now <= 0)
    return WebAuthnError::Fields;

  RegistrationResult result;
  int error = verifyRegistration(input,
    RegistrationState{ceremony.challenge, origin, rpID},
    credentialIDMax, result);
  if (error) return error;

  EnrollmentArgs next;
  next.ceremonyID = ceremony.id;
  next.userID = ceremony.userID;
  next.name = ceremony.userName;
  next.handle = ceremony.userHandle;
  next.credentialID = ZuMv(result.credentialID);
  next.publicKey = ZuMv(result.publicKey);
  next.signCount = result.signCount;
  next.created = now;
  next.backupEligible = result.backupEligible;
  next.backedUp = result.backedUp;
  next.label = ceremony.label;
  next.precreated = ceremony.purpose == GrantPurpose::Bootstrap ||
    ceremony.actor == "precreated";
  next.beforeGrant = ceremony;
  enrollment = ZuMv(next);
  return WebAuthnError::OK;
}

constexpr ZdbSagaPhase EnrollmentSaga::phases[] = {
  ZdbSagaPhase(zum.grant, Update, ZdbSagaBoth(updateGrant)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(updateUser)),
  ZdbSagaPhase(zum.user, Insert, ZdbSagaBoth(insertUser)),
  ZdbSagaPhase(zum.cred, Insert, ZdbSagaBoth(insertCred)),
  ZdbSagaPhase(zum.cred, Update, ZdbSagaBoth(updateCred)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(releaseUser)),
  ZdbSagaPhase(zum.cred, Update, ZdbSagaBoth(releaseCred)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(publishUser)),
  ZdbSagaPhase(zum.grant, Delete, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &EnrollmentSaga::def() { return define<enrollment>(); }

} // namespace Zum
