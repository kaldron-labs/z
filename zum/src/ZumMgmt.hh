//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// remote management operation and permission catalog

#ifndef ZumMgmt_HH
#define ZumMgmt_HH

#ifndef ZumLib_HH
#include <zof/ZumLib.hh>
#endif

#include <zof/ZumTypes.hh>

#include <zof/ZtString.hh>
#include <zof/ZtArray.hh>

#include <zof/ZfJSON.hh>

#include <zof/ZhttpCore.hh>

namespace Zum {

ZuDerive(MgmtString, ZtString<ZtStringHeapID<"Zum.MgmtString">>);

struct CatalogAction {
  String label;
  String name;
};
ZfStruct(, (CatalogAction, JSON),
  (label,		(Opt),		String),
  (name,		(Required),	String));
ZuDerive(CatalogActionVec, (ZtArray<CatalogAction,
  ZtArrayHeapID<"Zum.Catalog.Actions">>));

struct CatalogRole {
  StringVec actions;
  String label;
  String name;
};
ZfStruct(, (CatalogRole, JSON),
  (actions,		(Required),	StringVec),
  (label,		(Opt),		String),
  (name,		(Required),	String));
ZuDerive(CatalogRoleVec, (ZtArray<CatalogRole,
  ZtArrayHeapID<"Zum.Catalog.Roles">>));

struct CatalogClient {
  String id;
  String label;
  String profile;
  StringVec redirectURIs;
  uint8_t grants = 0;
  bool refreshAllowed = false;
  StringVec identityScopes;
  StringVec roles;
};
ZfStruct(, (CatalogClient, JSON),
  (id,		(Required),						String),
  (label,		(Opt),						String),
  (profile,		(Required),					String),
  (redirectURIs,	(Name<"redirect_uris">, Opt),			StringVec),
  (grants,		(Flags<ClientGrant::Map>,
    JSON::String<ClientGrant::Fmt>, Opt),			UInt8),
  (refreshAllowed,	(Name<"refresh_allowed">, Opt),			Bool),
  (identityScopes,	(Name<"identity_scopes">, Opt),			StringVec),
  (roles,		(Opt),						StringVec));
ZuDerive(CatalogClientVec, (ZtArray<CatalogClient,
  ZtArrayHeapID<"Zum.Catalog.Clients">>));

struct CatalogData {
  CatalogActionVec actions;
  CatalogRoleVec roles;
  CatalogClientVec clients;
};
ZfStruct(, (CatalogData, JSON),
  (actions,		(Required),	UDTVec),
  (roles,		(Required),	UDTVec),
  (clients,		(Opt),		UDTVec));

struct SSFRegistration {
  String receiverID;
  String deliveryURL;
  String callbackAuth;
  uint32_t expiresIn = 300;
};
ZfStruct(, (SSFRegistration, JSON),
  (receiverID, (Name<"receiver_id">, Required),			String),
  (deliveryURL, (Name<"delivery_url">, Required),		String),
  (callbackAuth, (Name<"callback_auth">, Required),		String),
  (expiresIn, (Name<"expires_in">),			UInt32));
struct SSFLease {
  uint32_t expiresIn = 0;
  int64_t expires = 0;
};
ZfStruct(, (SSFLease, JSON),
  (expiresIn, (Name<"expires_in">),		UInt32),
  (expires,,					Int64));

// One operation per remote management call. These values
// are the built-in action IDs as well as management request identities.
// Query accepts an exact key or bounded pagination; there is no separate
// Read permission. Lifecycle changes use named operations, not row writes.
ZtEnumNS(ZumAPI, MgmtOp, int16_t,
  issuerQuery, operationQuery,
  appQuery, appEnroll, appUpdate, appState,
  userQuery, userInvite, userUpdate, userState, userRecover,
  credentialQuery, credentialUpdate, credentialState,
  assignmentQuery, assignmentAdd, assignmentRoles, assignmentState,
  actionQuery, actionAdd, actionState,
  roleQuery, roleAdd, roleUpdate, roleActions, roleState, roleDelete,
  clientQuery, clientAdd, clientUpdate, clientState, clientSecretRotate,
  clientAccessQuery, clientAccessSet, clientAccessState,
  adminAccessQuery, adminAccessSet, adminAccessState,
  providerQuery, providerAdd, providerUpdate, providerState,
  authPolicyQuery, authPolicySet,
  roleMapQuery, roleMapSet, roleMapDelete,
  identityQuery, evidenceQuery,
  sessionQuery, sessionRevoke,
  consentQuery, consentRevoke,
  grantQuery, grantRevoke, grantCleanup,
  signKeyQuery, signKeyAdd, signKeyRetire,
  catalogPublish, ssfRegister);

// Invalid request IDs must not resolve to a usable permission name.
inline MgmtString managementAction(int op)
{
  if (unsigned(op) >= MgmtOp::N) return {};
  MgmtString name{"Zum."};
  name << MgmtOp::name(op);
  return name;
}

namespace CoreAction {
  enum { N = MgmtOp::N };
}

inline MgmtString coreAction(uint32_t id) { return managementAction(id); }

struct MgmtRoute {
  int16_t		op = -1;
  Zhttp::Method::T	method = Zhttp::Method::GET;
  const char		*path = nullptr;
};

// The route registry is intentionally immutable and pointer-stable: the
// public API returns records by address and the runtime router walks the same
// records when constructing its dispatch graph. It is the sole source used by
// daemon dispatch and administrative clients.
ZumAPI const MgmtRoute *managementRoute(int op);
ZumAPI int managementOperation(Zhttp::Method::T, ZuCSpan path);
ZumAPI MgmtString managementAllow(ZuCSpan path);
ZumAPI bool managementNeedsIdempotency(int op);
// Mutating management operations emit outcome events through ZiLog.
ZumAPI bool managementAudited(int op);

} // namespace Zum

#endif /* ZumMgmt_HH */
