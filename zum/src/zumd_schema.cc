//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_db.hh>

#include "zumd_tables.hh"

namespace Zum {

void registerSchema(DB *db)
{
  registerIssuer(db);
  registerApp(db);
  registerUser(db);
  registerCred(db);
  registerAssignment(db);
  registerAction(db);
  registerRole(db);
  registerClient(db);
  registerClientAccess(db);
  registerAdminAccess(db);
  registerProvider(db);
  registerAuthPolicy(db);
  registerExtIdentity(db);
  registerRoleMap(db);
  registerEvidence(db);
  registerSession(db);
  registerConsent(db);
  registerGrant(db);
  registerRefresh(db);
  registerSignKey(db);
  registerIdemRequest(db);
  registerSSFRx(db);
  registerSSFDelivery(db);
  sagaInit(db);
}

} // namespace Zum
