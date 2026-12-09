//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_tables_HH
#define zumd_tables_HH

namespace Zum {

struct DB;

void registerIssuer(DB *);
void registerApp(DB *);
void registerUser(DB *);
void registerCred(DB *);
void registerAssignment(DB *);
void registerAction(DB *);
void registerRole(DB *);
void registerClient(DB *);
void registerClientAccess(DB *);
void registerAdminAccess(DB *);
void registerProvider(DB *);
void registerAuthPolicy(DB *);
void registerExtIdentity(DB *);
void registerRoleMap(DB *);
void registerEvidence(DB *);
void registerSession(DB *);
void registerConsent(DB *);
void registerGrant(DB *);
void registerRefresh(DB *);
void registerSignKey(DB *);
void registerIdemRequest(DB *);
void registerSSFRx(DB *);
void registerSSFDelivery(DB *);

} // namespace Zum

#endif /* zumd_tables_HH */
