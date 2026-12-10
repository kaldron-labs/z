//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// asynchronous authority and grant database operations

#include <zof/zumd_db_ops.hh>

namespace Zum {

void authorizationInsert(
    DB *db, Grant grant, AuthorizationInsertFn complete)
{
  auto grants = db->grants;
  grants->run(0, [
    grants, grant = ZuMv(grant), complete = ZuMv(complete)
  ]() mutable {
    ZdbRowRef<Grant> row = new ZdbRow<Grant>{grants, ZdbShard{0}};
    grants->insert(ZuMv(row), [
      grant = ZuMv(grant), complete = ZuMv(complete)
    ](ZdbRow<Grant> *row) mutable {
      if (!row) {
	complete(false);
	return;
      }
      new (row->ptr()) Grant{ZuMv(grant)};
      complete(row->commit());
    });
  });
}

void authorizationFinish(
    DB *db, Ztls::Random &rng, Bytes id, Bytes bindingDigest,
    UserID userID, Bytes credentialID, IDVec roleIDs, ActionBitmap actions,
    uint64_t authVersion, uint64_t userVersion,
    int64_t authTime, int64_t codeExpires, Evidence evidence,
    AuthorizationFinishFn complete)
{
  auto apps = db->apps;
  auto users = db->users;
  auto grants = db->grants;
  grants->run(0, [
    apps, users, grants, rng = &rng, id = ZuMv(id),
    bindingDigest = ZuMv(bindingDigest), userID,
    credentialID = ZuMv(credentialID), roleIDs = ZuMv(roleIDs),
    actions = ZuMv(actions),
    authVersion, userVersion, authTime, codeExpires, evidence = ZuMv(evidence),
    complete = ZuMv(complete)
  ]() mutable {
    grants->find<0>(0, ZuFwdTuple(id), [
      apps, users, grants, rng, id = ZuMv(id),
      bindingDigest = ZuMv(bindingDigest), userID,
      credentialID = ZuMv(credentialID), roleIDs = ZuMv(roleIDs),
      actions = ZuMv(actions),
      authVersion, userVersion, authTime, codeExpires,
      evidence = ZuMv(evidence),
      complete = ZuMv(complete)
    ](ZdbRowRef<Grant> grant) mutable {
      if (!grant || !grant->data().appID) {
	complete(false, String{});
	return;
      }
      AppID appID = grant->data().appID;
      apps->find<0>(0, ZuFwdTuple(appID), [
	users, grants, rng, id = ZuMv(id),
	bindingDigest = ZuMv(bindingDigest), userID,
	credentialID = ZuMv(credentialID), roleIDs = ZuMv(roleIDs),
	actions = ZuMv(actions),
	appID, authVersion, userVersion, authTime, codeExpires,
	evidence = ZuMv(evidence),
	complete = ZuMv(complete)
      ](ZdbRowRef<App> app) mutable {
	if (!app || app->data().state != State::Active || app->data().owner ||
	    app->data().authVersion != authVersion) {
	  complete(false, String{});
	  return;
	}
	users->find<0>(0, ZuFwdTuple(userID), [
	  grants, rng, id = ZuMv(id), bindingDigest = ZuMv(bindingDigest),
	  userID, credentialID = ZuMv(credentialID), roleIDs = ZuMv(roleIDs),
	  actions = ZuMv(actions),
	  appID, authVersion, userVersion, authTime, codeExpires,
	  evidence = ZuMv(evidence),
	  complete = ZuMv(complete)
	](ZdbRowRef<User> user) mutable {
	  if (!user || user->data().state != State::Active ||
	      user->data().authVersion != userVersion) {
	    complete(false, String{});
	    return;
	  }
	  grants->findUpd<0, ZuSeq<1, 2>>(0, ZuFwdTuple(id), [
	    rng, bindingDigest = ZuMv(bindingDigest), userID,
	    credentialID = ZuMv(credentialID), roleIDs = ZuMv(roleIDs),
	    actions = ZuMv(actions),
	    appID, authVersion, userVersion, authTime, codeExpires,
	    evidence = ZuMv(evidence),
	    complete = ZuMv(complete)
	  ](ZdbRow<Grant> *row) mutable {
	    String code;
	    if (!row || row->data().appID != appID || !authorizationFinish(
		*rng, row->data(), bindingDigest, userID, ZuMv(credentialID),
		ZuMv(roleIDs), ZuMv(actions), authVersion, userVersion,
		authTime, codeExpires, code)) {
	      complete(false, String{});
	      return;
	    }
	    if (evidence.appID) {
	      row->data().authoritySource = UserSource::External;
	      row->data().authorityProviderID = evidence.providerID;
	      row->data().policyVersion = evidence.policyVersion;
	      row->data().evidenceVersion = evidence.version;
	    }
	    if (!row->commit()) {
	      ZuClear(code);
	      complete(false, String{});
	      return;
	    }
	    complete(true, ZuMv(code));
	  });
	});
      });
    });
  });
}

void tokenRelease(
    DB *db, String issuer, AppID appID, Bytes familyID,
    uint64_t authVersion, int64_t now, TokenResponse response,
    TokenReleaseFn complete)
{
  auto apps = db->apps;
  auto users = db->users;
  auto refresh = db->refresh;
  apps->run(0, [
    apps, users, refresh, issuer = ZuMv(issuer), familyID = ZuMv(familyID),
    appID, authVersion, now, response = ZuMv(response),
    complete = ZuMv(complete)
  ]() mutable {
    apps->find<0>(0, ZuFwdTuple(appID), [
      users, refresh, issuer = ZuMv(issuer), familyID = ZuMv(familyID),
      appID, authVersion, now, response = ZuMv(response), complete = ZuMv(complete)
    ](ZdbRowRef<App> row) mutable {
      if (!appID || !row || row->data().state != State::Active ||
	  row->data().owner || row->data().authVersion != authVersion) {
	tokenClear(response);
	complete(false, TokenResponse{});
	return;
      }
      if (!familyID) {
	complete(true, ZuMv(response));
	return;
      }
      refresh->find<0>(0, ZuFwdTuple(familyID), [
	users, issuer = ZuMv(issuer), appID, authVersion, now,
	response = ZuMv(response),
	complete = ZuMv(complete)
      ](ZdbRowRef<Refresh> family) mutable {
	if (!family ||
	    family->data().state != State::Active ||
	    family->data().owner ||
	    family->data().expires <= now ||
	    family->data().issuer != issuer ||
	    family->data().appID != appID ||
	    family->data().authVersion != authVersion) {
	  tokenClear(response);
	  complete(false, TokenResponse{});
	  return;
	}
	auto userID = family->data().userID;
	auto userVersion = family->data().userVersion;
	users->find<0>(0, ZuFwdTuple(userID), [
	  userVersion, response = ZuMv(response), complete = ZuMv(complete)
	](ZdbRowRef<User> user) mutable {
	  if (!user || user->data().state != State::Active ||
	      user->data().authVersion != userVersion) {
	    tokenClear(response);
	    complete(false, TokenResponse{});
	    return;
	  }
	  complete(true, ZuMv(response));
	});
      });
    });
  });
}

} // namespace Zum
