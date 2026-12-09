//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Erased server saga reference shared by operation factories and callers.

#ifndef zumd_saga_HH
#define zumd_saga_HH

#include <zof/ZdbSaga.hh>

namespace Zum {

struct DB;
using SagaFn = Zdb_::SagaCompleteFn;
using SagaRef = ZmRef<ZdbAnySaga>;

Zdb_::SagaDef enrollmentDef();
Zdb_::SagaDef credentialAddDef();
Zdb_::SagaDef recoveryStartDef();
Zdb_::SagaDef recoveryEnrollDef();
Zdb_::SagaDef codeFamilyDef();
Zdb_::SagaDef appEnrollmentDef();
Zdb_::SagaDef externalProjectionDef();
Zdb_::SagaDef appActionAddDef();
Zdb_::SagaDef assignmentChangeDef();
Zdb_::SagaDef roleDeleteDef();
Zdb_::SagaDef catalogPublishDef();
Zdb_::SagaDef assignmentAddDef();
Zdb_::SagaDef roleEditDef();
Zdb_::SagaDef actionEditDef();
Zdb_::SagaDef appChangeDef();
Zdb_::SagaDef userEditDef();
Zdb_::SagaDef credEditDef();
Zdb_::SagaDef providerEditDef();
Zdb_::SagaDef clientEditDef();
Zdb_::SagaDef keyRetireDef();
Zdb_::SagaDef clientAccessStateDef();
Zdb_::SagaDef adminAccessStateDef();
Zdb_::SagaDef roleMapDeleteDef();
Zdb_::SagaDef roleMapPutDef();
Zdb_::SagaDef policyPutDef();
Zdb_::SagaDef clientAccessPutDef();
Zdb_::SagaDef adminAccessPutDef();
Zdb_::SagaDef providerAddDef();
Zdb_::SagaDef roleAddDef();
Zdb_::SagaDef userInviteDef();
Zdb_::SagaDef clientAddDef();
Zdb_::SagaDef keyAddDef();
Zdb_::SagaDef revokeDef();
Zdb_::SagaDef grantCleanupDef();
Zdb_::SagaDef sessionCleanupDef();
Zdb_::SagaDef refreshCleanupDef();
Zdb_::SagaDef appCleanupDef();
Zdb_::SagaDef consentCodeDef();
Zdb_::SagaDef keyBindingDef();
Zdb_::SagaDef secretRekeyDef();
Zdb_::SagaDef ssfDeliveryAddDef();

} // namespace Zum

#endif /* zumd_saga_HH */
