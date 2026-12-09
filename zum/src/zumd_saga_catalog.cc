//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_db.hh>

namespace Zum {

Zdb_::SagaDefs sagaDefs()
{
  return {
    enrollmentDef(), credentialAddDef(), recoveryStartDef(), recoveryEnrollDef(),
    codeFamilyDef(), appEnrollmentDef(), externalProjectionDef(), appActionAddDef(),
    assignmentChangeDef(), roleDeleteDef(), catalogPublishDef(), assignmentAddDef(),
    roleEditDef(), actionEditDef(), appChangeDef(), userEditDef(), credEditDef(),
    providerEditDef(), clientEditDef(), keyRetireDef(), clientAccessStateDef(),
    adminAccessStateDef(), roleMapDeleteDef(), roleMapPutDef(), policyPutDef(),
    clientAccessPutDef(), adminAccessPutDef(), providerAddDef(), roleAddDef(),
    userInviteDef(), clientAddDef(), keyAddDef(), revokeDef(), grantCleanupDef(),
    sessionCleanupDef(), refreshCleanupDef(), appCleanupDef(), consentCodeDef(),
    keyBindingDef(), secretRekeyDef(), ssfDeliveryAddDef()
  };
}

void sagaInit(DB *db)
{
  db->sagas(sagaDefs());
}

} // namespace Zum
