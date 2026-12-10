//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZumMgmt.hh>

#include <zof/ZuArray.hh>
#include <zof/ZuCmp.hh>

namespace Zum {

ZtEnumImplNS(MgmtOp);
ZtEnumImplNS(ClientGrant);

#define Zum_ROUTE(ID, METHOD, PATH) \
  {MgmtOp::ID, Zhttp::Method::METHOD, PATH}

static constexpr ZuArray<MgmtRoute, MgmtOp::N> routes{
  Zum_ROUTE(issuerQuery, GET, "/admin/issuer"),
  Zum_ROUTE(operationQuery, GET, "/admin/operations"),
  Zum_ROUTE(appQuery, GET, "/admin/apps"),
  Zum_ROUTE(appEnroll, POST, "/admin/apps"),
  Zum_ROUTE(appUpdate, PATCH, "/admin/apps/{app_id}"),
  Zum_ROUTE(appState, PUT, "/admin/apps/{app_id}/state"),
  Zum_ROUTE(userQuery, GET, "/admin/users"),
  Zum_ROUTE(userInvite, POST, "/admin/users"),
  Zum_ROUTE(userUpdate, PATCH, "/admin/users/{user_id}"),
  Zum_ROUTE(userState, PUT, "/admin/users/{user_id}/state"),
  Zum_ROUTE(userRecover, POST, "/admin/users/{user_id}/recover"),
  Zum_ROUTE(credentialQuery, GET, "/admin/credentials"),
  Zum_ROUTE(credentialUpdate, PATCH,
    "/admin/credentials/{credential_id}"),
  Zum_ROUTE(credentialState, PUT,
    "/admin/credentials/{credential_id}/state"),
  Zum_ROUTE(assignmentQuery, GET, "/admin/apps/{app_id}/assignments"),
  Zum_ROUTE(assignmentAdd, POST, "/admin/apps/{app_id}/assignments"),
  Zum_ROUTE(assignmentRoles, PUT,
    "/admin/apps/{app_id}/assignments/{user_id}/roles"),
  Zum_ROUTE(assignmentState, PUT,
    "/admin/apps/{app_id}/assignments/{user_id}/state"),
  Zum_ROUTE(actionQuery, GET, "/admin/apps/{app_id}/actions"),
  Zum_ROUTE(actionAdd, POST, "/admin/apps/{app_id}/actions"),
  Zum_ROUTE(actionState, PUT,
    "/admin/apps/{app_id}/actions/{action_id}/state"),
  Zum_ROUTE(roleQuery, GET, "/admin/apps/{app_id}/roles"),
  Zum_ROUTE(roleAdd, POST, "/admin/apps/{app_id}/roles"),
  Zum_ROUTE(roleUpdate, PATCH, "/admin/apps/{app_id}/roles/{role_id}"),
  Zum_ROUTE(roleActions, PUT,
    "/admin/apps/{app_id}/roles/{role_id}/actions"),
  Zum_ROUTE(roleState, PUT,
    "/admin/apps/{app_id}/roles/{role_id}/state"),
  Zum_ROUTE(roleDelete, DELETE, "/admin/apps/{app_id}/roles/{role_id}"),
  Zum_ROUTE(clientQuery, GET, "/admin/clients"),
  Zum_ROUTE(clientAdd, POST, "/admin/clients"),
  Zum_ROUTE(clientUpdate, PATCH, "/admin/clients/{client_id}"),
  Zum_ROUTE(clientState, PUT, "/admin/clients/{client_id}/state"),
  Zum_ROUTE(clientSecretRotate, POST,
    "/admin/clients/{client_id}/rotate-secret"),
  Zum_ROUTE(clientAccessQuery, GET,
    "/admin/apps/{app_id}/client-access"),
  Zum_ROUTE(clientAccessSet, PUT,
    "/admin/apps/{app_id}/client-access/{client_id}"),
  Zum_ROUTE(clientAccessState, PUT,
    "/admin/apps/{app_id}/client-access/{client_id}/state"),
  Zum_ROUTE(adminAccessQuery, GET,
    "/admin/apps/{app_id}/admin-access"),
  Zum_ROUTE(adminAccessSet, PUT,
    "/admin/apps/{app_id}/admin-access/{actor_kind}/{actor_id}"),
  Zum_ROUTE(adminAccessState, PUT,
    "/admin/apps/{app_id}/admin-access/{actor_kind}/{actor_id}/state"),
  Zum_ROUTE(providerQuery, GET, "/admin/providers"),
  Zum_ROUTE(providerAdd, POST, "/admin/providers"),
  Zum_ROUTE(providerUpdate, PATCH, "/admin/providers/{provider_id}"),
  Zum_ROUTE(providerState, PUT, "/admin/providers/{provider_id}/state"),
  Zum_ROUTE(authPolicyQuery, GET, "/admin/auth-policies"),
  Zum_ROUTE(authPolicySet, PUT, "/admin/apps/{app_id}/auth-policy"),
  Zum_ROUTE(roleMapQuery, GET,
    "/admin/apps/{app_id}/role-mappings"),
  Zum_ROUTE(roleMapSet, PUT,
    "/admin/apps/{app_id}/role-mappings/{provider_id}/{value_key}"),
  Zum_ROUTE(roleMapDelete, DELETE,
    "/admin/apps/{app_id}/role-mappings/{provider_id}/{value_key}"),
  Zum_ROUTE(identityQuery, GET, "/admin/identities"),
  Zum_ROUTE(evidenceQuery, GET, "/admin/evidence"),
  Zum_ROUTE(sessionQuery, GET, "/admin/sessions"),
  Zum_ROUTE(sessionRevoke, POST, "/admin/sessions/revoke"),
  Zum_ROUTE(consentQuery, GET, "/admin/consents"),
  Zum_ROUTE(consentRevoke, POST, "/admin/consents/revoke"),
  Zum_ROUTE(grantQuery, GET, "/admin/grants"),
  Zum_ROUTE(grantRevoke, POST, "/admin/grants/revoke"),
  Zum_ROUTE(grantCleanup, POST, "/admin/grants/cleanup"),
  Zum_ROUTE(signKeyQuery, GET, "/admin/signing-keys"),
  Zum_ROUTE(signKeyAdd, POST, "/admin/signing-keys"),
  Zum_ROUTE(signKeyRetire, POST,
    "/admin/signing-keys/{key_id}/retire"),
  Zum_ROUTE(catalogPublish, PUT, "/admin/apps/{app_id}/catalog"),
  Zum_ROUTE(ssfRegister, POST, "/admin/apps/{app_id}/ssf")
};

#undef Zum_ROUTE

ZuAssert(routes.length() == MgmtOp::N);

static bool pathComponent(ZuCSpan &path, ZuCSpan &component)
{
  if (!path || path[0] != '/') return false;
  path.offset(1);
  if (!path) return false;
  auto delimiter = path.find<"/">();
  component = path;
  if (delimiter < 0) {
    path = {};
  } else {
    component.trunc(unsigned(delimiter));
    path.offset(unsigned(delimiter));
  }
  return bool(component);
}

static bool routeMatches(const MgmtRoute &route, ZuCSpan requestPath)
{
  ZuCSpan routePath{route.path};
  auto query = requestPath.find<"?">();
  if (query >= 0) requestPath.trunc(unsigned(query));
  ZuCSpan routeComponent;
  ZuCSpan requestComponent;
  if (!pathComponent(routePath, routeComponent) ||
      routeComponent != "admin") return false;

  // The management API accepts both /admin/... and /... paths for the
  // existing daemon clients. The route catalog keeps the canonical form.
  if (requestPath) {
    auto saved = requestPath;
    if (!pathComponent(saved, requestComponent)) return false;
    if (requestComponent == "admin") requestPath = saved;
  }

  while (routePath || requestPath) {
    if (!pathComponent(routePath, routeComponent) ||
        !pathComponent(requestPath, requestComponent)) return false;
    bool wildcard = routeComponent.length() > 2 &&
      routeComponent[0] == '{' &&
      routeComponent[routeComponent.length() - 1] == '}';
    if (!wildcard && routeComponent != requestComponent) return false;
  }
  return true;
}

const MgmtRoute *managementRoute(int op)
{
  if (unsigned(op) >= MgmtOp::N || routes[op].op != op) return nullptr;
  return &routes[op];
}

int managementOperation(Zhttp::Method::T method, ZuCSpan path)
{
  if (unsigned(method) >= Zhttp::Method::N) return -1;
  for (const auto &route: routes)
    if (route.path && route.method == method && routeMatches(route, path))
      return route.op;
  return -1;
}

MgmtString managementAllow(ZuCSpan path)
{
  MgmtString allow;
  for (const auto &route: routes) {
    if (!route.path || !routeMatches(route, path)) continue;
    auto method = route.method;
    bool present = false;
    for (const auto &prior: routes) {
      if (prior.path && prior.method == method &&
	  routeMatches(prior, path) && prior.op < route.op) {
	present = true;
	break;
      }
    }
    if (present) continue;
    if (allow) allow << ", ";
    allow << Zhttp::Method::name(method);
  }
  return allow;
}

bool managementNeedsIdempotency(int op)
{
  switch (op) {
    case MgmtOp::appEnroll:
    case MgmtOp::userInvite:
    case MgmtOp::userRecover:
    case MgmtOp::assignmentAdd:
    case MgmtOp::actionAdd:
    case MgmtOp::roleAdd:
    case MgmtOp::roleDelete:
    case MgmtOp::clientAdd:
    case MgmtOp::clientSecretRotate:
    case MgmtOp::providerAdd:
    case MgmtOp::sessionRevoke:
    case MgmtOp::consentRevoke:
    case MgmtOp::grantRevoke:
    case MgmtOp::grantCleanup:
    case MgmtOp::signKeyAdd:
    case MgmtOp::signKeyRetire:
    case MgmtOp::catalogPublish:
      return true;
    default:
      return false;
  }
}

bool managementAudited(int op)
{
  const auto *route = managementRoute(op);
  return route && route->method != Zhttp::Method::GET;
}

} // namespace Zum
