//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "zumd_daemon.hh"
#include <zlib/ZiMultiplex.hh>
#include <zlib/ZtlsSec.hh>
#include <zlib/zumd_saga_admin_ops.hh>
#include <zlib/zumd_db.hh>
#include <zlib/zumd_key_db.hh>
#include <zlib/zumd_saga_app_cleanup.hh>
#include <zlib/zumd_saga_app_enrollment.hh>
#include <zlib/zumd_saga_assignment_add.hh>
#include <zlib/zumd_saga_assignment_change.hh>
#include <zlib/zumd_saga_app_action_add.hh>
#include <zlib/zumd_saga_app_change.hh>
#include <zlib/zumd_saga_user_edit.hh>
#include <zlib/zumd_saga_cred_edit.hh>
#include <zlib/zumd_saga_provider_edit.hh>
#include <zlib/zumd_saga_client_edit.hh>
#include <zlib/zumd_saga_key_retire.hh>
#include <zlib/zumd_saga_client_access_state.hh>
#include <zlib/zumd_saga_admin_access_state.hh>
#include <zlib/zumd_saga_policy_put.hh>
#include <zlib/zumd_saga_client_access_put.hh>
#include <zlib/zumd_saga_admin_access_put.hh>
#include <zlib/zumd_saga_provider_add.hh>
#include <zlib/zumd_saga_user_invite.hh>
#include <zlib/zumd_saga_client_add.hh>
#include <zlib/zumd_saga_key_add.hh>
#include <zlib/zumd_saga_role_edit.hh>
#include <zlib/zumd_saga_action_edit.hh>
#include <zlib/zumd_saga_role_add.hh>
#include <zlib/zumd_saga_role_map_delete.hh>
#include <zlib/zumd_saga_role_map_put.hh>
#include <zlib/zumd_saga_catalog_publish.hh>
#include <zlib/zumd_saga_grant_cleanup.hh>
#include <zlib/zumd_saga_image.hh>
#include <zlib/zumd_saga_refresh_cleanup.hh>
#include <zlib/zumd_saga_revoke.hh>
#include <zlib/zumd_saga_session_cleanup.hh>

#include <zlib/zumd_admin.hh>
#include <zlib/ZuArray.hh>
#include <zlib/ZuBase64URL.hh>
#include <zlib/ZuCmp.hh>
#include <zlib/ZuDerive.hh>
#include <zlib/ZuMatcher.hh>
#include <zlib/ZmBlock.hh>
#include <zlib/ZmRBTree.hh>
#include <zlib/ZfJSON.hh>
#include <zlib/ZfURI.hh>
#include <zlib/ZhttpURL.hh>
#include <zlib/ZtlsHMAC.hh>
#include <zlib/ZtlsMD.hh>

namespace Zum {

// Catalog limits bound validation work and the size of the published
// manifest independently from the transport JSON ceiling.
namespace CatalogLimit {
  enum {
    Actions = 1024,
    Roles = 256,
    Clients = 256,
    RoleActions = 1024,
    ClientRedirects = 256,
    ClientRoles = 256,
    TotalItems = 4096
  };
}

struct CatalogName {
  ZuCSpan name;
  unsigned index = 0;
  CatalogName(ZuCSpan name_, unsigned index_) :
    name{name_}, index{index_} { }
};
static ZuCSpan catalogName(const CatalogName &item)
{
  return item.name;
}
ZmRBTreeDerive(CatalogNames, CatalogName,
  ZmRBTreeKey<catalogName, ZmRBTreeUnique<true,
    ZmRBTreeHeapID<"Zum.Catalog.Lookup">>>);

// 144 bits yields a compact 24-character public identifier; confidential
// client secrets use 256 bits.  Enrollment draws both in one RNG call.
enum {
  ClientIDEntropySize = 18,
  ClientSecretEntropySize = 32,
  ClientCredentialEntropySize =
    ClientIDEntropySize + ClientSecretEntropySize
};

static AdminResult adminErrorResult(
  unsigned status, ZuCSpan error, ZuCSpan message);
template <typename Record>
static AdminResult adminItemResult(const Record &, unsigned, StringVec = {});

// Admission and completion must use the same decision.

template <typename T, typename = void>
struct HasVersion : public ZuFalse { };
template <typename T>
struct HasVersion<T, decltype((void)ZuDeclVal<T>().version)> : public ZuTrue { };
template <typename T, typename = void>
struct HasOwner : public ZuFalse { };
template <typename T>
struct HasOwner<T, decltype((void)ZuDeclVal<T>().owner)> : public ZuTrue { };

static String rowETag(uint64_t);

struct AdminError {
  String error;
  String message;
  String correlationID;
};
ZfStruct(, (AdminError, JSON),
  (error,		(Required),					String),
  (message,		(Required),					String),
  (correlationID,	(JSON::ID<"correlation_id">, Required),		String));
struct AdminETagItem { String etag; };
ZfStruct(, (AdminETagItem, JSON),
  (etag,		(Required),	String));
struct AdminETagReply { AdminETagItem item; };
ZfStruct(, (AdminETagReply, JSON),
  (item,		(Required),	UDT));
struct AdminAssignmentItem {
  AppID appID = 0;
  UserID userID = 0;
  String etag;
};
ZfStruct(, (AdminAssignmentItem, JSON),
  (appID,		(JSON::ID<"app_id">, JSON::String<>, Required),		UInt64),
  (userID,		(JSON::ID<"user_id">, JSON::String<>, Required),	UInt64),
  (etag,		(Required),						String));
struct AdminAssignmentReply { AdminAssignmentItem item; };
ZfStruct(, (AdminAssignmentReply, JSON),
  (item,		(Required),	UDT));
struct AdminRemovedItem { uint32_t removed = 0; };
ZfStruct(, (AdminRemovedItem, JSON),
  (removed,		(Required),	UInt32));
struct AdminRevokedItem { uint32_t revoked = 0; };
ZfStruct(, (AdminRevokedItem, JSON),
  (revoked,		(Required),	UInt32));
struct AdminRemovedReply { AdminRemovedItem item; };
ZfStruct(, (AdminRemovedReply, JSON),
  (item,		(Required),	UDT));
struct AdminRevokedReply { AdminRevokedItem item; };
ZfStruct(, (AdminRevokedReply, JSON),
  (item,		(Required),	UDT));
struct AdminActionItem { ActionID id = 0; String etag; };
ZfStruct(, (AdminActionItem, JSON),
  (id,		(Required),		UInt32),
  (etag,		(Required),	String));
struct AdminActionReply { AdminActionItem item; };
ZfStruct(, (AdminActionReply, JSON),
  (item,		(Required),	UDT));
struct AdminEnrollItem {
  AppID appID = 0;
  String clientID;
  String clientSecret;
  String issuer;
  String etag;
};
ZfStruct(, (AdminEnrollItem, JSON),
  (appID,		(JSON::ID<"app_id">, JSON::String<>, Required),		UInt64),
  (clientID,		(JSON::ID<"client_id">, Required),			String),
  (clientSecret,	(JSON::ID<"client_secret">, JSON::Opt),			String),
  (issuer,		(Required),						String),
  (etag,		(Required),						String));
struct AdminEnrollReply { AdminEnrollItem item; };
ZfStruct(, (AdminEnrollReply, JSON),
  (item,		(Required),	UDT));
using AdminJSON = ZfJSON::Union<>;
struct AdminNullReply { AdminJSON item; };
ZfStruct(, (AdminNullReply, JSON),
  (item,		(Required),	UDT));
ZuDerive(AdminJSONArray,
  (ZtArray<AdminJSON, ZtArrayHeapID<"Zum.Admin.JSON">>));
struct AdminJSONVec : public AdminJSONArray {
  ZuDerive_(AdminJSONVec, AdminJSONArray);
  friend ZfJSON::AsArray<ZfFieldTC::UDT> ZfJSON_Fmt(AdminJSONVec *);
};
struct AdminItemsReply {
  AdminJSONVec items;
  String nextCursor;
};
ZfStruct(, (AdminItemsReply, JSON),
  (items,		(Required),				UDT),
  (nextCursor,	(JSON::ID<"next_cursor">, JSON::Opt),		String));
struct AdminCatalogItem { AppID appID = 0; uint64_t revision = 0; String etag; };
ZfStruct(, (AdminCatalogItem, JSON),
  (appID,		(JSON::ID<"app_id">, JSON::String<>, Required),		UInt64),
  (revision,		(JSON::String<>, Required),				UInt64),
  (etag,		(Required),						String));
struct AdminCatalogReply { AdminCatalogItem item; };
ZfStruct(, (AdminCatalogReply, JSON),
  (item,		(Required),	UDT));
struct AdminIssuerItem {
  String id;
  uint32_t schemaVersion = 0;
  AppID coreAppID = 0;
  String bootstrapPhase;
};
ZfStruct(, (AdminIssuerItem, JSON),
  (id,		(Required),							String),
  (schemaVersion,	(JSON::ID<"schema_version">, Required),			UInt32),
  (coreAppID,	(JSON::ID<"core_app_id">, JSON::String<>, Required),		UInt64),
  (bootstrapPhase,	(JSON::ID<"bootstrap_phase">, Required),		String));
ZuDerive(AdminIssuerArray, (ZtArray<AdminIssuerItem,
  ZtArrayHeapID<"Zum.Admin.Issuers">>));
struct AdminIssuerVec : public AdminIssuerArray {
  ZuDerive_(AdminIssuerVec, AdminIssuerArray);
  friend ZfJSON::AsArray<ZfFieldTC::UDT> ZfJSON_Fmt(AdminIssuerVec *);
};
struct AdminIssuerReply { AdminIssuerVec items; };
ZfStruct(, (AdminIssuerReply, JSON),
  (items,		(Required),	UDT));
struct AdminOperationItem {
  unsigned id = 0;
  String name;
  String action;
  String method;
  String path;
};
ZfStruct(, (AdminOperationItem, JSON),
  (id,		(Required),		UInt32),
  (name,		(Required),	String),
  (action,		(Required),	String),
  (method,		(Required),	String),
  (path,		(Required),	String));
ZuDerive(AdminOperationArray, (ZtArray<AdminOperationItem,
  ZtArrayHeapID<"Zum.Admin.Operations">>));
struct AdminOperationVec : public AdminOperationArray {
  ZuDerive_(AdminOperationVec, AdminOperationArray);
  friend ZfJSON::AsArray<ZfFieldTC::UDT> ZfJSON_Fmt(AdminOperationVec *);
};
struct AdminOperationsReply {
  AdminOperationVec items;
  String nextCursor;
};
ZfStruct(, (AdminOperationsReply, JSON),
  (items,		(Required),				UDT),
  (nextCursor,	(JSON::ID<"next_cursor">, JSON::Opt),		String));
struct AdminRecoveryItem { UserID id = 0; String recoveryURL; };
ZfStruct(, (AdminRecoveryItem, JSON),
  (id,		(JSON::String<>, Required),			UInt64),
  (recoveryURL,	(JSON::ID<"recovery_url">, Required),		String));
struct AdminRecoveryReply { AdminRecoveryItem item; };
ZfStruct(, (AdminRecoveryReply, JSON),
  (item,		(Required),	UDT));
struct AdminIdem {
  String operationID;
  String status;
  StringVec resultIDs;
};
ZfStruct(, (AdminIdem, JSON),
  (operationID,	(JSON::ID<"operation_id">, Required),		String),
  (status,		(Required),				String),
  (resultIDs,	(JSON::ID<"result_ids">, JSON::Opt),		StringVec));
struct StateInput { String state; };
ZfStruct(, (StateInput, JSON),
  (state,		(Required),	String));

template <typename T>
static String adminJSON(T value)
{
  String json;
  ZfJSON::save(json, value);
  return json;
}

static ZfJSON::AnyNode *adminJSONField(
    const ZfJSON::AnyNode *object, ZuCSpan name)
{
  if (!object || !object->has<ZfJSON::AnyNode::Object>()) return nullptr;
  for (auto &field: object->data<ZfJSON::AnyNode::Object>())
    if (field.p<0>() == name) return field.p<1>();
  return nullptr;
}

static bool adminJSONParse(
    String &source, ZuPtr<ZfJSON::AnyNode> &owner, AdminJSON &json)
{
  if (!source.mutable_()) source.length(source.length());
  auto parsed = ZfJSON::scan(source.span());
  if (parsed.p<0>() != int(source.length()) || !parsed.p<1>() ||
      !parsed.p<1>()->has<ZfJSON::AnyNode::Array>()) return false;
  auto &roots = parsed.p<1>()->data<ZfJSON::AnyNode::Array>();
  if (roots.length() != 1) return false;
  owner = ZuMv(roots[0]);
  json = static_cast<const ZfJSON::AnyNode *>(owner.ptr());
  return true;
}

static bool adminJSONAddString(
    ZfJSON::AnyNode *object, ZuCSpan name, ZuSpan<char> value)
{
  if (!object || !object->has<ZfJSON::AnyNode::Object>() ||
      adminJSONField(object, name)) return false;
  object->data<ZfJSON::AnyNode::Object>().push(ZfJSON::AnyNode::Field{
    name, new ZfJSON::Node<ZfJSON::AnyNode::String>{value}});
  return true;
}

template <typename Record>
static String adminPublicJSON(const Record &record)
{
  String json;
  ZfJSON::AsObject::Handler<Record, ZuFacet::JSON>::
    template save<PublicField>(json, record);
  return json;
}

struct AdminEncoded {
  String json;
  String etag;
};
ZuDerive(AdminEncodedVec, (ZtArray<AdminEncoded,
  ZtArrayHeapID<"Zum.Admin.Encoded">>));
ZuDerive(AdminJSONOwners, (ZtArray<ZuPtr<ZfJSON::AnyNode>,
  ZtArrayHeapID<"Zum.Admin.JSONOwners">>));

static bool adminItemsJSON(
    AdminEncodedVec &encoded, String nextCursor, String &body)
{
  AdminJSONOwners owners;
  AdminJSONVec items;
  for (auto &value: encoded) {
    ZuPtr<ZfJSON::AnyNode> owner;
    AdminJSON item;
    if (!adminJSONParse(value.json, owner, item) ||
	(value.etag && !adminJSONAddString(owner, "etag", value.etag.span())))
      return false;
    owners.push(ZuMv(owner));
    items.push(ZuMv(item));
  }
  ZfJSON::save(body, AdminItemsReply{ZuMv(items), ZuMv(nextCursor)});
  return true;
}

static bool adminAddItemString(AdminResult &result, ZuCSpan name, ZuCSpan value)
{
  String stored{value};
  ZuPtr<ZfJSON::AnyNode> owner;
  AdminJSON json;
  if (!adminJSONParse(result.body, owner, json) ||
      !adminJSONAddString(adminJSONField(owner, "item"), name, stored.span()))
    return false;
  String body;
  ZfJSON::save(body, json);
  result.body = ZuMv(body);
  return true;
}

struct NameInput {
  String name;
  String label;
};
ZfStruct(, (NameInput, JSON),
  (name,	(Required),	String),
  (label,	(JSON::Opt),	String));

struct UserInput {
  String name;
  String profile;
  String email;
};
ZfStruct(, (UserInput, JSON),
  (name,	(Required),	String),
  (profile,	(JSON::Opt),	String),
  (email,	(JSON::Opt),	String));

struct AppInput {
  String name;
  String label;
  String clientType;
  StringVec redirectURIs;
  String audience;
};
ZfStruct(, (AppInput, JSON),
  (name,		(Required),					String),
  (label,		(JSON::Opt),					String),
  (clientType,	(JSON::ID<"client_type">, JSON::Opt),			String),
  (redirectURIs,	(JSON::ID<"redirect_uris">, JSON::Opt),		StringVec),
  (audience,	(JSON::Opt),						String));

struct AssignmentInput {
  UserID userID = 0;
  IDVec roleIDs;
};
ZfStruct(, (AssignmentInput, JSON),
  (userID,	(JSON::ID<"user_id">, Required, JSON::String<>),	UInt64),
  (roleIDs,	(JSON::ID<"role_ids">, JSON::Opt, JSON::String<>),	UInt64Vec));

struct RolesInput {
  IDVec roleIDs;
};
ZfStruct(, (RolesInput, JSON),
  (roleIDs,	(JSON::ID<"role_ids">, Required, JSON::String<>),	UInt64Vec));

struct ActionsInput {
  ActionIDVec actionIDs;
};
ZfStruct(, (ActionsInput, JSON),
  (actionIDs,	(JSON::ID<"action_ids">, Required),		UInt32Vec));

struct RotateInput {
  uint32_t overlapSeconds = 0;
};
ZfStruct(, (RotateInput, JSON),
  (overlapSeconds,	(JSON::ID<"overlap_seconds">, JSON::Opt),	UInt32));

struct ClientInput {
  String id;
  AppID appID = 0;
  String label;
  String profile;
  StringVec redirectURIs;
  uint8_t grants = 0;
  bool refreshAllowed = false;
  StringVec identityScopes;
};
ZfStruct(, (ClientInput, JSON),
  (id,			(JSON::Opt),					String),
  (appID,		(JSON::ID<"app_id">, Required, JSON::String<>),	UInt64),
  (label,		(JSON::Opt),					String),
  (profile,		(Required),					String),
  (redirectURIs,	(JSON::ID<"redirect_uris">, JSON::Opt),		StringVec),
  (grants,		(Flags<ClientGrant::Map>,
    JSON::String<ClientGrant::Fmt>, JSON::Opt),				UInt8),
  (refreshAllowed,	(JSON::ID<"refresh_allowed">, JSON::Opt),	Bool),
  (identityScopes,	(JSON::ID<"identity_scopes">, JSON::Opt),	StringVec));

struct ClientUpdateInput {
  String label;
  StringVec redirectURIs;
  uint8_t grants = 0;
  StringVec identityScopes;
};
struct ClientUpdateFields {
  using Keys = ZuStringTL<"label", "redirect_uris", "grants", "identity_scopes">;
};
ZfStruct(, (ClientUpdateInput, JSON),
  (label,		(JSON::Opt),					String),
  (redirectURIs,	(JSON::ID<"redirect_uris">, JSON::Opt),		StringVec),
  (grants,		(Flags<ClientGrant::Map>,
    JSON::String<ClientGrant::Fmt>, JSON::Opt),				UInt8),
  (identityScopes,	(JSON::ID<"identity_scopes">, JSON::Opt),	StringVec));

struct ClientAccessInput {
  IDVec roleIDs;
};
ZfStruct(, (ClientAccessInput, JSON),
  (roleIDs,		(JSON::ID<"role_ids">, Required, JSON::String<>),	UInt64Vec));

struct AdminAccessInput {
  ActionIDVec operationIDs;
  IDVec roleIDs;
};
ZfStruct(, (AdminAccessInput, JSON),
  (operationIDs,	(JSON::ID<"operation_ids">, Required),			UInt32Vec),
  (roleIDs,		(JSON::ID<"role_ids">, Required, JSON::String<>),	UInt64Vec));

struct ProviderInput {
  String name;
  String issuer;
  String clientID;
  String clientSecret;
  StringVec scopes;
  String roleClaim;
  String claimSource;
};
ZfStruct(, (ProviderInput, JSON),
  (name,		(Required),					String),
  (issuer,		(Required),					String),
  (clientID,		(JSON::ID<"client_id">, Required),		String),
  (clientSecret,	(JSON::ID<"client_secret">, JSON::Opt),		String),
  (scopes,		(Required),					StringVec),
  (roleClaim,	(JSON::ID<"role_claim">, Required),			String),
  (claimSource,	(JSON::ID<"claim_source">, Required),			String));

struct ProviderUpdateInput {
  String issuer;
  String clientID;
  String clientSecret;
  StringVec scopes;
  String roleClaim;
  String claimSource;
};
struct ProviderUpdateFields {
  using Keys = ZuStringTL<"issuer", "client_id", "client_secret", "scopes",
    "role_claim", "claim_source">;
};
ZfStruct(, (ProviderUpdateInput, JSON),
  (issuer,		(JSON::Opt),					String),
  (clientID,		(JSON::ID<"client_id">, JSON::Opt),		String),
  (clientSecret,	(JSON::ID<"client_secret">, JSON::Opt),		String),
  (scopes,		(JSON::Opt),					StringVec),
  (roleClaim,	(JSON::ID<"role_claim">, JSON::Opt),			String),
  (claimSource,	(JSON::ID<"claim_source">, JSON::Opt),			String));

struct AuthPolicyInput {
  ProviderID providerID = 0;
  bool localFirst = true;
  String eligibilityMode;
  String eligibilityClaim;
  StringVec eligibilityValues;
  uint32_t assignmentMaxAge = 0;
  uint32_t sessionIdle = 1800;
  uint32_t sessionAbsolute = 43200;
  uint32_t tokenLifetime = 300;
  String consentPolicy;
  String state;
};
ZfStruct(, (AuthPolicyInput, JSON),
  (providerID,		(JSON::ID<"provider_id">, JSON::Opt, JSON::String<>),	UInt64),
  (localFirst,		(JSON::ID<"local_first">, Required),			Bool),
  (eligibilityMode,	(JSON::ID<"eligibility_mode">, Required),		String),
  (eligibilityClaim,	(JSON::ID<"eligibility_claim">, JSON::Opt),		String),
  (eligibilityValues,	(JSON::ID<"eligibility_values">, JSON::Opt),		StringVec),
  (assignmentMaxAge,	(JSON::ID<"assignment_max_age">, Required),		UInt32),
  (sessionIdle,		(JSON::ID<"session_idle">, Required),			UInt32),
  (sessionAbsolute,	(JSON::ID<"session_absolute">, Required),		UInt32),
  (tokenLifetime,	(JSON::ID<"token_lifetime">, Required),			UInt32),
  (consentPolicy,	(JSON::ID<"consent_policy">, Required),			String),
  (state,		(JSON::Opt),						String));

struct RoleMapInput { RoleID roleID = 0; };
ZfStruct(, (RoleMapInput, JSON),
  (roleID,		(JSON::ID<"role_id">, Required, JSON::String<>),	UInt64));

struct SessionSelector {
  UserID userID = 0;
  uint32_t limit = 0;
};
ZfStruct(, (SessionSelector, JSON),
  (userID,		(JSON::ID<"user_id">, Required, JSON::String<>),	UInt64),
  (limit,		(Required),						UInt32));

struct ConsentSelector {
  UserID userID = 0;
  String clientID;
  AppID appID = 0;
  uint32_t limit = 0;
};
ZfStruct(, (ConsentSelector, JSON),
  (userID,		(JSON::ID<"user_id">, Required, JSON::String<>),	UInt64),
  (clientID,		(JSON::ID<"client_id">, JSON::Opt),			String),
  (appID,		(JSON::ID<"app_id">, JSON::Opt, JSON::String<>),	UInt64),
  (limit,		(Required),						UInt32));

struct GrantSelector {
  String id;
  UserID userID = 0;
  AppID appID = 0;
  uint32_t limit = 0;
};
ZfStruct(, (GrantSelector, JSON),
  (id,		(JSON::Opt),						String),
  (userID,	(JSON::ID<"user_id">, JSON::Opt, JSON::String<>),	UInt64),
  (appID,	(JSON::ID<"app_id">, JSON::Opt, JSON::String<>),	UInt64),
  (limit,	(Required),						UInt32));

struct CleanupInput {
  int64_t before = 0;
  uint32_t limit = 0;
};
ZfStruct(, (CleanupInput, JSON),
  (before,	(JSON::Opt),	Int64),
  (limit,	(Required),	UInt32));

struct SignKeyInput {
  AppID appID = 0;
  String id;
  String algorithm;
  String providerRef;
  String publicJwk;
  String privateMaterial;
  int64_t notBefore = 0;
};
ZfStruct(, (SignKeyInput, JSON),
  (appID,		(JSON::ID<"app_id">, JSON::String<>, Required),		UInt64),
  (id,		(Required),							String),
  (algorithm,	(Required),							String),
  (providerRef,	(JSON::ID<"provider_ref">, JSON::Opt),				String),
  (publicJwk,	(JSON::ID<"public_jwk">, Required),				String),
  (privateMaterial,	(JSON::ID<"private_material">, JSON::Opt),		String),
  (notBefore,	(JSON::ID<"not_before">, Required),				Int64));

struct RetireInput { int64_t retireAfter = 0; };
ZfStruct(, (RetireInput, JSON),
  (retireAfter,	(JSON::ID<"retire_after">, Required),		Int64));

struct CatalogInput {
  CatalogData catalog;
  uint64_t revision = 0;
  String digest;
};
ZfStruct(, (CatalogInput, JSON),
  (catalog,		(Required),			UDT),
  (revision,		(Required, JSON::String<>),	UInt64),
  (digest,		(Required),			String));

struct QueryInput {
  enum {
    ID, Name, Source, AppID_, UserID_, ClientID_, ProviderID_,
    ActorKind_, ActorID_, Value, KeyID, Issuer_, Subject, Operation,
    IdempotencyKey, Cursor, Limit, N
  };
  String id;
  String name;
  String source;
  String appID;
  String userID;
  String clientID;
  String providerID;
  String actorKind;
  String actorID;
  String value;
  String keyID;
  String issuer;
  String subject;
  String operation;
  String idempotence;
  String cursor;
  uint32_t limit = 100;
  uint32_t seen = 0;
};
struct QueryFields {
  using Keys = ZuStringTL<"id", "name", "source", "app_id", "user_id",
    "client_id", "provider_id", "actor_kind", "actor_id", "value",
    "key_id", "issuer", "subject", "operation", "idempotence",
    "cursor", "limit">;
};
ZfStruct(, (QueryInput, URI),
  (id,		(Mutable),				String),
  (name,	(Mutable),				String),
  (source,	(Mutable),				String),
  (appID,	(URI::ID<"app_id">, Mutable),		String),
  (userID,	(URI::ID<"user_id">, Mutable),		String),
  (clientID,	(URI::ID<"client_id">, Mutable),	String),
  (providerID,	(URI::ID<"provider_id">, Mutable),	String),
  (actorKind,	(URI::ID<"actor_kind">, Mutable),	String),
  (actorID,	(URI::ID<"actor_id">, Mutable),		String),
  (value,	(Mutable),				String),
  (keyID,	(URI::ID<"key_id">, Mutable),		String),
  (issuer,	(Mutable),				String),
  (subject,	(Mutable),				String),
  (operation,	(Mutable),				String),
  (idempotence,	(Mutable),				String),
  (cursor,	(Mutable),				String),
  (limit,	(Mutable),				UInt32));

// Require a complete framework parse and reject its null sentinel.
static bool adminUInt(ZuCSpan text, uint64_t &value)
{
  ZuBox<uint64_t> parsed;
  if (parsed.scan(text) != int(text.length()) ||
      ZuCmp<uint64_t>::null(parsed)) return false;
  value = parsed;
  return true;
}

static bool adminActorID(ActorKind::T kind, String &id)
{
  if (!id || id.find<"/">() >= 0) return false;
  switch (kind) {
    case ActorKind::User: {
      uint64_t userID;
      if (!adminUInt(id, userID) || !userID) return false;
      id.length(0);
      id << userID;
      return true;
    }
    case ActorKind::Client: return true;
    default: return false;
  }
}

static bool adminQueryInput(String raw, QueryInput &input)
{
  if (!raw) return true;
  constexpr auto matcher = ZuMatcher<QueryFields>();
  unsigned offset = 0;
  unsigned rawLength = raw.length();
  while (offset < rawLength) {
    auto tail = ZuCSpan{raw}.offset(offset);
    auto amp = tail.find<"&">();
    unsigned length = amp >= 0 ? unsigned(amp) : tail.length();
    if (!length) return false;
    ZuCSpan pair{tail.data(), length};
    auto equal = pair.find<"=">();
    if (equal < 0 || unsigned(equal) + 1 == pair.length()) return false;
    ZuCSpan key{pair.data(), equal >= 0 ? unsigned(equal) : pair.length()};
    int field = matcher.exact(key);
    if (field < 0 || input.seen & (1U<<field)) return false;
    input.seen |= 1U<<field;
    if (amp < 0) break;
    offset += length + 1;
  }
  String encoded{"?"};
  encoded << raw;
  auto parsed = ZfURI::scan(encoded.span());
  if (parsed.p<0>() != int(encoded.length()) || !parsed.p<1>()) return false;
  auto handler = ZfURI::handler<QueryInput, ZuFacet::URI>(parsed.p<1>());
  if (!handler.valid) return false;
  handler.update(input);
  constexpr uint32_t exact = (1U<<QueryInput::Cursor) - 1;
  return input.limit && input.limit <= AdminQueryLimit::Results &&
    (!(input.seen & (1U<<QueryInput::Cursor)) ||
      !(input.seen & (exact & ~(1U<<QueryInput::UserID_))));
}

static bool adminQueryFields(int op, uint32_t seen)
{
  auto fields = [seen](uint32_t allowed) { return !(seen & ~allowed); };
  constexpr uint32_t id = 1U<<QueryInput::ID;
  constexpr uint32_t name = 1U<<QueryInput::Name;
  constexpr uint32_t source = 1U<<QueryInput::Source;
  constexpr uint32_t appID = 1U<<QueryInput::AppID_;
  constexpr uint32_t userID = 1U<<QueryInput::UserID_;
  constexpr uint32_t clientID = 1U<<QueryInput::ClientID_;
  constexpr uint32_t operation = 1U<<QueryInput::Operation;
  constexpr uint32_t idem = 1U<<QueryInput::IdempotencyKey;
  constexpr uint32_t page = (1U<<QueryInput::Limit) |
    (1U<<QueryInput::Cursor);
  if (op != MgmtOp::credentialQuery && (seen & userID) &&
      (seen & (1U<<QueryInput::Cursor))) return false;
  switch (op) {
    case MgmtOp::issuerQuery: return !seen;
    case MgmtOp::operationQuery: return fields(operation | idem | page);
    case MgmtOp::appQuery: return fields(id | name | page);
    case MgmtOp::userQuery: return fields(id | name | source | page);
    case MgmtOp::credentialQuery:
      return fields(id | userID | page) && !((seen & id) && (seen & userID));
    case MgmtOp::assignmentQuery: return fields(userID | page);
    case MgmtOp::actionQuery:
    case MgmtOp::roleQuery: return fields(id | name | page);
    case MgmtOp::clientQuery: return fields(id | clientID | page);
    case MgmtOp::clientAccessQuery: return fields(clientID | page);
    case MgmtOp::adminAccessQuery:
    case MgmtOp::roleMapQuery: return fields(page);
    case MgmtOp::providerQuery: return fields(id | name | page);
    case MgmtOp::authPolicyQuery: return fields(appID | page);
    case MgmtOp::identityQuery:
    case MgmtOp::evidenceQuery:
    case MgmtOp::sessionQuery:
    case MgmtOp::consentQuery:
    case MgmtOp::grantQuery:
    case MgmtOp::signKeyQuery: return fields(page);
    default: return !seen;
  }
}

template <typename T>
static bool adminBody(String &body, T &value)
{
  if (!body || body.length() > ServerLimitMax::JSON) return false;
  if (!body.mutable_()) body.length(body.length());
  auto parsed = ZfJSON::scan(body);
  if (parsed.p<0>() != int(body.length()) || !parsed.p<1>() ||
      !parsed.p<1>()->has<ZfJSON::AnyNode::Array>()) return false;
  auto &roots = parsed.p<1>()->data<ZfJSON::AnyNode::Array>();
  if (roots.length() != 1 || !roots[0]->has<ZfJSON::AnyNode::Object>())
    return false;
  auto handler = ZfJSON::handler<T, ZuFacet::JSON>(roots[0].ptr());
  if (!handler.valid) return false;
  bool required = true;
  ZuUnroll::all<ZuActiveFields<T, ZuFacet::JSON>>([&handler, &required]<typename Field>() {
    if constexpr (ZuTypeIn<ZuFieldProp::Required, typename Field::Props>{}())
      if (!handler.template hasField<Field>()) required = false;
  });
  if (!required) return false;
  value = handler.ctor();
  return true;
}

template <typename Fields, typename T>
static bool adminBodyFields(String &body, T &value, uint64_t &seen)
{
  if (!body || body.length() > ServerLimitMax::JSON) return false;
  if (!body.mutable_()) body.length(body.length());
  auto parsed = ZfJSON::scan(body);
  if (parsed.p<0>() != int(body.length()) || !parsed.p<1>() ||
      !parsed.p<1>()->has<ZfJSON::AnyNode::Array>()) return false;
  auto &roots = parsed.p<1>()->data<ZfJSON::AnyNode::Array>();
  if (roots.length() != 1 || !roots[0]->has<ZfJSON::AnyNode::Object>())
    return false;
  seen = 0;
  constexpr auto matcher = ZuMatcher<Fields>();
  for (auto &field: roots[0]->data<ZfJSON::AnyNode::Object>()) {
    int found = matcher.exact(field.p<0>());
    if (found < 0 || found >= 64) return false;
    unsigned i = found;
    if (seen & (uint64_t{1}<<i)) return false;
    seen |= uint64_t{1}<<i;
  }
  if (!seen) return false;
  auto handler = ZfJSON::handler<T, ZuFacet::JSON>(roots[0].ptr());
  if (!handler.valid) return false;
  value = handler.ctor();
  return true;
}

struct UserPatchFields {
  using Keys = ZuStringTL<"profile", "email">;
};

template <bool UserPatch>
static bool stringPatchBody(String &body,
    String &primary, String &secondary, unsigned &seen)
{
  if (!body || body.length() > ServerLimitMax::JSON) return false;
  if (!body.mutable_()) body.length(body.length());
  auto parsed = ZfJSON::scan(body);
  if (parsed.p<0>() != int(body.length()) || !parsed.p<1>() ||
      !parsed.p<1>()->has<ZfJSON::AnyNode::Array>()) return false;
  auto &roots = parsed.p<1>()->data<ZfJSON::AnyNode::Array>();
  if (roots.length() != 1 || !roots[0]->has<ZfJSON::AnyNode::Object>())
    return false;
  auto &fields = roots[0]->data<ZfJSON::AnyNode::Object>();
  int lookup[UserPatch ? 2 : 1];
  for (auto &slot: lookup) slot = -1;
  for (unsigned i = 0, n = fields.length(); i < n; ++i) {
    auto &field = fields[i];
    auto value = field.p<1>().ptr();
    if (!value->has<ZfJSON::AnyNode::String>()) return false;
    int slot;
    if constexpr (UserPatch) {
      constexpr auto matcher = ZuMatcher<UserPatchFields>();
      slot = matcher.exact(field.p<0>());
    } else
      slot = field.p<0>() == "label" ? 0 : -1;
    if (slot < 0 || lookup[slot] >= 0 || seen & (1U<<slot)) return false;
    lookup[slot] = i;
  }
  if (lookup[0] >= 0) {
    auto *value = fields[lookup[0]].template p<1>().ptr();
    primary = value->template data<ZfJSON::AnyNode::String>();
    seen |= 1U;
  }
  if constexpr (UserPatch)
    if (lookup[1] >= 0) {
      auto *value = fields[lookup[1]].template p<1>().ptr();
      secondary = value->template data<ZfJSON::AnyNode::String>();
      seen |= 2U;
    }
  return seen;
}

template <typename ID>
static bool randomID(Ztls::Random &rng, ID &id)
{
  do {
    if (!rng.random({reinterpret_cast<uint8_t *>(&id), sizeof(id)}))
      return false;
  } while (!id || id == ZuCmp<ID>::null());
  return true;
}

struct ClientProfileNames {
  using Keys = ZuStringTL<"browser", "native", "server">;
};

static ClientProfile::T clientProfile(ZuCSpan value)
{
  constexpr auto matcher = ZuMatcher<ClientProfileNames>();
  switch (matcher.exact(value)) {
    case 0: return ClientProfile::Browser;
    case 1: return ClientProfile::Native;
    case 2: return ClientProfile::Server;
    default: return ClientProfile::T(-1);
  }
}

static bool roleCeiling(const AdminPermit &permit, const IDVec &roleIDs)
{
  if (permit.superuser) return true;
  for (auto roleID: roleIDs) {
    bool found = false;
    for (auto allowed: permit.roleIDs)
      if (roleID == allowed) { found = true; break; }
    if (!found) return false;
  }
  return true;
}

template <typename Edit>
static SagaRef adminEdit(Edit &&change)
{
  if constexpr (ZuIsSame<Edit, AppChangeArgs>{}) return appChange(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, UserEditArgs>{}) return userEdit(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, CredEditArgs>{}) return credEdit(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, ProviderEditArgs>{}) return providerEdit(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, ClientEditArgs>{}) return clientEdit(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, KeyRetireArgs>{}) return keyRetire(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, ClientAccessStateArgs>{}) return clientAccessState(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, AdminAccessStateArgs>{}) return adminAccessState(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, PolicyPutArgs>{}) return policyPut(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, ClientAccessPutArgs>{}) return clientAccessPut(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, AdminAccessPutArgs>{}) return adminAccessPut(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, ProviderAddArgs>{}) return providerAdd(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, UserInviteArgs>{}) return userInvite(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, ClientAddArgs>{}) return clientAdd(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, KeyAddArgs>{}) return keyAdd(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, RoleEditArgs>{}) return roleEdit(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, ActionEditArgs>{}) return actionEdit(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, RoleAddArgs>{}) return roleAdd(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, RoleMapDeleteArgs>{}) return roleMapDelete(ZuMv(change));
  else if constexpr (ZuIsSame<Edit, RoleMapPutArgs>{}) return roleMapPut(ZuMv(change));
}

template <typename Edit>
class AppEdit : public ZmHeap<AppEdit<Edit>>, public ZmPolymorph,
    public RequestHold {
friend inline ZuStringT<"Zum.zumd.daemon.admin.AppEdit"> ZmNHeapID(AppEdit *);

public:
  enum { AppFirst = ZuIsSame<Edit, RoleEditArgs>{} ||
    ZuIsSame<Edit, ActionEditArgs>{},
    Creation = ZuIsSame<Edit, ProviderAddArgs>{} || ZuIsSame<Edit, RoleAddArgs>{} ||
      ZuIsSame<Edit, UserInviteArgs>{} || ZuIsSame<Edit, ClientAddArgs>{} || ZuIsSame<Edit, KeyAddArgs>{} };
  using Snapshot = ZuIf<AppFirst, App, ZuDecay<decltype(ZuDeclVal<Edit>().before)>>;
  using ResultRef = decltype(ZuDeclVal<Edit>().result);
  using Result = ZuDecay<decltype(*ZuDeclVal<ResultRef>())>;

  AppEdit(ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng,
      Edit change, AdminDoneFn complete) :
    RequestHold{ZuMv(work)},
    m_db{db}, m_rng{rng}, m_change{ZuMv(change)},
    m_complete{ZuMv(complete)} { }

  void start()
  {
    source_()->run(0, [self = ZmRef<AppEdit>{this}]() mutable {
      ZuStructKeyT<Snapshot, 0> key{ZuStructKey<0>(self->snapshot_())};
      self->source_()->template find<0>(0, ZuMv(key),
	[self = ZuMv(self)](ZdbRowRef<Snapshot> row) mutable {
	  if (row) self->snapshot_() = row->data();
	  else self->snapshot_().version = 0;
	  if constexpr (AppFirst) self->record_();
	  else if constexpr (ZuIsSame<Edit, UserInviteArgs>{}) self->external_();
	  else if constexpr (ZuIsSame<Edit, ClientAddArgs>{} ||
	      ZuIsSame<Edit, RoleAddArgs>{} ||
	      ZuIsSame<Edit, RoleMapDeleteArgs>{} ||
	      ZuIsSame<Edit, RoleMapPutArgs>{} || ZuIsSame<Edit, PolicyPutArgs>{} ||
	      ZuIsSame<Edit, ClientAccessPutArgs>{} || ZuIsSame<Edit, AdminAccessPutArgs>{})
	    self->owner_();
	  else self->submit_();
	});
    });
  }

private:
  void external_()
  {
    auto users = m_db->users;
    users->find<2>(0, ZuFwdTuple(UserSource::External, m_change.values.name),
      [self = ZmRef<AppEdit>{this}](ZdbRowRef<User> row) mutable {
        if (row) self->m_change.external = row->data();
        self->submit_();
      });
  }

  auto source_() const
  {
    if constexpr (ZuIsSame<Edit, UserEditArgs>{} || ZuIsSame<Edit, UserInviteArgs>{})
      return m_db->users;
    else if constexpr (ZuIsSame<Edit, CredEditArgs>{}) return m_db->creds;
    else if constexpr (ZuIsSame<Edit, ProviderEditArgs>{} || ZuIsSame<Edit, ProviderAddArgs>{})
      return m_db->providers;
    else if constexpr (ZuIsSame<Edit, ClientEditArgs>{} || ZuIsSame<Edit, ClientAddArgs>{})
      return m_db->clients;
    else if constexpr (ZuIsSame<Edit, KeyRetireArgs>{} || ZuIsSame<Edit, KeyAddArgs>{})
      return m_db->signKeys;
    else if constexpr (ZuIsSame<Edit, ClientAccessStateArgs>{} || ZuIsSame<Edit, ClientAccessPutArgs>{})
      return m_db->clientAccess;
    else if constexpr (ZuIsSame<Edit, AdminAccessStateArgs>{} || ZuIsSame<Edit, AdminAccessPutArgs>{})
      return m_db->adminAccess;
    else if constexpr (ZuIsSame<Edit, RoleMapDeleteArgs>{} || ZuIsSame<Edit, RoleMapPutArgs>{})
      return m_db->roleMaps;
    else if constexpr (ZuIsSame<Edit, PolicyPutArgs>{}) return m_db->authPolicies;
    else if constexpr (ZuIsSame<Edit, RoleAddArgs>{}) return m_db->roles;
    else return m_db->apps;
  }

  Snapshot &snapshot_()
  {
    if constexpr (AppFirst) return m_change.app;
    else return m_change.before;
  }

  auto table_() const
  {
    if constexpr (ZuIsSame<Edit, RoleEditArgs>{}) return m_db->roles;
    else return m_db->actions;
  }

  void owner_()
  {
    m_change.app.id = m_change.before.appID;
    auto apps = m_db->apps;
    apps->run(0, [self = ZmRef<AppEdit>{this}, apps]() mutable {
      auto key = ZuMvTuple(self->m_change.app.id);
      apps->find<0>(0, ZuMv(key),
	[self = ZuMv(self)](ZdbRowRef<App> row) mutable {
	  if (row) self->m_change.app = row->data();
	  else self->m_change.app.version = 0;
	  self->submit_();
	});
    });
  }

  void record_()
  {
    table_()->run(0, [self = ZmRef<AppEdit>{this}]() mutable {
      auto key = ZuMvTuple(self->m_change.app.id, self->m_change.before.id);
      self->table_()->template find<0>(0, ZuMv(key),
	[self = ZuMv(self)](ZdbRowRef<ZuDecay<decltype(ZuDeclVal<Edit>().before)>> row) mutable {
	  if (row) self->m_change.before = row->data();
	  else self->m_change.before.version = 0;
	  self->submit_();
	});
    });
  }

  void submit_()
  {
    ZdbSagaID id;
    if (!randomID(*m_rng, id)) {
      finish_(503); return;
    }
    m_resultVersion = m_change.before.version + !m_change.unchanged();
    m_change.updated = Zm::now().sec();
    m_itemStatus = m_change.before.version ? 200 : 201;
    if constexpr (ZuIsSame<Edit, ClientEditArgs>{})
      if (m_change.fields == ClientEditArgs::Secret)
	m_secretID = m_change.before.id;
    m_result = new Result{};
    m_change.result = m_result;
    m_saga = adminEdit(ZuMv(m_change));
    if (!sagaSubmit(m_db, id, m_saga,
	[self = ZmRef<AppEdit>{this}](bool ok) mutable {
	  if (!ok) self->finish_(503);
	}, [self = ZmRef<AppEdit>{this}](bool ok) mutable {
	  if (!self->m_complete) return;
	  unsigned status = ok ? 200 :
	    (self->m_result->error ? self->m_result->error : 503);
	  self->finish_(status);
	})) finish_(503);
  }

  void finish_(unsigned status)
  {
    if (!m_complete) return;
    auto complete = ZuMv(m_complete);
    if constexpr (ZuIsSame<Edit, RoleMapPutArgs>{} || ZuIsSame<Edit, PolicyPutArgs>{} ||
	ZuIsSame<Edit, ClientAccessPutArgs>{} || ZuIsSame<Edit, AdminAccessPutArgs>{} ||
	Creation || ZuIsSame<Edit, ClientEditArgs>{}) {
      if (status == 200) {
	StringVec ids;
	if constexpr (Creation) ids.push(String{} << m_result->item.id);
	if constexpr (ZuIsSame<Edit, ClientEditArgs>{})
	  if (m_secretID) ids.push(ZuMv(m_secretID));
	auto result = adminItemResult(m_result->item, m_itemStatus, ZuMv(ids));
	m_saga = nullptr;
	m_result = nullptr;
	complete(ZuMv(result));
	return;
      }
    }
    m_saga = nullptr;
    m_result = nullptr;
    if (status != 200) {
      complete(adminErrorResult(status,
	status == 400 ? "invalid_request" : status == 404 ? "not_found" :
	status == 412 ? "precondition_failed" : status == 428 ? "precondition_required" :
	status == 409 ? "conflict" : "unavailable",
	status == 400 ? "invalid reference" :
	status == 412 ? "ETag mismatch" : "catalog update failed"));
      return;
    }
    if constexpr (ZuIsSame<Edit, RoleMapDeleteArgs>{}) {
      complete(AdminResult{adminJSON(AdminNullReply{}), 200});
      return;
    }
    String json = adminJSON(AdminETagReply{{rowETag(m_resultVersion)}});
    complete(AdminResult{ZuMv(json), 200});
  }

  DB *m_db;
  Ztls::Random *m_rng;
  Edit m_change;
  SagaRef m_saga;
  ResultRef m_result;
  AdminDoneFn m_complete;
  uint64_t m_resultVersion = 0;
  unsigned m_itemStatus = 200;
  String m_secretID;
};

class AssignmentAdd : public ZmHeap<AssignmentAdd>, public ZmPolymorph,
    public RequestHold {
friend inline ZuStringT<"Zum.zumd.daemon.admin.AssignmentAdd"> ZmNHeapID(AssignmentAdd *);

public:
  AssignmentAdd(ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng, AssignmentAddArgs add,
      AdminDoneFn complete) :
    RequestHold{ZuMv(work)}, m_db{db}, m_rng{rng},
    m_appID{add.appID}, m_userID{add.userID}, m_complete{ZuMv(complete)}
  {
    m_result = new AssignmentAddResult{};
    add.result = m_result;
    m_saga = assignmentAdd(ZuMv(add));
  }

  void start()
  {
    ZdbSagaID id;
    if (!randomID(*m_rng, id) || !sagaSubmit(m_db, id, m_saga,
	[self = ZmRef<AssignmentAdd>{this}](bool ok) mutable {
	  if (!ok) self->finish_(503);
	}, [self = ZmRef<AssignmentAdd>{this}](bool ok) mutable {
	  if (!self->m_complete) return;
	  unsigned status = ok ? 201 :
	    (self->m_result->error ? self->m_result->error : 503);
	  self->finish_(status);
	})) finish_(503);
  }

private:
  void finish_(unsigned status)
  {
    if (!m_complete) return;
    auto complete = ZuMv(m_complete);
    m_saga = nullptr;
    m_result = nullptr;
    if (status != 201) {
      complete(adminErrorResult(status,
	status == 404 ? "not_found" : status == 409 ? "conflict" : "unavailable",
	status == 404 ? "application or local user not found" :
	status == 409 ? "assignment already exists" : "assignment creation failed"));
      return;
    }
    String json = adminJSON(AdminAssignmentReply{{
      m_appID, m_userID, rowETag(1)}});
    StringVec ids;
    ids.push(String{} << m_appID << ':' << m_userID);
    complete(AdminResult{ZuMv(json), 201, ZuMv(ids)});
  }

  DB		*m_db = nullptr;
  Ztls::Random	*m_rng = nullptr;
  AppID		m_appID = 0;
  UserID	m_userID = 0;
  SagaRef	m_saga;
  ZmRef<AssignmentAddResult> m_result;
  AdminDoneFn	m_complete;
};

class BulkRevoke : public ZmHeap<BulkRevoke>, public ZmPolymorph,
    public RequestHold {
friend inline ZuStringT<"Zum.zumd.daemon.admin.BulkRevoke"> ZmNHeapID(BulkRevoke *);

public:
  enum { Sessions, Consents, Grants, Cleanup };

  struct RefreshNotice {
	AppID		appID = 0;
	RefreshID	id;
	int64_t		expires = 0;
  };
  ZuDerive(RefreshNoticeVec, (ZtArray<RefreshNotice,
    ZtArrayHeapID<"Zum.Admin.RefreshNotice">>));

  BulkRevoke(ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng, int kind, UserID userID,
      String clientID, AppID appID,
      uint32_t limit, IdemRequest request, AdminDoneFn complete,
      RefreshRevokeFn event = {}, MaintenanceFn maintenance = {}) :
    RequestHold{ZuMv(work)},
    m_db{db}, m_rng{rng},
    m_kind{kind}, m_userID{userID}, m_clientID{ZuMv(clientID)},
    m_appID{appID}, m_limit{limit},
    m_complete{ZuMv(complete)}, m_event{ZuMv(event)},
    m_maintenance{ZuMv(maintenance)} {
    m_change.request = ZuMv(request);
  }

  void start()
  {
    if (!m_db || !m_limit || m_limit > AdminQueryLimit::Results) {
      finish_(adminErrorResult(400, "invalid_request",
	"invalid bounded revoke selector"));
      return;
    }
    switch (m_kind) {
      case Sessions: sessionSelect(); return;
      case Consents: consentSelect(); return;
      case Grants: grantSelect(); return;
      case Cleanup: cleanupSelect(); return;
    }
  }

  void one(Bytes id)
  {
    auto table = m_db->grants;
    table->run(0, [self = ZmRef<BulkRevoke>{this}, table, id = ZuMv(id)]() mutable {
      table->find<0>(0, ZuFwdTuple(ZuMv(id)), [self = ZuMv(self)](
	  ZdbRowRef<Grant> row) mutable {
	if (!row) {
	  self->finish_(adminErrorResult(404, "not_found", "grant not found"));
	  return;
	}
	if (row->data().owner || row->data().state == State::Consumed) {
	  self->finish_(adminErrorResult(409, "conflict", "grant cannot be revoked"));
	  return;
	}
	self->m_change.grants.push(SagaImage::save(row->data()));
	self->submit_();
      });
    });
  }

private:

  void finish_(AdminResult result)
  {
    if (m_done) return;
    m_done = true;
    if (m_maintenance) {
      bool ok = result.status == 200;
      auto maintenance = ZuMv(m_maintenance);
      maintenance(MaintenanceResult{.selected = m_removed,
	.deleted = ok ? m_removed : 0, .skipped = m_skipped,
	.conflicted = result.status == 409 ? 1U : 0U,
	.failed = ok ? 0U : 1U, .ok = ok});
    }
    auto complete = ZuMv(m_complete);
    m_saga = nullptr;
    m_result = nullptr;
    complete(ZuMv(result));
  }

  void success_()
  {
    for (auto &notice: m_refreshNotices)
      if (m_event) m_event(notice.appID, notice.id, notice.expires);
    String json = m_kind == Cleanup ?
      adminJSON(AdminRemovedReply{{m_removed}}) :
      adminJSON(AdminRevokedReply{{m_removed}});
    finish_(AdminResult{ZuMv(json), 200});
  }

  template <unsigned KeyID, typename Table, typename Images, typename Match,
      typename Image>
  void scan_(Table *table, Images *images,
      Zdb_::SplitKey<typename Table::T, KeyID>::GroupKey group, Match match,
      Image image, Table::template Key<KeyID> key = {}, bool next = false)
  {
    table->run(0, [self = ZmRef<BulkRevoke>{this}, table, images,
	group = ZuMv(group), match = ZuMv(match), image = ZuMv(image),
	key = ZuMv(key), next]() mutable {
      using Tuple = Table::Tuple;
      auto receive = [self, table, images, group, match = ZuMv(match),
	  image = ZuMv(image), last = key, raw = unsigned{0}, stop = false](
	    ZuUnion<void, Tuple> result, unsigned count) mutable {
	if (result.template is<Tuple>()) {
	  raw = count;
	  if (stop || images->length() >= self->m_limit) return;
	  auto tuple = ZuMv(result).template p<Tuple>();
	  last = ZuStructKey<KeyID>(tuple);
	  int matched = match(tuple);
	  if (matched < 0) { stop = true; return; }
	  if (!matched) return;
	  using Record = Table::T;
	  constexpr unsigned owner = ZuTypeIndex<ZuStringT<"owner">, ZuFieldIDs<Record>>{};
	  constexpr unsigned state = ZuTypeIndex<ZuStringT<"state">, ZuFieldIDs<Record>>{};
	  if (tuple.template p<owner>()) { ++self->m_skipped; return; }
	  if (self->m_kind != Cleanup &&
	      (tuple.template p<state>() == State::Revoked ||
	       tuple.template p<state>() == State::Consumed)) return;
	  images->push(image(tuple));
	  return;
	}
	if (!stop && images->length() < self->m_limit &&
	    raw == self->m_limit) {
	  self->template scan_<KeyID>(table, images, ZuMv(group),
	    ZuMv(match), ZuMv(image), ZuMv(last), true);
	  return;
	}
	self->submit_();
      };
      if (next)
	table->template nextRows<KeyID>(ZuMv(key), false, self->m_limit, ZuMv(receive));
      else
	table->template selectRows<KeyID>(ZuMv(group), self->m_limit, ZuMv(receive));
    });
  }

  void sessionSelect()
  {
    if (!m_userID) {
      finish_(adminErrorResult(400, "invalid_request", "session revoke requires userID"));
      return;
    }
    scan_<1>(m_db->sessions, &m_change.sessions, ZuFwdTuple(m_userID),
      [userID = m_userID](const auto &tuple) -> int {
	return tuple.template p<1>() == userID ? 1 : -1;
      }, [](const auto &item) { return SagaImage::save(item); });
  }

  void consentSelect()
  {
    if (!m_userID) {
      finish_(adminErrorResult(400, "invalid_request", "consent revoke requires userID"));
      return;
    }
    scan_<1>(m_db->consents, &m_change.consents, ZuFwdTuple(m_userID),
      [this](const auto &tuple) -> int {
	if (tuple.template p<0>() != m_userID) return -1;
	return (!m_clientID || tuple.template p<1>() == m_clientID) &&
	  (!m_appID || tuple.template p<2>() == m_appID);
      }, [](const auto &item) { return SagaImage::save(item); });
  }

  void grantSelect()
  {
    if (!m_userID && !m_appID) {
      finish_(adminErrorResult(400, "invalid_request", "grant revoke requires userID or appID"));
      return;
    }
    if (m_userID) {
      scan_<2>(m_db->grants, &m_change.grants, ZuFwdTuple(m_userID),
	[this](const auto &tuple) -> int {
	  if (tuple.template p<2>() != m_userID) return -1;
	  return !m_appID || tuple.template p<3>() == m_appID;
	}, [](const auto &item) { return SagaImage::save(item); });
    } else {
      scan_<3>(m_db->grants, &m_change.grants, ZuFwdTuple(m_appID),
	[appID = m_appID](const auto &tuple) -> int {
	  return tuple.template p<3>() == appID ? 1 : -1;
	}, [](const auto &item) { return SagaImage::save(item); });
    }
  }

  void cleanupSelect()
  {
    m_change.updated = Zm::now().sec();
    scan_<1>(m_db->grants, &m_cleanupGrants, {},
      [updated = m_change.updated](const auto &tuple) -> int {
	constexpr unsigned expires =
	  ZuTypeIndex<ZuStringT<"expires">, ZuFieldIDs<Grant>>{};
	const auto state = tuple.template p<
	  ZuTypeIndex<ZuStringT<"state">, ZuFieldIDs<Grant>>{}>();
	return state != State::Pending && tuple.template p<expires>() <= updated ?
	  1 : -1;
      }, [](const auto &item) { return grantDelete(item); });
  }

  void submit_()
  {
    ZdbSagaID id;
    if (!randomID(*m_rng, id)) {
      failed_(503); return;
    }
    m_result = new RevokeResult{};
    if (m_kind == Cleanup) {
      m_removed = m_cleanupGrants.length();
      m_saga = grantCleanup(GrantCleanupArgs{
	.grants = ZuMv(m_cleanupGrants), .updated = m_change.updated,
	.request = ZuMv(m_change.request), .result = m_result});
    } else {
      if (!m_removed) m_removed = m_change.count();
      m_change.updated = Zm::now().sec();
      m_change.result = m_result;
      m_saga = revoke(ZuMv(m_change));
    }
    if (!sagaSubmit(m_db, id, m_saga,
	[self = ZmRef<BulkRevoke>{this}](bool ok) mutable {
	  if (!ok) self->failed_(503);
	}, [self = ZmRef<BulkRevoke>{this}](bool ok) mutable {
	  if (self->m_done) return;
	  if (ok) { self->success_(); return; }
      unsigned status = self->m_result && self->m_result->error ?
	self->m_result->error : 503;
	  self->failed_(status);
	})) failed_(503);
  }

  void failed_(unsigned status)
  {
    finish_(adminErrorResult(status, status == 409 ? "conflict" :
      status == 400 ? "invalid_request" : "unavailable", "revocation failed"));
  }

  DB		*m_db;
  Ztls::Random	*m_rng;
  int		m_kind = Sessions;
  UserID	m_userID = 0;
  String	m_clientID;
  AppID		m_appID = 0;
  uint32_t	m_limit = 0;
  AdminDoneFn	m_complete;
  RefreshRevokeFn	m_event;
  MaintenanceFn		m_maintenance;
  RefreshNoticeVec	m_refreshNotices;
  RevokeArgs	m_change;
  GrantDeleteVec m_cleanupGrants;
  SagaRef	m_saga;
  ZmRef<RevokeResult> m_result;
  unsigned	m_removed = 0;
  unsigned	m_skipped = 0;
  bool		m_done = false;
};

static String encode(ZuBSpan data)
{
  String value;
  value.length(ZuBase64URL::enclen(data.length()));
  value.length(ZuBase64URL::encode(value.span(), data));
  return value;
}

void daemonGrantCleanup(
    ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng,
    unsigned limit, MaintenanceFn complete)
{
  if (!db || !rng || !limit || limit > DaemonCleanupLimit::Rows) {
    complete(MaintenanceResult{.failed = 1}); return;
  }
  ZmRef<BulkRevoke> cleanup = new BulkRevoke{work, db, rng,
    BulkRevoke::Cleanup, 0, {}, 0, limit, IdemRequest{},
    [](AdminResult) {}, {}, ZuMv(complete)};
  cleanup->start();
}

class ExpiredCleanup : public ZmHeap<ExpiredCleanup>, public ZmPolymorph,
    public RequestHold {
friend inline ZuStringT<"Zum.Daemon.ExpiredCleanup"> ZmNHeapID(ExpiredCleanup *);
public:
  enum { Refreshes, Sessions };

  ExpiredCleanup(ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng,
      int kind, unsigned limit, MaintenanceFn complete) :
    RequestHold{ZuMv(work)},
    m_db{db}, m_rng{rng}, m_kind{kind}, m_limit{limit},
    m_complete{ZuMv(complete)} { }

  void start()
  {
    if (!m_db || !m_rng || !m_limit ||
        m_limit > DaemonCleanupLimit::Rows) { finish_(false); return; }
    if (m_kind == Refreshes) refresh_();
    else session_();
  }

private:
  template <unsigned KeyID, typename Record, typename Table, typename Images,
      typename Match, typename Image>
  void scan_(Table *table, Images *images, Match match, Image image,
      Table::template Key<KeyID> key = {}, bool next = false)
  {
    table->run(0, [self = ZmRef<ExpiredCleanup>{this}, table, images,
        match = ZuMv(match), image = ZuMv(image), key = ZuMv(key), next]() mutable {
      using Tuple = Table::Tuple;
      auto receive = [self, table, images, match = ZuMv(match), image = ZuMv(image),
          last = key, raw = unsigned{0}](ZuUnion<void, Tuple> result,
          unsigned count) mutable {
        if (result.template is<Tuple>()) {
          raw = count;
          if (images->length() >= self->m_limit) return;
          auto tuple = ZuMv(result).template p<Tuple>();
          last = ZuStructKey<KeyID>(tuple);
          constexpr unsigned owner = ZuTypeIndex<ZuStringT<"owner">,
            ZuFieldIDs<Record>>{};
          if (tuple.template p<owner>()) { ++self->m_skipped; return; }
          if (match(tuple)) images->push(image(tuple));
          return;
        }
        if (images->length() < self->m_limit && raw == self->m_limit) {
          self->template scan_<KeyID, Record>(table, images, ZuMv(match),
            ZuMv(image), ZuMv(last), true);
          return;
        }
        self->submit_<Record>();
      };
      if (next)
        table->template nextRows<KeyID>(ZuMv(key), false, self->m_limit,
          ZuMv(receive));
      else
        table->template selectRows<KeyID>({}, self->m_limit, ZuMv(receive));
    });
  }

  void refresh_()
  {
    scan_<1, Refresh>(m_db->refresh, &m_refreshes,
      [updated = int64_t(Zm::now().sec())](const auto &tuple) {
        constexpr unsigned owner = ZuTypeIndex<ZuStringT<"owner">,
          ZuFieldIDs<Refresh>>{};
        constexpr unsigned expires = ZuTypeIndex<ZuStringT<"expires">,
          ZuFieldIDs<Refresh>>{};
        return !tuple.template p<owner>() &&
          tuple.template p<expires>() <= updated;
      }, [](const auto &item) { return refreshDelete(item); });
  }

  void session_()
  {
    scan_<2, Session>(m_db->sessions, &m_sessions,
      [updated = int64_t(Zm::now().sec())](const auto &tuple) {
        constexpr unsigned owner = ZuTypeIndex<ZuStringT<"owner">,
          ZuFieldIDs<Session>>{};
        constexpr unsigned idle = ZuTypeIndex<ZuStringT<"idleDeadline">,
          ZuFieldIDs<Session>>{};
        constexpr unsigned absolute = ZuTypeIndex<
          ZuStringT<"absoluteDeadline">, ZuFieldIDs<Session>>{};
        return !tuple.template p<owner>() &&
          (tuple.template p<idle>() <= updated ||
           tuple.template p<absolute>() <= updated);
      }, [](const auto &item) { return sessionDelete(item); });
  }

  template <typename Record>
  void submit_()
  {
    unsigned selected = 0;
    if constexpr (ZuIsSame<Record, Refresh>{}) selected = m_refreshes.length();
    else selected = m_sessions.length();
    if (!selected) { finish_(true); return; }
    m_selected = selected;
    ZdbSagaID id;
    if (!randomID(*m_rng, id)) { finish_(false); return; }
    int64_t updated = Zm::now().sec();
    if constexpr (ZuIsSame<Record, Refresh>{})
      m_saga = refreshCleanup(RefreshCleanupArgs{
	.refreshes = ZuMv(m_refreshes), .updated = updated});
    else
      m_saga = sessionCleanup(SessionCleanupArgs{
	.sessions = ZuMv(m_sessions), .updated = updated});
    if (!sagaSubmit(m_db, id, m_saga,
        [self = ZmRef<ExpiredCleanup>{this}](bool ok) mutable {
          if (!ok) self->finish_(false);
        }, [self = ZmRef<ExpiredCleanup>{this}](bool ok) mutable {
          self->finish_(ok);
        })) finish_(false);
  }

  void finish_(bool ok)
  {
    if (m_done) return;
    m_done = true;
    auto complete = ZuMv(m_complete);
    complete(MaintenanceResult{.selected = m_selected,
      .deleted = ok ? m_selected : 0, .skipped = m_skipped,
      .failed = ok ? 0U : 1U, .ok = ok});
  }

  DB *m_db;
  Ztls::Random *m_rng;
  int m_kind;
  unsigned m_limit;
  MaintenanceFn m_complete;
  RefreshDeleteVec m_refreshes;
  SessionDeleteVec m_sessions;
  SagaRef m_saga;
  bool m_done = false;
  unsigned m_selected = 0;
  unsigned m_skipped = 0;
};

void daemonRefreshCleanup(
    ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng,
    unsigned limit, MaintenanceFn complete)
{
  ZmRef<ExpiredCleanup> cleanup = new ExpiredCleanup{work, db, rng,
    ExpiredCleanup::Refreshes, limit, ZuMv(complete)};
  cleanup->start();
}

void daemonSessionCleanup(
    ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng,
    unsigned limit, MaintenanceFn complete)
{
  ZmRef<ExpiredCleanup> cleanup = new ExpiredCleanup{work, db, rng,
    ExpiredCleanup::Sessions, limit, ZuMv(complete)};
  cleanup->start();
}

class AppCleanup : public ZmHeap<AppCleanup>, public ZmPolymorph,
    public RequestHold {
friend inline ZuStringT<"Zum.Daemon.AppCleanup"> ZmNHeapID(AppCleanup *);
public:
  AppCleanup(ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng, AppID appID,
      unsigned limit, MaintenanceFn complete) :
    RequestHold{ZuMv(work)},
    m_db{db}, m_rng{rng}, m_appID{appID}, m_limit{limit},
    m_complete{ZuMv(complete)} { }

  void start()
  {
    if (!m_db || !m_rng || !m_appID || !m_limit ||
        m_limit > DaemonCleanupLimit::Rows) { finish_(false); return; }
    if (!m_evidenceDone) evidence_();
    else consent_();
  }

private:
  template <unsigned KeyID, typename Table, typename Images, typename Match,
      typename Image>
  void scan_(Table *table, Images *images, Match match, Image image,
      unsigned limit, Table::template Key<KeyID> key = {},
      bool next = false)
  {
    table->run(0, [self = ZmRef<AppCleanup>{this}, table, images,
        match = ZuMv(match), image = ZuMv(image), limit, key = ZuMv(key), next]() mutable {
      using Tuple = Table::Tuple;
      auto receive = [self, table, images, match = ZuMv(match), image = ZuMv(image),
          last = key, limit, raw = unsigned{0}](ZuUnion<void, Tuple> result,
          unsigned count) mutable {
        if (result.template is<Tuple>()) {
          raw = count;
          if (images->length() >= limit) return;
          auto tuple = ZuMv(result).template p<Tuple>();
          last = ZuStructKey<KeyID>(tuple);
          using Record = Table::T;
          constexpr unsigned owner = ZuTypeIndex<ZuStringT<"owner">,
            ZuFieldIDs<Record>>{};
          if (tuple.template p<owner>()) { ++self->m_skipped; return; }
          if (match(tuple)) images->push(image(tuple));
          return;
        }
        if (images->length() < limit && raw == limit) {
          self->template scan_<KeyID>(table, images, ZuMv(match), ZuMv(image),
            limit, ZuMv(last), true);
          return;
        }
        self->submit_();
      };
      if (next)
        table->template nextRows<KeyID>(ZuMv(key), false, limit, ZuMv(receive));
      else
        table->template selectRows<KeyID>(ZuFwdTuple(self->m_appID), limit,
          ZuMv(receive));
    });
  }

  void evidence_()
  {
    scan_<2>(m_db->evidence, &m_evidence,
      [appID = m_appID](const auto &tuple) {
        constexpr unsigned app = ZuTypeIndex<ZuStringT<"appID">,
          ZuFieldIDs<Evidence>>{};
        constexpr unsigned owner = ZuTypeIndex<ZuStringT<"owner">,
          ZuFieldIDs<Evidence>>{};
        return tuple.template p<app>() == appID && !tuple.template p<owner>();
      }, [](const auto &item) { return evidenceDelete(item); }, m_limit);
  }

  void consent_()
  {
    unsigned limit = m_limit - m_evidence.length();
    if (!limit) { submit_(); return; }
    scan_<2>(m_db->consents, &m_consents,
      [appID = m_appID](const auto &tuple) {
        constexpr unsigned app = ZuTypeIndex<ZuStringT<"appID">,
          ZuFieldIDs<Consent>>{};
        constexpr unsigned owner = ZuTypeIndex<ZuStringT<"owner">,
          ZuFieldIDs<Consent>>{};
        return tuple.template p<app>() == appID && !tuple.template p<owner>();
      }, [](const auto &item) { return consentDelete(item); }, limit);
  }

  void submit_()
  {
    if (!m_evidence.length() && !m_consents.length()) {
      if (!m_evidenceDone) { m_evidenceDone = true; start(); }
      else finish_(true);
      return;
    }
    ZdbSagaID id;
    if (!randomID(*m_rng, id)) { finish_(false); return; }
    m_selected += m_evidence.length() + m_consents.length();
    m_saga = appCleanup(AppCleanupArgs{.appID = m_appID,
      .evidence = ZuMv(m_evidence), .consents = ZuMv(m_consents),
      .updated = Zm::now().sec()});
    if (!sagaSubmit(m_db, id, m_saga, SagaFn{},
        [self = ZmRef<AppCleanup>{this}](bool ok) mutable {
          if (!ok) self->finish_(false);
          else self->start();
        })) finish_(false);
  }

  void finish_(bool ok)
  {
    if (m_done) return;
    m_done = true;
    auto complete = ZuMv(m_complete);
    complete(MaintenanceResult{.selected = m_selected,
      .deleted = ok ? m_selected : 0, .skipped = m_skipped,
      .failed = ok ? 0U : 1U, .ok = ok});
  }

  DB *m_db;
  Ztls::Random *m_rng;
  AppID m_appID;
  unsigned m_limit;
  MaintenanceFn m_complete;
  EvidenceDeleteVec m_evidence;
  ConsentDeleteVec m_consents;
  SagaRef m_saga;
  bool m_evidenceDone = false;
  bool m_done = false;
  unsigned m_selected = 0;
  unsigned m_skipped = 0;
};

void daemonAppCleanup(
    ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng,
    AppID appID, unsigned limit, MaintenanceFn complete)
{
  ZmRef<AppCleanup> cleanup = new AppCleanup{work, db, rng, appID,
    limit, ZuMv(complete)};
  cleanup->start();
}

class AssignmentChange : public ZmHeap<AssignmentChange>, public ZmPolymorph,
    public RequestHold {
friend inline ZuStringT<"Zum.zumd.daemon.admin.AssignmentChangeArgs">
  ZmNHeapID(AssignmentChange *);

public:
  AssignmentChange(ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng,
      AppID appID, UserID userID, IDVec roles, State::T state,
      String ifMatch, IdemRequest request, AdminDoneFn complete) :
    RequestHold{ZuMv(work)},
    m_db{db}, m_rng{rng}, m_appID{appID},
    m_userID{userID}, m_roles{ZuMv(roles)}, m_state{state},
    m_complete{ZuMv(complete)}
  {
    m_change.request = ZuMv(request);
    m_change.assignRoles = state == State::N;
    m_change.ifMatch = ZuMv(ifMatch);
  }

  void start()
  {
    app_();
  }

private:
  void finish_(unsigned status, ZuCSpan error = {}, ZuCSpan message = {})
  {
    if (m_done) return;
    m_done = true;
    auto complete = ZuMv(m_complete);
    m_saga = nullptr;
    if (status != 200) {
      complete(adminErrorResult(status, error, message));
      return;
    }
    String json = adminJSON(AdminETagReply{{rowETag(m_resultVersion)}});
    complete(AdminResult{ZuMv(json), 200});
  }

  void app_()
  {
    auto apps = m_db->apps;
    apps->run(0, [self = ZmRef<AssignmentChange>{this}, apps]() mutable {
      auto key = ZuMvTuple(self->m_appID);
      apps->find<0>(0, ZuMv(key), [self = ZuMv(self)](
	  ZdbRowRef<App> row) mutable {
	self->m_change.appID = self->m_appID;
	self->m_change.userID = self->m_userID;
	self->m_change.appVersion = row ? row->data().version : 0;
	self->m_change.appAuthVersion = row ? row->data().authVersion : 0;
	self->m_change.appUpdated = row ? row->data().updated : 0;
	self->member_();
      });
    });
  }

  void member_()
  {
    auto members = m_db->assignments;
    members->run(0, [self = ZmRef<AssignmentChange>{this}, members]() mutable {
      auto key = ZuMvTuple(self->m_appID, self->m_userID);
      members->find<0>(0, ZuMv(key), [
	  self = ZuMv(self)](ZdbRowRef<Assignment> row) mutable {
	auto &change = self->m_change;
	change.oldRoles = row ? row->data().roleIDs : IDVec{};
	change.newRoles = self->m_state == State::N ?
	  ZuMv(self->m_roles) : IDVec{change.oldRoles};
	change.oldState = row ? row->data().state : State::Pending;
	change.newState = self->m_state == State::N ? change.oldState : self->m_state;
	change.version = row ? row->data().version : 0;
	change.authVersion = row ? row->data().authVersion : 0;
	change.oldUpdated = row ? row->data().updated : 0;
	change.updated = Zm::now().sec();
	self->m_resultVersion = change.version + !change.unchanged();
	self->submit_();
      });
    });
  }

  void submit_()
  {
    ZdbSagaID id;
    if (!randomID(*m_rng, id)) {
      finish_(503, "unavailable", "saga ID generation failed");
      return;
    }
    m_result = new AdminEditResult<Assignment>{};
    m_change.result = m_result;
    m_saga = assignmentChange(ZuMv(m_change));
    if (!sagaSubmit(m_db, id, m_saga,
	SagaFn{ZmRef<AssignmentChange>{this},
	  ZmFnPtr<&AssignmentChange::submitted_>{}},
	SagaFn{ZmRef<AssignmentChange>{this},
	  ZmFnPtr<&AssignmentChange::completed_>{}})) submitted_(false);
  }

  void submitted_(bool ok)
  {
    if (!ok) finish_(503, "unavailable", "assignment change unavailable");
  }

  void completed_(bool ok)
  {
    if (m_done) return;
    if (ok) {
      finish_(200);
      return;
    }
    unsigned error = m_result->error;
    switch (error) {
      case 400:
	finish_(400, "invalid_request", "invalid role reference");
	return;
      case 409:
	finish_(409, "conflict", "application or local assignment cannot be changed");
	return;
      case 404:
	finish_(404, "not_found", "assignment not found");
	return;
      case 412:
	finish_(412, "precondition_failed", "ETag mismatch");
	return;
    }
    finish_(503, "unavailable", "assignment change failed");
  }

  DB		*m_db;
  Ztls::Random	*m_rng;
  AppID		m_appID;
  UserID	m_userID;
  IDVec		m_roles;
  State::T	m_state;
  AdminDoneFn	m_complete;
  AssignmentChangeArgs m_change;
  SagaRef m_saga;
  ZmRef<AdminEditResult<Assignment>> m_result;
  uint64_t	m_resultVersion = 0;
  bool		m_done = false;
};

class ActionAdd : public ZmHeap<ActionAdd>, public ZmPolymorph,
    public RequestHold {
friend inline ZuStringT<"Zum.zumd.daemon.admin.ActionAdd"> ZmNHeapID(ActionAdd *);

public:
  ActionAdd(ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng, AppID appID,
      NameInput input, IdemRequest request, AdminDoneFn complete) :
    RequestHold{ZuMv(work)},
    m_db{db},
    m_rng{rng}, m_appID{appID}, m_input{ZuMv(input)},
    m_request{ZuMv(request)},
    m_complete{ZuMv(complete)} { }

  void start()
  {
    if (!m_db || !m_rng || !m_appID || !m_input.name) {
      finish_(400, "invalid action creation");
      return;
    }
    if (!randomID(*m_rng, m_sagaID)) {
      finish_(503, "saga ID generation failed");
      return;
    }
    auto apps = m_db->apps;
    apps->run(0, [self = ZmRef<ActionAdd>{this}, apps]() mutable {
      auto key = ZuMvTuple(self->m_appID);
      apps->find<0>(0, ZuMv(key), [self = ZuMv(self)](
          ZdbRowRef<App> row) mutable { self->app_(ZuMv(row)); });
    });
  }

private:
  void finish_(unsigned status, ZuCSpan message)
  {
    if (m_done) return;
    m_done = true;
    auto complete = ZuMv(m_complete);
    if (status != 201) {
      complete(adminErrorResult(status,
	status == 400 ? "invalid_request" :
	status == 409 ? "conflict" : "unavailable", message));
      return;
    }
    String json = adminJSON(AdminActionReply{{m_actionID, rowETag(1)}});
    StringVec ids;
    String id;
    id << m_actionID;
    ids.push(ZuMv(id));
    complete(AdminResult{ZuMv(json), 201, ZuMv(ids)});
  }

  void app_(ZdbRowRef<App> row)
  {
    // Snapshot the immutable recovery inputs; the saga decides whether the
    // application may allocate this action and checks the snapshot on-shard.
    m_actionID = row ? row->data().nextActionID : UINT32_MAX;
    int64_t now = Zm::now().sec();
    AppActionAddArgs add{.appID = m_appID, .actionID = m_actionID,
      .name = ZuMv(m_input.name), .label = ZuMv(m_input.label),
      .created = now, .oldAppVersion = row ? row->data().version : 0,
      .oldAuthVersion = row ? row->data().authVersion : 0,
      .oldUpdated = row ? row->data().updated : 0,
      .request = ZuMv(m_request)};
    if (!sagaSubmit(m_db, m_sagaID, appActionAdd(ZuMv(add)),
	SagaFn{ZmRef<ActionAdd>{this}, ZmFnPtr<&ActionAdd::submitted_>{}},
	SagaFn{ZmRef<ActionAdd>{this}, ZmFnPtr<&ActionAdd::completed_>{}}))
      submitted_(false);
  }

  void submitted_(bool ok)
  {
    if (!ok) finish_(503, "action creation unavailable");
  }

  void completed_(bool ok)
  {
    finish_(ok ? 201 : 409,
      ok ? ZuCSpan{} : ZuCSpan{"concurrent or duplicate action"});
  }

  DB		*m_db = nullptr;
  Ztls::Random	*m_rng = nullptr;
  AppID		m_appID = 0;
  NameInput	m_input;
  IdemRequest	m_request;
  AdminDoneFn	m_complete;
  ActionID	m_actionID = 0;
  ZdbSagaID	m_sagaID = 0;
  bool		m_done = false;
};

class AppEnroll : public ZmHeap<AppEnroll>, public ZmPolymorph,
    public RequestHold {
friend inline ZuStringT<"Zum.zumd.daemon.admin.AppEnroll"> ZmNHeapID(AppEnroll *);

public:
  AppEnroll(ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng, Bytes dbKey,
      Issuer issuer,
      AppInput input, IdemRequest request, AdminDoneFn complete) :
    RequestHold{ZuMv(work)},
    m_db{db},
    m_rng{rng}, m_dbKey{ZuMv(dbKey)}, m_issuer{ZuMv(issuer)}, m_input{ZuMv(input)},
    m_request{ZuMv(request)},
    m_complete{ZuMv(complete)} { }

  void start()
  {
    ZuBArray<ClientCredentialEntropySize> random(
      ClientCredentialEntropySize, false);
	if (!m_db || !m_rng || !m_issuer.coreAppID || !m_input.name ||
	    !m_input.audience || !randomID(*m_rng, m_appID) ||
	    !m_rng->random(random)) {
      finish_(400, "invalid application enrollment");
      return;
    }
    m_clientID = m_input.name;
	m_secret = encode({random.data() + ClientIDEntropySize,
	    ClientSecretEntropySize});
	m_secretDigest.length(Ztls::SecretHash::Size, false);
	if (!Ztls::secretHash(*m_rng, ZuBSpan{m_secret}, m_secretDigest)) {
	finish_(503, "secret generation failed");
	return;
    }
    int64_t now = Zm::now().sec();
    SignKey signKey;
    String keyID;
    keyID << "app_" << m_appID << "_1";
    if (!appIssuer(m_issuer.id, m_appID, m_appIssuer) ||
	!signKeyCreate(*m_rng, m_dbKey, m_appIssuer, keyID, now, signKey)) {
      finish_(503, "application signing-key generation failed");
      return;
    }
    if (!m_input.label) m_input.label = m_input.name;
    ZdbSagaID sagaID;
    if (!m_db || !randomID(*m_rng, sagaID)) {
      finish_(503, "saga ID generation failed");
      return;
    }
    AppEnrollmentArgs enrollment{.appID = m_appID,
      .appName = ZuMv(m_input.name), .appLabel = ZuMv(m_input.label),
      .audience = ZuMv(m_input.audience), .signKey = ZuMv(signKey),
      .clientID = m_clientID, .secretDigest = ZuMv(m_secretDigest),
      .created = now,
      .catalogPublishOp = MgmtOp::catalogPublish,
      .operationQueryOp = MgmtOp::operationQuery,
      .request = ZuMv(m_request)};
    if (!sagaSubmit(m_db, sagaID, Zum::appEnrollment(ZuMv(enrollment)),
        [self = ZmRef<AppEnroll>{this}](bool ok) mutable {
          if (!ok) self->finish_(503, "application enrollment failed");
        }, [self = ZmRef<AppEnroll>{this}](bool ok) mutable {
          self->finish_(ok ? 201 : 503,
            ok ? ZuCSpan{} : ZuCSpan{"application enrollment failed"});
        })) finish_(503, "application enrollment unavailable");
  }

private:
  void finish_(unsigned status, ZuCSpan message)
  {
    if (m_done) return;
    m_done = true;
    auto complete = ZuMv(m_complete);
    if (status != 201) {
      if (m_secret && m_secret.mutable_())
	ZuClear(m_secret);
      String body = adminJSON(AdminError{
        status == 409 ? "conflict" :
          status == 400 ? "invalid_request" : "unavailable",
        message, {}});
      complete(AdminResult{ZuMv(body), status});
      return;
    }
    String body = adminJSON(AdminEnrollReply{{m_appID, m_clientID,
      m_secret, m_appIssuer, rowETag(2)}});
    ZuClear(m_secret);
    m_secret.null();
    StringVec ids;
    String id;
    id << m_appID;
    ids.push(ZuMv(id));
    ids.push(m_clientID);
    complete(AdminResult{ZuMv(body), 201, ZuMv(ids)});
  }

  DB		*m_db = nullptr;
  Ztls::Random	*m_rng = nullptr;
  Bytes		m_dbKey;
  Issuer	m_issuer;
  AppInput	m_input;
  IdemRequest	m_request;
  AdminDoneFn	m_complete;
  AppID		m_appID = 0;
  String	m_appIssuer;
  String	m_clientID;
  String	m_secret;
  Bytes		m_secretDigest;
  bool		m_done = false;
};

template <typename Table, typename Present>
class CatalogRetire : public ZmHeap<CatalogRetire<Table, Present>>, public ZmObject,
    public RequestHold {
friend inline ZuStringT<"Zum.zumd.daemon.admin.CatalogRetire"> ZmNHeapID(CatalogRetire *);

  using T = Table::T;
  using Tuple = Table::Tuple;
  using Key = Table::template Key<0>;
public:
  CatalogRetire(
      ZmRef<ZmPolymorph> work,
      Table *table, AppID appID, uint64_t revision, int64_t updated,
      CatalogRows *rows, Present present, SagaFn complete) :
    RequestHold{ZuMv(work)},
    m_table{table}, m_appID{appID}, m_revision{revision}, m_updated{updated},
    m_rows{rows}, m_present{ZuMv(present)}, m_complete{ZuMv(complete)},
    m_key{ZuFwdTuple(appID, 0)} { }
  void start(bool first = true)
  {
    m_count = 0;
    m_table->run(0, [self = ZmRef<CatalogRetire>{this}, first]() mutable {
      auto key = self->m_key;
      self->m_table->template nextRows<0>(ZuMv(key), first, PageSize,
	[self = ZuMv(self)](ZuUnion<void, Tuple> result, unsigned count) mutable {
	  self->receive_(ZuMv(result), count);
	});
    });
  }
private:
  enum { PageSize = AdminQueryLimit::Results };
  void receive_(ZuUnion<void, Tuple> result, unsigned count)
  {
    if (result.template is<Tuple>()) {
      auto tuple = ZuMv(result).template p<Tuple>();
      m_count = count;
      m_key = ZuStructKey<0>(tuple);
      ZuTupleCall(ZuMv(tuple), [this](auto &&...args) {
	T before{ZuFwd<decltype(args)>(args)...};
	if (before.appID != m_appID) { m_end = true; return; }
	if (before.origin != Origin::Standard || m_present(before)) return;
	if (before.owner) { m_ok = false; return; }
	if (before.state != State::Active) return;
        if (before.tombstone) return;
	if (before.version == UINT64_MAX) { m_ok = false; return; }
	T after = before;
	after.state = State::Disabled;
	after.catalogRevision = m_revision;
	++after.version;
	after.updated = m_updated;
	m_rows->change(before, after);
      });
      return;
    }
    if (m_ok && !m_end && m_count == PageSize) { start(false); return; }
    auto complete = ZuMv(m_complete);
    complete(m_ok);
  }
  Table *m_table;
  AppID m_appID;
  uint64_t m_revision;
  int64_t m_updated;
  CatalogRows *m_rows;
  Present m_present;
  SagaFn m_complete;
  Key m_key;
  unsigned m_count = 0;
  bool m_ok = true;
  bool m_end = false;
};

class CatalogPublish : public ZmHeap<CatalogPublish>, public ZmPolymorph,
    public RequestHold {
friend inline ZuStringT<"Zum.zumd.daemon.admin.CatalogPublish"> ZmNHeapID(CatalogPublish *);

public:
  CatalogPublish(ZmRef<ZmPolymorph> work, DB *db, Ztls::Random *rng, AppID appID,
      CatalogInput input, String ifMatch, IdemRequest request, AdminDoneFn complete) :
    RequestHold{ZuMv(work)},
    m_db{db}, m_rng{rng}, m_appID{appID}, m_input{ZuMv(input)},
    m_ifMatch{ZuMv(ifMatch)}, m_complete{ZuMv(complete)}
    { m_change.request = ZuMv(request); }

  void start()
  {
    if (!m_db || !m_rng || !m_appID || !m_input.revision ||
	!m_input.digest || !validate_()) {
      fail_(400, "invalid_request", "invalid catalog manifest");
      return;
    }
    m_digest.length(ZuBase64URL::declen(m_input.digest.length()), false);
    if (ZuBase64URL::decode(m_digest, ZuBSpan{m_input.digest}) !=
	m_digest.length() || m_digest.length() != 32) {
      fail_(400, "invalid_request", "catalog digest must be SHA-256");
      return;
    }
    auto apps = m_db->apps;
    apps->run(0, [self = ZmRef<CatalogPublish>{this}, apps]() mutable {
      auto key = ZuMvTuple(self->m_appID);
      apps->find<0>(0, ZuMv(key), [self = ZuMv(self)](
	  ZdbRowRef<App> row) mutable {
	if (!row || row->data().state != State::Active || row->data().owner) {
	  self->fail_(404, "not_found", "application not found");
	  return;
	}
	self->m_app = row->data();
	self->m_replay = self->m_input.revision == self->m_app.catalogRevision &&
	  Ztls::ctEqual(self->m_digest, self->m_app.catalogDigest);
	String expected{"\"catalog-"};
	expected << self->m_app.catalogRevision << '"';
	if (!self->m_replay && self->m_input.revision <= self->m_app.catalogRevision) {
	  self->fail_(409, "conflict", "catalog revision conflict");
	  return;
	}
	if (!self->m_replay && !self->m_ifMatch) {
	  self->fail_(428, "precondition_required",
	    "catalog If-Match is required");
	  return;
	}
	if (!self->m_replay && self->m_ifMatch != expected) {
	  self->fail_(412, "precondition_failed", "catalog ETag mismatch");
	  return;
	}
	if (!self->digest_()) {
	  self->fail_(400, "invalid_request", "catalog content digest mismatch");
	  return;
	}
	self->m_change.before = self->m_app;
	self->m_change.after = self->m_app;
	self->m_change.after.updated = Zm::now().sec();
	self->m_nextActionID = self->m_app.nextActionID;
	self->m_actionIDs.length(self->m_input.catalog.actions.length());
	self->m_roleIDs.length(self->m_input.catalog.roles.length());
	self->action_();
      });
    });
  }

private:
  bool digest_() const
  {
    String json;
    ZfJSON::save(json, m_input.catalog);
    ZuBArray<Ztls::MD<>::Size> digest;
    digest.length(Ztls::MD<>::Size);
    Ztls::MD<> md;
    md.update(ZuBSpan{json});
    md.finish(digest);
    return Ztls::ctEqual(digest, m_digest);
  }

  bool validate_()
  {
    unsigned actionCount = m_input.catalog.actions.length();
    unsigned roleCount = m_input.catalog.roles.length();
    unsigned clientCount = m_input.catalog.clients.length();
    if (!actionCount || actionCount > CatalogLimit::Actions ||
        roleCount > CatalogLimit::Roles || clientCount > CatalogLimit::Clients)
      return false;
    uint64_t total = uint64_t(actionCount) + roleCount + clientCount;
    if (total > CatalogLimit::TotalItems) return false;
    for (unsigned i = 0; i < actionCount; ++i) {
      const auto &action = m_input.catalog.actions[i];
      if (!action.name) return false;
      if (m_actionNames.find(action.name)) return false;
      m_actionNames.add(CatalogName{action.name, i});
    }
    for (unsigned i = 0; i < roleCount; ++i) {
      const auto &role = m_input.catalog.roles[i];
      if (!role.name) return false;
      if (m_roleNames.find(role.name)) return false;
      m_roleNames.add(CatalogName{role.name, i});
      unsigned roleActionCount = role.actions.length();
      if (roleActionCount > CatalogLimit::RoleActions) return false;
      ZtBitmap seen;
      seen.length(actionCount);
      for (unsigned a = 0; a < roleActionCount; ++a) {
	const auto &name = role.actions[a];
	int action = actionIndex(name);
	if (action < 0 || seen[action]) return false;
	seen.set(action);
      }
    }
    CatalogNames clientNames;
    unsigned clientIndex = 0;
    for (const auto &client: m_input.catalog.clients) {
      if (!client.id || client.redirectURIs.length() > CatalogLimit::ClientRedirects ||
          client.roles.length() > CatalogLimit::ClientRoles) return false;
      if (clientNames.find(client.id)) return false;
      clientNames.add(CatalogName{client.id, clientIndex});
      ZtBitmap seen;
      seen.length(roleCount);
      for (const auto &name: client.roles) {
	int role = roleIndex(name);
	if (role < 0 || seen[role]) return false;
	seen.set(role);
      }
      total += client.redirectURIs.length() + client.roles.length();
      if (total > CatalogLimit::TotalItems) return false;
      ++clientIndex;
    }
    return true;
  }

  void fail_(unsigned status, ZuCSpan error, ZuCSpan message)
  {
    if (m_done) return;
    m_done = true;
    auto complete = ZuMv(m_complete);
    complete(adminErrorResult(status, error, message));
  }

  void success_()
  {
    if (m_done) return;
    m_done = true;
    String etag{"catalog-"};
    etag << m_input.revision;
    String json = adminJSON(AdminCatalogReply{{
      m_appID, m_input.revision, ZuMv(etag)}});
    StringVec ids;
    String id;
    id << m_appID;
    ids.push(ZuMv(id));
    auto complete = ZuMv(m_complete);
    complete(AdminResult{ZuMv(json), 200, ZuMv(ids)});
  }

  int actionIndex(const String &name) const
  {
    auto item = m_actionNames.find(name);
    return item ? int(item->data().index) : -1;
  }

  int roleIndex(const String &name) const
  {
    auto item = m_roleNames.find(name);
    return item ? int(item->data().index) : -1;
  }

  void action_()
  {
    if (m_offset >= m_input.catalog.actions.length()) {
      m_offset = 0;
      role_();
      return;
    }
    unsigned index = m_offset++;
    auto table = m_db->actions;
    String name = m_input.catalog.actions[index].name;
    table->run(0, [self = ZmRef<CatalogPublish>{this}, table, index,
	name = ZuMv(name)]() mutable {
      auto key = ZuMvTuple(self->m_appID, ZuMv(name));
      table->find<1>(0, ZuMv(key), [
	  self = ZuMv(self), index](ZdbRowRef<Action> row) mutable {
	if (row) {
	  auto action = row->data();
	  if (action.origin != Origin::Standard || action.owner) {
	    self->fail_(409, "conflict", "catalog action name is reserved");
	    return;
	  }
	  self->m_actionIDs[index] = action.id;
	  if (self->m_replay && !action.tombstone) { self->action_(); return; }
	  action.label = self->m_input.catalog.actions[index].label;
	  if (!action.label) action.label = action.name;
	  action.catalogRevision = self->m_input.revision;
	  if (action.tombstone) {
	    action.tombstone = false;
	    action.state = State::Active;
	  }
	  ++action.version;
	  action.updated = self->m_change.after.updated;
	  self->m_change.actions.change(row->data(), action);
	  self->action_();
	  return;
	}
	if (self->m_nextActionID == UINT32_MAX) {
	  self->fail_(409, "conflict", "application action space exhausted");
	  return;
	}
	int64_t now = Zm::now().sec();
	Action action{.appID = self->m_appID,
	  .id = self->m_nextActionID++,
	  .name = self->m_input.catalog.actions[index].name,
	  .label = self->m_input.catalog.actions[index].label,
	  .state = State::Active, .origin = Origin::Standard,
	  .catalogRevision = self->m_input.revision, .version = 1,
	  .created = now, .updated = now};
	if (!action.label) action.label = action.name;
	self->m_actionIDs[index] = action.id;
	self->m_change.actions.add(action);
	self->action_();
      });
    });
  }

  void role_()
  {
    if (m_offset >= m_input.catalog.roles.length()) {
      m_offset = 0;
      client_();
      return;
    }
    unsigned index = m_offset++;
    ZtBitmap actions;
    actions.length(m_nextActionID);
    for (auto &name: m_input.catalog.roles[index].actions) {
      int action = actionIndex(name);
      if (action < 0) {
	fail_(400, "invalid_request", "role action is unavailable");
	return;
      }
      actions.set(m_actionIDs[action]);
    }
    auto table = m_db->roles;
    String name = m_input.catalog.roles[index].name;
    table->run(0, [self = ZmRef<CatalogPublish>{this}, table, index,
	name = ZuMv(name), actions = ZuMv(actions)]() mutable {
      auto key = ZuMvTuple(self->m_appID, ZuMv(name));
      table->find<1>(0, ZuMv(key), [
	  self = ZuMv(self), index, actions = ZuMv(actions)](
	    ZdbRowRef<Role> row) mutable {
	if (row) {
	  auto role = row->data();
	  if (role.origin != Origin::Standard || role.owner) {
	    self->fail_(409, "conflict", "catalog role name is reserved");
	    return;
	  }
	  self->m_roleIDs[index] = role.id;
	  if (self->m_replay && !role.tombstone) { self->role_(); return; }
	  role.label = self->m_input.catalog.roles[index].label;
	  if (!role.label) role.label = role.name;
	  role.actions = ZuMv(actions);
	  role.catalogRevision = self->m_input.revision;
	  if (role.tombstone) {
	    role.tombstone = false;
	    role.state = State::Active;
	  }
	  ++role.version;
	  role.updated = self->m_change.after.updated;
	  self->m_change.roles.change(row->data(), role);
	  self->role_();
	  return;
	}
	uint64_t id;
	if (!randomID(*self->m_rng, id)) {
	  self->fail_(503, "unavailable", "role ID generation failed");
	  return;
	}
	int64_t now = Zm::now().sec();
	Role role{.appID = self->m_appID, .id = id,
	  .name = self->m_input.catalog.roles[index].name,
	  .label = self->m_input.catalog.roles[index].label,
	  .actions = ZuMv(actions), .state = State::Active,
	  .origin = Origin::Standard,
	  .catalogRevision = self->m_input.revision, .version = 1,
	  .created = now, .updated = now};
	if (!role.label) role.label = role.name;
	self->m_roleIDs[index] = id;
	self->m_change.roles.add(role);
	self->role_();
      });
    });
  }

  void client_()
  {
    if (m_offset >= m_input.catalog.clients.length()) {
      m_offset = 0;
      retire_();
      return;
    }
    unsigned index = m_offset++;
    const auto &input = m_input.catalog.clients[index];
    ClientProfile::T profile = clientProfile(input.profile);
    if (!input.id || profile < 0 || profile == ClientProfile::Server ||
        !clientConfigValid(profile, input.grants, input.refreshAllowed,
          input.redirectURIs)) {
      fail_(400, "invalid_request", "invalid catalog client");
      return;
    }
    auto table = m_db->clients;
    String id = input.id;
    table->run(0, [self = ZmRef<CatalogPublish>{this}, table, index,
	 id = ZuMv(id), profile]() mutable {
      table->find<0>(0, ZuFwdTuple(ZuMv(id)), [self = ZuMv(self), index,
		 profile](ZdbRowRef<Client> row) mutable {
	const auto &input = self->m_input.catalog.clients[index];
	Client next;
	if (row) {
	  if (row->data().appID != self->m_appID || row->data().owner) {
	    self->fail_(409, "conflict", "catalog client belongs to another application");
	    return;
	  }
	  if (row->data().profile != profile) {
	    self->fail_(409, "conflict", "catalog client profile is immutable");
	    return;
	  }
	  next = row->data();
	  if (self->m_replay && next.state == State::Active) {
	    self->clientAccess_(index, next.id);
	    return;
	  }
	  next.label = input.label;
	  if (!next.label) next.label = input.id;
	  next.redirects = input.redirectURIs;
	  next.grants = input.grants;
	  next.refreshAllowed = input.refreshAllowed;
	  next.identityScopes = input.identityScopes;
	  next.profile = profile;
	  next.state = State::Active;
	  if (next.version == UINT64_MAX) {
	    self->fail_(409, "conflict", "catalog client version exhausted");
	    return;
	  }
	  ++next.version;
	  self->m_change.clients.change(row->data(), next);
	} else {
	  int64_t now = self->m_change.after.updated;
	  next = Client{.id = input.id, .appID = self->m_appID,
	    .label = input.label, .redirects = input.redirectURIs,
	    .created = now, .updated = now, .profile = profile,
	    .grants = input.grants,
	    .refreshAllowed = input.refreshAllowed,
	    .identityScopes = input.identityScopes, .state = State::Active,
	    .version = 1};
	  if (!next.label) next.label = next.id;
	  self->m_change.clients.add(next);
	}
	self->clientAccess_(index, next.id);
      });
    });
  }

  void clientAccess_(unsigned index, const String &clientID)
  {
    IDVec roleIDs;
    for (auto &name: m_input.catalog.clients[index].roles) {
      int role = roleIndex(name);
      if (role < 0) {
	fail_(400, "invalid_request", "client role is unavailable");
	return;
      }
      roleIDs.push(m_roleIDs[role]);
    }
    auto table = m_db->clientAccess;
    table->run(0, [self = ZmRef<CatalogPublish>{this}, table, index,
	 roleIDs = ZuMv(roleIDs), clientID = String{clientID}]() mutable {
      auto key = ZuMvTuple(ZuMv(clientID), self->m_appID);
      table->find<0>(0, ZuMv(key),
	[self = ZuMv(self), index, roleIDs = ZuMv(roleIDs)](
	    ZdbRowRef<ClientAccess> row) mutable {
	  if (row) {
	    if (row->data().owner || row->data().version == UINT64_MAX) {
	      self->fail_(409, "conflict", "catalog client access is busy");
	      return;
	    }
	    bool same = row->data().state == State::Active &&
	      row->data().roleIDs.length() == roleIDs.length();
	    if (same)
	      for (unsigned i = 0; i < roleIDs.length(); ++i)
		if (row->data().roleIDs[i] != roleIDs[i]) { same = false; break; }
	    if (self->m_replay && same) {
	      self->client_();
	      return;
	    }
	    ClientAccess next = row->data();
	    next.roleIDs = ZuMv(roleIDs);
	    next.state = State::Active;
	    ++next.version;
	    ++next.authVersion;
	    next.updated = self->m_change.after.updated;
	    self->m_change.clientAccess.change(row->data(), next);
	  } else {
	    ClientAccess next{.clientID = self->m_input.catalog.clients[index].id,
	      .appID = self->m_appID, .roleIDs = ZuMv(roleIDs),
	      .state = State::Active, .version = 1,
	      .created = self->m_change.after.updated,
	      .updated = self->m_change.after.updated};
	    self->m_change.clientAccess.add(next);
	  }
	  self->client_();
	});
    });
  }

  template <typename Table, typename Present>
  void retire_(Table *table, CatalogRows &rows, Present present)
  {
    ZmRef<CatalogRetire<Table, Present>> retire =
      new CatalogRetire<Table, Present>{work(), table, m_appID, m_input.revision,
	m_change.after.updated, &rows, ZuMv(present),
	[self = ZmRef<CatalogPublish>{this}](bool ok) mutable {
	  if (!ok) { self->fail_(409, "conflict", "catalog retirement conflict"); return; }
	  ++self->m_retire;
	  self->retire_();
	}};
    retire->start();
  }

  void retire_()
  {
    if (m_replay) { finish_(); return; }
    switch (m_retire) {
      case 0:
	retire_(m_db->actions, m_change.actions,
	  [this](const Action &action) { return actionIndex(action.name) >= 0; });
	break;
      case 1:
	retire_(m_db->roles, m_change.roles,
	  [this](const Role &role) { return roleIndex(role.name) >= 0; });
	break;
      default: finish_(); break;
    }
  }

  void finish_()
  {
    if (m_replay && !m_change.actions.added && !m_change.actions.changed &&
	!m_change.roles.added && !m_change.roles.changed &&
	!m_change.clients.added && !m_change.clients.changed &&
	!m_change.clientAccess.added && !m_change.clientAccess.changed) {
      m_change.after = m_change.before;
    } else {
      auto &app = m_change.after;
      if (app.version == UINT64_MAX || app.authVersion == UINT64_MAX) {
	fail_(409, "conflict", "application version exhausted"); return;
      }
      app.nextActionID = m_nextActionID;
      app.catalogRevision = m_input.revision;
      app.catalogDigest = m_digest;
      ++app.authVersion;
      ++app.version;
    }
    ZdbSagaID id;
    if (!randomID(*m_rng, id)) {
      fail_(503, "unavailable", "saga ID generation failed"); return;
    }
    SagaRef saga = catalogPublish(ZuMv(m_change));
    if (!sagaSubmit(m_db, id, ZuMv(saga),
	[self = ZmRef<CatalogPublish>{this}](bool ok) mutable {
	  if (!ok) self->fail_(503, "unavailable", "catalog publication unavailable");
	}, [self = ZmRef<CatalogPublish>{this}](bool ok) mutable {
	  if (ok) self->success_();
	  else self->fail_(409, "conflict", "catalog publication conflict");
	})) fail_(503, "unavailable", "catalog publication unavailable");
  }

  DB		*m_db;
  Ztls::Random	*m_rng = nullptr;
  AppID		m_appID = 0;
  CatalogInput	m_input;
  String	m_ifMatch;
  AdminDoneFn	m_complete;
  Bytes		m_digest;
  App		m_app;
  CatalogPublishArgs m_change;
  ActionID	m_nextActionID = 0;
  ActionIDVec	m_actionIDs;
  IDVec		m_roleIDs;
  // Names borrow the immutable manifest, which outlives both indexes.
  CatalogNames	m_actionNames;
  CatalogNames	m_roleNames;
  unsigned	m_offset = 0;
  unsigned	m_retire = 0;
  bool		m_done = false;
  bool		m_replay = false;
};

String Daemon::error_(ZuCSpan error, ZuCSpan message)
{
  return adminJSON(AdminError{error, message, {}});
}

String Daemon::correlation_()
{
  Bytes random;
  random.length(16, false);
  if (!m_rng.random(random)) return {};
  String id;
  id.length(ZuBase64URL::enclen(random.length()));
  id.length(ZuBase64URL::encode(id.span(), random));
  ZuClear(random);
  return id;
}

String Daemon::correlate(String json, ZuCSpan id)
{
  if (!id) return json;
  ZuPtr<ZfJSON::AnyNode> owner;
  AdminJSON parsed;
  if (!adminJSONParse(json, owner, parsed) ||
      !owner->has<ZfJSON::AnyNode::Object>()) return json;
  auto handler = ZfJSON::handler<AdminError>(owner);
  if (!handler.valid) return json;
  auto error = handler.ctor();
  if (!error.error || !error.message || error.correlationID) return json;
  error.correlationID = id;
  return adminJSON(ZuMv(error));
}

void Daemon::adminRequest_4(
    const Work &, int op, String actor, AppID appID,
    String target, String correlationID, AdminResult result,
    AdminDoneFn complete)
{
  if (!managementAudited(op)) {
    complete(ZuMv(result));
    return;
  }
  Audit audit = managementAuditRecord(m_config.issuer, op, ZuMv(actor), appID,
    ZuMv(target), correlationID, result.status, Zm::now().sec());
  logEvent(ZuMv(audit));
  complete(ZuMv(result));
}

String Daemon::issuerJSON(const Issuer &issuer)
{
  return adminJSON(AdminIssuerReply{{AdminIssuerItem{
    issuer.id, issuer.schemaVersion, issuer.coreAppID,
    BootstrapPhase::name(issuer.bootstrapPhase)}}});
}

static String adminOperationCursorEncode(
    ZuBSpan secret, int operation, unsigned last)
{
  constexpr unsigned headerLength = 3;
  constexpr unsigned macLength = Ztls::HMAC<>::Size;
  Bytes raw;
  raw.length(headerLength + macLength, false);
  raw[0] = 1;
  raw[1] = uint8_t(operation);
  raw[2] = uint8_t(last);
  Ztls::HMAC<> hmac;
  hmac.start(secret);
  hmac.update({raw.data(), headerLength});
  hmac.finish({raw.data() + headerLength, macLength});
  String encoded;
  encoded.length(ZuBase64URL::enclen(raw.length()));
  encoded.length(ZuBase64URL::encode(encoded.span(), raw));
  ZuClear(raw);
  return encoded;
}

static bool adminOperationCursorDecode(
    ZuBSpan secret, int operation, ZuCSpan encoded, unsigned &first)
{
  constexpr unsigned headerLength = 3;
  constexpr unsigned macLength = Ztls::HMAC<>::Size;
  Bytes raw;
  raw.length(ZuBase64URL::declen(encoded.length()), false);
  int length = ZuBase64URL::decode(raw, ZuBSpan{encoded});
  if (length != int(headerLength + macLength)) return false;
  raw.length(unsigned(length));
  ZuBArray<macLength> digest(macLength, false);
  Ztls::HMAC<> hmac;
  hmac.start(secret);
  hmac.update({raw.data(), headerLength});
  hmac.finish(digest);
  bool valid = raw[0] == 1 && raw[1] == uint8_t(operation) &&
    raw[2] < MgmtOp::N && Ztls::ctEqual(digest,
      {raw.data() + headerLength, macLength});
  if (valid) first = unsigned(raw[2]) + 1;
  ZuClear(raw);
  return valid;
}

String Daemon::operationsJSON(
    unsigned first, unsigned limit, ZuBSpan secret)
{
  AdminOperationsReply reply;
  unsigned end = first, count = 0;
  while (end < MgmtOp::N && count < limit) {
    unsigned op = end++;
    const auto *route = managementRoute(op);
    if (!route) continue;
    ++count;
    reply.items.push(AdminOperationItem{op, MgmtOp::name(op),
      managementAction(op), Zhttp::Method::name(route->method), route->path});
  }
  while (end < MgmtOp::N && !managementRoute(end)) ++end;
  if (end < MgmtOp::N)
    reply.nextCursor = adminOperationCursorEncode(
      secret, MgmtOp::operationQuery, end - 1);
  return adminJSON(ZuMv(reply));
}

template <typename Record, typename Key>
static String adminCursorEncode(
    ZuBSpan secret, int operation, AppID appID, const Key &key)
{
  constexpr unsigned headerLength = 10;
  constexpr unsigned macLength = Ztls::HMAC<>::Size;
  constexpr unsigned align = Zfb::BufferAlign<Key>::N;
  constexpr unsigned headRoom = (headerLength + align - 1) & ~(align - 1);
  static ZiMultiplex mx{ZiMxParams{}.scheduler(
    [](auto &params) { params.id("Zum.Admin.Cursor"); })};
  static auto allocator = mx.allocator<Zi::IOBufType::App, ZiIOBuf, ZiIOBuf_DefltSize,
    ZiIOBuf_Align, ZuStringT<"Zum.Admin.Cursor">, ZiIOBuf_DefltVHMaxSize>();
  Zfb::IOBuilder<align> fbb{allocator->allocBuf(), align,
    100U<<20, macLength, headRoom};
  fbb.finish(Zfb::save(fbb, key));
  auto raw = fbb.buf();
  if (!raw) return {};
  raw->skip -= headerLength;
  raw->length += headerLength;
  auto data = raw->data();
  data[0] = 1;
  data[1] = uint8_t(operation);
  ZuBigEndian<uint64_t> app{appID};
  memcpy(data + 2, &app, sizeof(app));
  Ztls::HMAC<> hmac;
  hmac.start(secret);
  hmac.update(raw->cspan());
  hmac.finish({raw->end(), macLength});
  raw->length += macLength;
  String encoded;
  encoded.length(ZuBase64URL::enclen(raw->length));
  encoded.length(ZuBase64URL::encode(encoded.span(), raw->cspan()));
  ZuClear(raw->span());
  return encoded;
}

template <typename Table, unsigned KeyID = 0>
static bool adminCursorDecode(
    ZuBSpan secret, int operation, AppID appID, ZuCSpan encoded,
    typename Table::template Key<KeyID> &key)
{
  constexpr unsigned headerLength = 10;
  constexpr unsigned macLength = Ztls::HMAC<>::Size;
  if (encoded.length() % 4 == 1) return false;
  for (auto c: encoded)
    if (!ZuBase64URL::is(c)) return false;
  Bytes raw;
  raw.length(ZuBase64URL::declen(encoded.length()), false);
  int length = ZuBase64URL::decode(raw, ZuBSpan{encoded});
  if (length < int(headerLength + macLength + 1)) return false;
  raw.length(unsigned(length));
  ZuBigEndian<uint64_t> app;
  memcpy(static_cast<void *>(&app), raw.data() + 2, sizeof(app));
  if (raw[0] != 1 || raw[1] != uint8_t(operation) || uint64_t(app) != appID)
    return false;
  unsigned dataLength = raw.length() - headerLength - macLength;
  ZuBArray<macLength> digest(macLength, false);
  Ztls::HMAC<> hmac;
  hmac.start(secret);
  hmac.update({raw.data(), headerLength + dataLength});
  hmac.finish(digest);
  if (!Ztls::ctEqual(digest,
      {raw.data() + headerLength + dataLength, macLength})) {
    ZuClear(raw);
    return false;
  }
  using Record = Table::T;
  ZuBSpan bytes{raw.data() + headerLength, dataLength};
  if (!Zfb::verify<Record>(bytes)) {
    ZuClear(raw);
    return false;
  }
  key = Zfb::load<typename Table::template Key<KeyID>>(bytes);
  ZuClear(raw);
  return true;
}

template <typename Table, typename Match, typename Group,
  unsigned KeyID>
class AdminQuery : public ZmHeap<AdminQuery<Table, Match, Group, KeyID>>, public ZmObject,
    public RequestHold {
friend inline ZuStringT<"Zum.zumd.daemon.admin.AdminQuery"> ZmNHeapID(AdminQuery *);

  using Tuple = Table::Tuple;
  using Record = Table::T;
  using Key = Table::template Key<KeyID>;

public:
  AdminQuery(ZmRef<ZmPolymorph> work, Table *table, Match match, unsigned limit, String cursor,
      int operation, AppID appID, Bytes secret, AdminDoneFn complete,
      Group group = {}) :
    RequestHold{ZuMv(work)},
    m_table{table}, m_match{ZuMv(match)}, m_limit{limit},
    m_cursor{ZuMv(cursor)}, m_operation{operation}, m_appID{appID},
    m_secret{ZuMv(secret)}, m_complete{ZuMv(complete)},
    m_group{ZuMv(group)} { }

  ~AdminQuery()
  {
    if (m_secret.mutable_()) ZuClear(m_secret);
  }

  void start()
  {
    if (!m_table || !m_limit || !m_secret || !m_complete) {
      finish_(adminErrorResult(503, "unavailable", "query unavailable"));
      return;
    }
    m_table->run(0, [self = ZmRef<AdminQuery>{this}]() mutable {
      if (self->m_cursor) {
        Key key;
        if (!adminCursorDecode<Table, KeyID>(self->m_secret, self->m_operation,
            self->m_appID, self->m_cursor, key)) {
          self->finish_(adminErrorResult(
            400, "invalid_request", "invalid query cursor"));
          return;
        }
        self->m_scanKey = ZuMv(key);
        self->scan_1();
      } else {
        self->scan_0();
      }
    });
  }

private:
  enum { ScanSize = AdminQueryLimit::Scan };

  void scan_0()
  {
    m_rawCount = 0;
    auto receive = [self = ZmRef<AdminQuery>{this}](
        ZuUnion<void, Tuple> result, unsigned count) mutable {
      self->receive_(ZuMv(result), count);
    };
    if constexpr (Group::N)
      m_table->template selectRows<KeyID>(ZuMv(m_group), ScanSize, ZuMv(receive));
    else
      m_table->template selectRows<KeyID>({}, ScanSize, ZuMv(receive));
  }

  void scan_1()
  {
    m_rawCount = 0;
    m_table->template nextRows<KeyID>(m_scanKey, false, ScanSize,
      [self = ZmRef<AdminQuery>{this}](ZuUnion<void, Tuple> result,
          unsigned count) mutable { self->receive_(ZuMv(result), count); });
  }

  void receive_(ZuUnion<void, Tuple> result, unsigned count)
  {
    if (m_done) return;
    if (result.template is<Tuple>()) {
      auto tuple = ZuMv(result).template p<Tuple>();
      m_rawCount = count;
      m_scanKey = ZuStructKey<KeyID>(tuple);
      if (!m_match(tuple)) return;
      if (m_count >= m_limit) { m_more = true; return; }
      m_lastKey = m_scanKey;
      ++m_count;
      String etag;
      if constexpr (HasVersion<Record>{}) {
        constexpr unsigned version =
          ZuTypeIndex<ZuStringT<"version">, ZuFieldIDs<Record>>{};
        etag = rowETag(tuple.template p<version>());
      }
      m_items.push(AdminEncoded{
	adminPublicJSON(tuple), ZuMv(etag)});
      return;
    }
    if (!m_more && m_rawCount == ScanSize) { scan_1(); return; }
    String nextCursor;
    if (m_more) nextCursor = adminCursorEncode<Record>(m_secret,
      m_operation, m_appID, m_lastKey);
    String body;
    if (!adminItemsJSON(m_items, ZuMv(nextCursor), body)) {
      finish_(adminErrorResult(503, "unavailable", "query encoding failed"));
      return;
    }
    finish_(AdminResult{ZuMv(body), 200});
  }

  void finish_(AdminResult result)
  {
    if (m_done) return;
    m_done = true;
    auto complete = ZuMv(m_complete);
    complete(ZuMv(result));
  }

  Table		*m_table = nullptr;
  Match		m_match;
  unsigned	m_limit = 0;
  String	m_cursor;
  int		m_operation = -1;
  AppID		m_appID = 0;
  Bytes		m_secret;
  AdminDoneFn	m_complete;
  Group		m_group;
  Key		m_scanKey;
  Key		m_lastKey;
  AdminEncodedVec m_items;
  unsigned	m_count = 0;
  unsigned	m_rawCount = 0;
  bool		m_more = false;
  bool		m_done = false;
};

template <unsigned KeyID = 0, typename Table, typename Match,
  typename Group = ZuTuple<>>
static void adminQueryIf(const ZmRef<ZmPolymorph> &work,
    Table *table, Match match, unsigned limit,
    String cursor, int operation, AppID appID, Bytes secret,
    AdminDoneFn complete, Group group = {})
{
  using Query = AdminQuery<Table, Match, Group, KeyID>;
  ZmRef<Query> query = new Query{
    work, table, ZuMv(match), limit, ZuMv(cursor), operation, appID, ZuMv(secret),
    ZuMv(complete), ZuMv(group)};
  query->start();
}

template <unsigned KeyID = 0, typename Table>
static void adminQuery(const ZmRef<ZmPolymorph> &work,
    Table *table, unsigned limit, String cursor,
    int operation, Bytes secret, AdminDoneFn complete)
{
  adminQueryIf<KeyID>(work, table, [](const auto &) { return true; }, limit,
    ZuMv(cursor), operation, 0, ZuMv(secret), ZuMv(complete));
}

template <unsigned KeyID, typename Table>
static void adminFind(const ZmRef<ZmPolymorph> &work,
    Table *table, typename Table::template Key<KeyID> key,
    AdminDoneFn complete)
{
  table->run(0, [scope = work, table, key = ZuMv(key),
      complete = ZuMv(complete)]() mutable {
    using Record = Table::T;
    table->template find<KeyID>(0, ZuMv(key), [scope = ZuMv(scope),
        complete = ZuMv(complete)](ZdbRowRef<Record> row) mutable {
      AdminEncodedVec encoded;
      if (row) {
	String etag;
	if constexpr (HasVersion<Record>{}) {
	  etag = rowETag(row->data().version);
	}
	encoded.push(AdminEncoded{
	  adminPublicJSON(row->data()), ZuMv(etag)});
      }
      String body;
      if (!adminItemsJSON(encoded, {}, body)) {
	complete(adminErrorResult(503, "unavailable", "query encoding failed"));
	return;
      }
      complete(AdminResult{ZuMv(body), 200});
    });
  });
}

template <unsigned Field, typename Table>
static void adminQueryApp(const ZmRef<ZmPolymorph> &work,
    Table *table, AppID appID, unsigned limit, String cursor,
    int operation, Bytes secret, AdminDoneFn complete)
{
  adminQueryIf(work, table, [appID](const auto &tuple) {
    return tuple.template p<Field>() == appID;
  }, limit, ZuMv(cursor), operation, appID, ZuMv(secret), ZuMv(complete));
}

bool Daemon::adminTargetApp(ZuCSpan target, AppID &appID)
{
  const ZuCSpan prefix = "/admin/apps/";
  if (target.prefix(prefix) != prefix.length()) return false;
  target.offset(prefix.length());
  auto slash = target.find<"/">();
  if (slash >= 0) target = {target.data(), unsigned(slash)};
  return adminUInt(target, appID) && appID;
}

static String rowETag(uint64_t version)
{
  String etag{"\"v"};
  etag << version << '"';
  return etag;
}

static AdminResult adminErrorResult(
    unsigned status, ZuCSpan error, ZuCSpan message)
{
  return AdminResult{adminJSON(AdminError{error, message, {}}), status};
}

template <typename Record>
static AdminResult adminItemResult(
    const Record &record, unsigned status, StringVec ids)
{
  String etag;
  if constexpr (HasVersion<Record>{}) etag = rowETag(record.version);
  String source = adminPublicJSON(record);
  ZuPtr<ZfJSON::AnyNode> owner;
  AdminJSON item;
  if (!adminJSONParse(source, owner, item) ||
      (etag && !adminJSONAddString(owner, "etag", etag.span())))
    return adminErrorResult(503, "unavailable", "response encoding failed");
  return AdminResult{adminJSON(AdminNullReply{ZuMv(item)}),
    status, ZuMv(ids)};
}

static bool stateBody(String &body, State::T &state)
{
  if (!body || body.length() > ServerLimitMax::JSON) return false;
  if (!body.mutable_()) body.length(body.length());
  auto parsed = ZfJSON::scan(body);
  if (parsed.p<0>() != int(body.length()) || !parsed.p<1>() ||
      !parsed.p<1>()->has<ZfJSON::AnyNode::Array>()) return false;
  auto &roots = parsed.p<1>()->data<ZfJSON::AnyNode::Array>();
  if (roots.length() != 1 || !roots[0]->has<ZfJSON::AnyNode::Object>())
    return false;
  auto handler = ZfJSON::handler<StateInput>(roots[0]);
  if (!handler.valid) return false;
  auto input = handler.ctor();
  State::T next = State::lookup(input.state);
  if (!input.state || next < 0 || next >= State::N ||
      next == State::Pending || next == State::Consumed) return false;
  state = next;
  return true;
}

static bool pathValue(
    ZuCSpan target, ZuCSpan prefix, ZuCSpan suffix, String &value)
{
  if (target.prefix(prefix) != prefix.length() ||
      target.length() <= prefix.length() + suffix.length()) return false;
  target.offset(prefix.length());
  if (suffix) {
    if (target.length() <= suffix.length()) return false;
    ZuCSpan tail{target.data() + target.length() - suffix.length(),
      suffix.length()};
    if (tail != suffix) return false;
  }
  if (suffix)
    target = {target.data(), target.length() - suffix.length()};
  if (!target || target.find<"/">() >= 0) return false;
  String decoded{target};
  auto result = ZfURI::eoc(decoded.span());
  if (result.p<0>() < 0 || result.p<1>() != int(target.length()) ||
      result.p<2>()) return false;
  decoded.length(unsigned(result.p<0>()));
  for (char c: decoded) if (!c) return false;
  value = ZuMv(decoded);
  return true;
}

static bool pathUInt(
    ZuCSpan target, ZuCSpan prefix, ZuCSpan suffix, uint64_t &value,
    bool allowZero = false)
{
  String encoded;
  if (!pathValue(target, prefix, suffix, encoded)) return false;
  return adminUInt(encoded, value) && (value || allowZero);
}

static bool pathBytes(
    ZuCSpan target, ZuCSpan prefix, ZuCSpan suffix, Bytes &value)
{
  String encoded;
  if (!pathValue(target, prefix, suffix, encoded)) return false;
  Bytes next;
  next.length(ZuBase64URL::declen(encoded.length()), false);
  if (ZuBase64URL::decode(next, ZuBSpan{encoded}) != next.length() || !next)
    return false;
  value = ZuMv(next);
  return true;
}

void Daemon::adminRequest_3(
    const Work &work, int op, Principal principal, AdminPermit permit,
    String target, String query, String body,
    String ifMatch, String ifNoneMatch, String idempotence,
    IdemRequest request, AdminDoneFn complete)
{
  QueryInput queryInput;
  if (!adminQueryInput(ZuMv(query), queryInput)) {
    complete(AdminResult{
      error_("invalid_request", "invalid query parameters"), 400});
    return;
  }
  if (!adminQueryFields(op, queryInput.seen)) {
    complete(AdminResult{
      error_("invalid_request", "unsupported query filter"), 400});
    return;
  }
  uint32_t filters = queryInput.seen &
    ~((1U<<QueryInput::Limit) | (1U<<QueryInput::Cursor));
  auto one = [](uint32_t value) { return !value || !(value & (value - 1)); };
  bool filterShape = one(filters);
  if (op == MgmtOp::operationQuery)
    filterShape = !filters || filters == ((1U<<QueryInput::Operation) |
      (1U<<QueryInput::IdempotencyKey));
  else if (op == MgmtOp::userQuery)
    filterShape = !filters || filters == (1U<<QueryInput::ID) ||
      filters == (1U<<QueryInput::Name) ||
      filters == ((1U<<QueryInput::Name) | (1U<<QueryInput::Source));
  if (!filterShape) {
    complete(AdminResult{
      error_("invalid_request", "conflicting query filters"), 400});
    return;
  }
  switch (op) {
    case MgmtOp::issuerQuery: {
      auto issuers = m_db->issuers;
      issuers->run(0, [credit = work, this, issuers,
          complete = ZuMv(complete)]() mutable {
        auto work = ZuMv(credit);
	String issuer = m_config.issuer;
	issuers->find<0>(0, ZuFwdTuple(ZuMv(issuer)), [credit = work,
	    complete = ZuMv(complete)](ZdbRowRef<Issuer> row) mutable {
          auto work = ZuMv(credit);
	  if (!row) {
	    complete(AdminResult{
	      error_("not_found", "issuer not found"), 404});
	    return;
	  }
	  complete(AdminResult{issuerJSON(row->data()), 200});
	});
      });
      return;
    }
    case MgmtOp::operationQuery:
      if (queryInput.idempotence && queryInput.operation) {
	int operation = MgmtOp::lookup(queryInput.operation);
	if (operation < 0 || operation >= MgmtOp::N) {
	  uint64_t id;
	  operation = adminUInt(queryInput.operation, id) && id < MgmtOp::N ? int(id) : -1;
	}
	if (!managementRoute(operation)) {
	  complete(AdminResult{
	    error_("invalid_request", "invalid operation filter"), 400});
	  return;
	}
	ActorKind::T kind = principal.authMethod ?
	  ActorKind::User : ActorKind::Client;
	adminFind<0>(work, m_db->requests, ZuFwdTuple(kind,
	  principal.subject, ActionID(operation),
	  ZuMv(queryInput.idempotence)), ZuMv(complete));
	return;
      }
      if (queryInput.idempotence || queryInput.operation) {
	complete(AdminResult{
	  error_("invalid_request",
	    "operation and idempotence must be supplied together"), 400});
	return;
      }
      {
	unsigned first = 0;
	if (queryInput.cursor && !adminOperationCursorDecode(m_config.dbKey,
	    op, queryInput.cursor, first)) {
	  complete(AdminResult{
	    error_("invalid_request", "invalid query cursor"), 400});
	  return;
	}
	complete(AdminResult{operationsJSON(first, queryInput.limit,
	  m_config.dbKey), 200});
	return;
      }
    case MgmtOp::appQuery:
      if (queryInput.id) {
	uint64_t id;
	if (!adminUInt(queryInput.id, id) || !id) break;
	adminFind<0>(work, m_db->apps, ZuFwdTuple(AppID{id}),
	  ZuMv(complete));
	return;
      }
      if (queryInput.name) {
	adminFind<1>(work, m_db->apps, ZuFwdTuple(ZuMv(queryInput.name)),
	  ZuMv(complete));
	return;
      }
      adminQuery(work, m_db->apps, queryInput.limit,
	ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	ZuMv(complete)); return;
    case MgmtOp::userQuery:
      if (queryInput.id) {
	uint64_t id;
	if (!adminUInt(queryInput.id, id) || !id) break;
	adminFind<0>(work, m_db->users, ZuFwdTuple(UserID{id}),
	  ZuMv(complete));
	return;
      }
      if (queryInput.name) {
	UserSource::T source = queryInput.source ?
	  UserSource::lookup(queryInput.source) : UserSource::Local;
	if (source < 0 || source >= UserSource::N) break;
	adminFind<2>(work, m_db->users,
	  ZuFwdTuple(source, ZuMv(queryInput.name)), ZuMv(complete));
	return;
      }
      adminQuery(work, m_db->users, queryInput.limit,
	ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	ZuMv(complete)); return;
    case MgmtOp::credentialQuery:
      if (queryInput.id) {
	Bytes id;
	id.length(ZuBase64URL::declen(queryInput.id.length()), false);
	if (!id || ZuBase64URL::decode(id, ZuBSpan{queryInput.id}) != id.length()) break;
	adminFind<0>(work, m_db->creds, ZuFwdTuple(ZuMv(id)), ZuMv(complete));
	return;
      }
      if (queryInput.userID) {
	uint64_t id;
	if (!adminUInt(queryInput.userID, id) || !id) break;
	adminQueryIf<1>(work, m_db->creds,
	  [id](const auto &row) { return row.template p<1>() == id; },
	  queryInput.limit, ZuMv(queryInput.cursor), op, id,
	  Bytes{m_config.dbKey}, ZuMv(complete), ZuFwdTuple(UserID{id}));
	return;
      }
      adminQuery(work, m_db->creds, queryInput.limit,
	ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	ZuMv(complete)); return;
    case MgmtOp::assignmentQuery:
    case MgmtOp::actionQuery:
    case MgmtOp::roleQuery:
    case MgmtOp::clientAccessQuery:
    case MgmtOp::adminAccessQuery:
    case MgmtOp::roleMapQuery: {
      AppID appID;
      if (!adminTargetApp(target, appID)) {
	complete(AdminResult{
	  error_("invalid_request", "invalid application path"), 400});
	return;
      }
      switch (op) {
	case MgmtOp::assignmentQuery:
	  if (queryInput.userID) {
	    uint64_t id;
	    if (!adminUInt(queryInput.userID, id) || !id) {
	      complete(AdminResult{
		error_("invalid_request", "invalid userID filter"), 400});
	      return;
	    }
	    adminFind<0>(work, m_db->assignments,
	      ZuFwdTuple(appID, UserID{id}), ZuMv(complete));
	    return;
	  }
	  adminQueryApp<0>(work, m_db->assignments, appID, queryInput.limit,
	    ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	    ZuMv(complete)); return;
	case MgmtOp::actionQuery:
	  if (queryInput.id) {
	    uint64_t id;
	    if (!adminUInt(queryInput.id, id) || id > UINT32_MAX) {
	      complete(AdminResult{
		error_("invalid_request", "invalid action id filter"), 400});
	      return;
	    }
	    adminFind<0>(work, m_db->actions,
	      ZuFwdTuple(appID, ActionID(id)), ZuMv(complete));
	    return;
	  }
	  if (queryInput.name) {
	    adminFind<1>(work, m_db->actions,
	      ZuFwdTuple(appID, ZuMv(queryInput.name)), ZuMv(complete));
	    return;
	  }
	  adminQueryApp<0>(work, m_db->actions, appID, queryInput.limit,
	    ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	    ZuMv(complete)); return;
	case MgmtOp::roleQuery:
	  if (queryInput.id) {
	    uint64_t id;
	    if (!adminUInt(queryInput.id, id) || !id) {
	      complete(AdminResult{
		error_("invalid_request", "invalid role id filter"), 400});
	      return;
	    }
	    adminFind<0>(work, m_db->roles,
	      ZuFwdTuple(appID, RoleID{id}), ZuMv(complete));
	    return;
	  }
	  if (queryInput.name) {
	    adminFind<1>(work, m_db->roles,
	      ZuFwdTuple(appID, ZuMv(queryInput.name)), ZuMv(complete));
	    return;
	  }
	  adminQueryApp<0>(work, m_db->roles, appID, queryInput.limit,
	    ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	    ZuMv(complete)); return;
	case MgmtOp::clientAccessQuery:
	  if (queryInput.clientID) {
	    adminFind<0>(work, m_db->clientAccess,
	      ZuFwdTuple(ZuMv(queryInput.clientID), appID), ZuMv(complete));
	    return;
	  }
	  adminQueryIf<1>(work, m_db->clientAccess, [](const auto &) { return true; },
	    queryInput.limit, ZuMv(queryInput.cursor), op, appID,
	    Bytes{m_config.dbKey}, ZuMv(complete), ZuTuple<AppID>{appID}); return;
	case MgmtOp::adminAccessQuery:
	  adminQueryApp<2>(work, m_db->adminAccess, appID, queryInput.limit,
	    ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	    ZuMv(complete)); return;
	default:
	  adminQueryIf<1>(work, m_db->roleMaps, [](const auto &) { return true; },
	    queryInput.limit, ZuMv(queryInput.cursor), op, appID,
	    Bytes{m_config.dbKey}, ZuMv(complete), ZuTuple<AppID>{appID}); return;
      }
    }
    case MgmtOp::clientQuery:
      if (queryInput.id || queryInput.clientID) {
	String id = queryInput.id ? ZuMv(queryInput.id) :
	  ZuMv(queryInput.clientID);
	adminFind<0>(work, m_db->clients, ZuFwdTuple(ZuMv(id)),
	  ZuMv(complete));
	return;
      }
      adminQuery(work, m_db->clients, queryInput.limit,
	ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	ZuMv(complete)); return;
    case MgmtOp::providerQuery:
      if (queryInput.id) {
	uint64_t id;
	if (!adminUInt(queryInput.id, id) || !id) break;
	adminFind<0>(work, m_db->providers, ZuFwdTuple(ProviderID{id}),
	  ZuMv(complete));
	return;
      }
      if (queryInput.name) {
	adminFind<1>(work, m_db->providers, ZuFwdTuple(ZuMv(queryInput.name)),
	  ZuMv(complete));
	return;
      }
      adminQuery(work, m_db->providers, queryInput.limit,
	ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	ZuMv(complete)); return;
    case MgmtOp::authPolicyQuery:
      if (queryInput.appID) {
	uint64_t id;
	if (!adminUInt(queryInput.appID, id) || !id) break;
	adminFind<0>(work, m_db->authPolicies, ZuFwdTuple(AppID{id}),
	  ZuMv(complete));
	return;
      }
      adminQuery(work, m_db->authPolicies, queryInput.limit,
	ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	ZuMv(complete)); return;
    case MgmtOp::identityQuery:
      adminQuery(work, m_db->extIdentities, queryInput.limit,
	ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	ZuMv(complete)); return;
    case MgmtOp::evidenceQuery:
      adminQuery<1>(work, m_db->evidence, queryInput.limit,
	ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	ZuMv(complete)); return;
    case MgmtOp::sessionQuery:
      adminQuery(work, m_db->sessions, queryInput.limit,
	ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	ZuMv(complete)); return;
    case MgmtOp::consentQuery:
      adminQuery(work, m_db->consents, queryInput.limit,
	ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	ZuMv(complete)); return;
    case MgmtOp::grantQuery:
      adminQuery(work, m_db->grants, queryInput.limit,
	ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	ZuMv(complete)); return;
    case MgmtOp::signKeyQuery:
      adminQuery(work, m_db->signKeys, queryInput.limit,
	ZuMv(queryInput.cursor), op, Bytes{m_config.dbKey},
	ZuMv(complete)); return;
    case MgmtOp::appUpdate: {
      uint64_t id;
      String label, unused;
      unsigned seen = 0;
      if (!pathUInt(target, "/admin/apps/", {}, id) ||
	  !stringPatchBody<false>(body, label, unused, seen)) break;
      if (!ifMatch) {
	complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	return;
      }
      ZmRef<AppEdit<AppChangeArgs>> change = new AppEdit<AppChangeArgs>{work, m_db, &m_rng,
	AppChangeArgs{.before = App{.id = id}, .ifMatch = ZuMv(ifMatch),
	  .label = ZuMv(label), .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::userUpdate: {
      uint64_t id;
      String profile, email;
      unsigned seen = 0;
      if (!pathUInt(target, "/admin/users/", {}, id) ||
	  !stringPatchBody<true>(body, profile, email, seen))
	break;
      if (!ifMatch) {
	complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	return;
      }
      ZmRef<AppEdit<UserEditArgs>> change = new AppEdit<UserEditArgs>{work, m_db, &m_rng,
	UserEditArgs{.before = User{.id = id}, .ifMatch = ZuMv(ifMatch),
	  .profile = ZuMv(profile), .request = ZuMv(request),
	  .email = ZuMv(email), .fields = uint8_t(seen)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::credentialUpdate: {
      Bytes id;
      String label, unused;
      unsigned seen = 0;
      if (!pathBytes(target, "/admin/credentials/", {}, id) ||
	  !stringPatchBody<false>(body, label, unused, seen)) break;
      if (!ifMatch) {
	complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	return;
      }
      ZmRef<AppEdit<CredEditArgs>> change = new AppEdit<CredEditArgs>{work, m_db, &m_rng,
	CredEditArgs{.before = Cred{.id = ZuMv(id)}, .ifMatch = ZuMv(ifMatch),
	  .label = ZuMv(label), .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::roleUpdate: {
      AppID appID;
      if (!adminTargetApp(target, appID)) break;
      String prefix{"/admin/apps/"};
      prefix << appID << "/roles/";
      uint64_t id;
      String label, unused;
      unsigned seen = 0;
      if (!pathUInt(target, prefix, {}, id) ||
	  !stringPatchBody<false>(body, label, unused, seen)) break;
      if (!ifMatch) {
	complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	return;
      }
      ZmRef<AppEdit<RoleEditArgs>> change = new AppEdit<RoleEditArgs>{work, m_db, &m_rng,
	RoleEditArgs{.app = App{.id = appID}, .before = Role{.appID = appID, .id = id},
	  .ifMatch = ZuMv(ifMatch), .request = ZuMv(request),
	  .kind = RoleEditArgs::Label, .label = ZuMv(label)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::appEnroll: {
      AppInput input;
      if (!idempotence || !adminBody(body, input)) {
	complete(AdminResult{
	  error_("invalid_request", !idempotence ?
	    "Idempotency-Key is required" :
	    "invalid application enrollment"), 400});
	return;
      }
      auto issuers = m_db->issuers;
      issuers->run(0, [credit = work, this, issuers, input = ZuMv(input),
	  request = ZuMv(request), complete = ZuMv(complete)]() mutable {
        auto work = ZuMv(credit);
	String issuer = m_config.issuer;
	issuers->find<0>(0, ZuFwdTuple(ZuMv(issuer)), [credit = work, this,
	    input = ZuMv(input), request = ZuMv(request), complete = ZuMv(complete)](
	      ZdbRowRef<Issuer> issuer) mutable {
          auto work = ZuMv(credit);
	  if (!issuer) {
	    complete(AdminResult{
	      error_("unavailable", "issuer is unavailable"), 503});
	    return;
	  }
	  ZmRef<AppEnroll> enroll = new AppEnroll{work, m_db, &m_rng,
	    Bytes{m_config.dbKey}, issuer->data(), ZuMv(input), ZuMv(request),
	    ZuMv(complete)};
	  enroll->start();
	});
      });
      return;
    }
    case MgmtOp::userInvite: {
      UserInput input;
      if (!idempotence || !adminBody(body, input) || !input.name) {
	complete(AdminResult{
	  error_("invalid_request",
	    !idempotence ? "Idempotency-Key is required" :
	    "invalid user invitation"), 400});
	return;
      }
      uint64_t id;
      if (!loginNormalize(input.name) || !randomID(m_rng, id)) {
	complete(AdminResult{
	  error_("invalid_request", "invalid local login name"), 400});
	return;
      }
      OpaqueToken capability;
      String issuer;
      if (!appIssuer(m_config.issuer, m_config.bootstrap.coreAppID, issuer) ||
	  !opaqueIssue(m_rng, capability)) {
	complete(adminErrorResult(503, "unavailable", "enrollment capability failed"));
	return;
      }
      int64_t now = Zm::now().sec();
      Grant grant{.id = ZuMv(capability.id),
	.appID = m_config.bootstrap.coreAppID, .userID = id, .created = now,
	.expires = now + 86400, .kind = GrantKind::Capability,
	.purpose = GrantPurpose::Enrollment, .state = State::Active,
	.issuer = ZuMv(issuer), .digest = ZuMv(capability.digest),
	.userName = input.name, .label = "Zum passkey", .actor = "precreated"};
      ZmRef<AppEdit<UserInviteArgs>> invite =
        new AppEdit<UserInviteArgs>{
          work, m_db, &m_rng,
          UserInviteArgs{.before = User{.id = id},
	  .values = User{.id = id, .name = ZuMv(input.name),
	    .profile = ZuMv(input.profile), .email = ZuMv(input.email)},
	  .grant = ZuMv(grant), .request = ZuMv(request)},
	[credit = work, issuer = m_config.issuer, token = ZuMv(capability.token),
	    complete = ZuMv(complete)](AdminResult result) mutable {
          auto work = ZuMv(credit);
	  if (result.status == 201) {
	    auto length = issuer.length();
	    if (length && issuer[length - 1] == '/') issuer.length(length - 1);
	    issuer << "/enroll?capability=" << token;
	    if (!adminAddItemString(result, "enrollment_url", issuer))
	      result = adminErrorResult(503, "unavailable", "response encoding failed");
	    ZuClear(issuer);
	  }
	  ZuClear(token);
	  complete(ZuMv(result));
	}};
      invite->start();
      return;
    }
    case MgmtOp::userRecover: {
      uint64_t userID;
      if (!idempotence ||
	  !pathUInt(target, "/admin/users/", "/recover", userID)) {
	complete(AdminResult{error_("invalid_request",
	  !idempotence ? "Idempotency-Key is required" :
	  "invalid user recovery"), 400});
	return;
      }
      if (!ifMatch) {
	complete(adminErrorResult(428, "precondition_required",
	  "If-Match is required"));
	return;
      }
      auto users = m_db->users;
      String actor = principal.subject;
      users->run(0, [credit = work, this, users, userID, actor = ZuMv(actor),
	  ifMatch = ZuMv(ifMatch), request = ZuMv(request), complete = ZuMv(complete)]() mutable {
        auto work = ZuMv(credit);
	users->find<0>(0, ZuFwdTuple(userID), [credit = work, this, userID,
	    actor = ZuMv(actor), ifMatch = ZuMv(ifMatch),
	    request = ZuMv(request), complete = ZuMv(complete)](ZdbRowRef<User> user) mutable {
          auto work = ZuMv(credit);
	  if (!user) {
	    complete(adminErrorResult(404, "not_found", "user not found"));
	    return;
	  }
	  if (ifMatch != rowETag(user->data().version)) {
	    complete(adminErrorResult(412, "precondition_failed", "ETag mismatch"));
	    return;
	  }
	  int64_t now = Zm::now().sec();
	  String issuer;
	  if (!appIssuer(m_config.issuer, m_config.bootstrap.coreAppID,
	      issuer)) {
	    complete(AdminResult{
	      error_("unavailable", "issuer is unavailable"), 503});
	    return;
	  }
	  bool started = recoveryIssue(work, m_requests, Zm::now() + ZuTime{10},
	    m_db, m_rng, RecoveryIssueConfig{
	      .issuer = ZuMv(issuer), .actor = ZuMv(actor),
	      .userID = userID, .now = now, .expires = now + 3600,
	      .version = user->data().version, .request = ZuMv(request)},
	    [credit = work, this, userID, complete](
		bool ok, String capability) mutable {
              auto work = ZuMv(credit);
	      if (!ok) {
		complete(AdminResult{
		  error_("conflict", "user cannot be recovered"), 409});
		return;
	      }
	      String url{m_config.issuer};
	      if (url[url.length() - 1] == '/') url.length(url.length() - 1);
	      url << "/enroll?purpose=recovery&capability=" << capability;
	      String json = adminJSON(AdminRecoveryReply{{userID, ZuMv(url)}});
	      ZuClear(capability);
	      complete(AdminResult{ZuMv(json), 200});
	    });
	  if (!started)
	    complete(AdminResult{
	      error_("unavailable", "recovery request unavailable"), 503});
	});
      });
      return;
    }
    case MgmtOp::roleAdd: {
      AppID appID;
      NameInput input;
      uint64_t id;
      if (!idempotence || !adminTargetApp(target, appID) ||
	  !adminBody(body, input) || !input.name || !randomID(m_rng, id)) {
	complete(AdminResult{
	  error_("invalid_request", "invalid role creation"), 400});
	return;
      }
      ZmRef<AppEdit<RoleAddArgs>> change =
        new AppEdit<RoleAddArgs>{
          work, m_db, &m_rng,
          RoleAddArgs{
	  .before = Role{.appID = appID, .id = id},
	  .values = Role{.appID = appID, .id = id,
	    .name = ZuMv(input.name), .label = ZuMv(input.label)},
	  .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::actionAdd: {
      AppID appID;
      NameInput input;
      if (!idempotence || !adminTargetApp(target, appID) ||
	  !adminBody(body, input) || !input.name) {
	complete(AdminResult{
	  error_("invalid_request", "invalid action creation"), 400});
	return;
      }
      ZmRef<ActionAdd> add = new ActionAdd{work, m_db, &m_rng,
	appID, ZuMv(input), ZuMv(request), ZuMv(complete)};
      add->start();
      return;
    }
    case MgmtOp::assignmentAdd: {
      AppID appID;
      AssignmentInput input;
      if (!idempotence || !adminTargetApp(target, appID) ||
	  !adminBody(body, input) || !input.userID || input.roleIDs) {
	complete(AdminResult{
	  error_("invalid_request",
	    "assignment creation requires userID and no initial roles"), 400});
	return;
      }
      int64_t now = Zm::now().sec();
      AssignmentAddArgs assignment{.appID = appID, .userID = input.userID,
	.created = now, .request = ZuMv(request)};
      ZmRef<AssignmentAdd> add =
        new AssignmentAdd{
          work, m_db, &m_rng,
          ZuMv(assignment), ZuMv(complete)};
      add->start();
      return;
    }
    case MgmtOp::assignmentRoles: {
      AppID appID;
      if (!adminTargetApp(target, appID)) break;
      String prefix{"/admin/apps/"};
      prefix << appID << "/assignments/";
      uint64_t userID;
      RolesInput input;
      if (!pathUInt(target, prefix, "/roles", userID) ||
	  !adminBody(body, input)) {
	complete(AdminResult{
	  error_("invalid_request", "invalid assignment roles"), 400});
	return;
      }
      if (!ifMatch) {
	complete(AdminResult{
	  error_("precondition_required", "If-Match is required"), 428});
	return;
      }
      IDVec roleIDs = ZuMv(input.roleIDs);
      if (!roleCeiling(permit, roleIDs)) {
	complete(AdminResult{
	  error_("forbidden", "role assignment exceeds delegation"), 403});
	return;
      }
      ZmRef<AssignmentChange> change =
        new AssignmentChange{
          work, m_db, &m_rng,
          appID, userID, ZuMv(roleIDs), State::N,
	ZuMv(ifMatch), ZuMv(request), ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::roleActions: {
      AppID appID;
      if (!adminTargetApp(target, appID)) break;
      String prefix{"/admin/apps/"};
      prefix << appID << "/roles/";
      uint64_t roleID;
      ActionsInput input;
      if (!pathUInt(target, prefix, "/actions", roleID) ||
	  !adminBody(body, input)) {
	complete(AdminResult{
	  error_("invalid_request", "invalid role actions"), 400});
	return;
      }
      if (!ifMatch) {
	complete(AdminResult{
	  error_("precondition_required", "If-Match is required"), 428});
	return;
      }
      ZmRef<AppEdit<RoleEditArgs>> change = new AppEdit<RoleEditArgs>{work, m_db, &m_rng,
	RoleEditArgs{.app = App{.id = appID}, .before = Role{.appID = appID, .id = roleID},
	  .actionIDs = ZuMv(input.actionIDs), .ifMatch = ZuMv(ifMatch),
	  .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::clientSecretRotate: {
      String clientID;
      RotateInput input;
      if (!pathValue(target, "/admin/clients/", "/rotate-secret", clientID) ||
	  !adminBody(body, input)) {
	complete(AdminResult{
	  error_("invalid_request", "invalid client secret rotation"), 400});
	return;
      }
      if (!ifMatch) {
	complete(AdminResult{
	  error_("precondition_required", "If-Match is required"), 428});
	return;
      }
      ZuBArray<ClientSecretEntropySize> random(
	ClientSecretEntropySize, false);
      if (!m_rng.random(random)) {
	ZuClear(random);
	complete(AdminResult{
	  error_("unavailable", "secret generation failed"), 503});
	return;
      }
      String secret = encode(random);
      ZuClear(random);
      Bytes digest;
      digest.length(Ztls::SecretHash::Size, false);
      if (!Ztls::secretHash(m_rng, ZuBSpan{secret}, digest)) {
	ZuClear(secret);
	complete(AdminResult{
	  error_("unavailable", "secret generation failed"), 503});
	return;
      }
      ZmRef<AppEdit<ClientEditArgs>> change =
        new AppEdit<ClientEditArgs>{
          work, m_db, &m_rng,
          ClientEditArgs{
	  .before = Client{.id = ZuMv(clientID)}, .ifMatch = ZuMv(ifMatch),
	  .values = Client{.secretDigest = ZuMv(digest)}, .fields = ClientEditArgs::Secret,
	  .request = ZuMv(request), .overlapSeconds = input.overlapSeconds},
	[
	  credit = work, secret = ZuMv(secret), complete = ZuMv(complete)](
	      AdminResult result) mutable {
          auto work = ZuMv(credit);
	  if (result.status == 200) {
	    if (!adminAddItemString(result, "client_secret", secret))
	      result = adminErrorResult(503, "unavailable", "response encoding failed");
	  }
	  ZuClear(secret);
	  complete(ZuMv(result));
	}};
      change->start();
      return;
    }
    case MgmtOp::clientAdd: {
      ClientInput input;
      if (!adminBody(body, input) || !input.appID || input.id) {
	complete(adminErrorResult(400, "invalid_request",
	  "invalid client creation"));
	return;
      }
      ClientProfile::T profile = clientProfile(input.profile);
      if (!clientConfigValid(profile, input.grants, input.refreshAllowed,
          input.redirectURIs)) {
	complete(adminErrorResult(400, "invalid_request",
	  "invalid client configuration"));
	return;
      }
      ZuBArray<ClientCredentialEntropySize> random(
	ClientCredentialEntropySize, false);
      if (!m_rng.random(random)) {
	ZuClear(random);
	complete(adminErrorResult(503, "unavailable",
	  "client credential generation failed"));
	return;
      }
      String clientID{"cli_"};
      clientID << encode({random.data(), ClientIDEntropySize});
      String secret;
      Bytes digest;
      if (clientType(profile) == ClientType::Confidential) {
	secret = encode({random.data() + ClientIDEntropySize,
	  ClientSecretEntropySize});
	digest.length(Ztls::SecretHash::Size, false);
	if (!Ztls::secretHash(m_rng, ZuBSpan{secret}, digest)) {
	  ZuClear(random);
	  ZuClear(secret);
	  complete(adminErrorResult(503, "unavailable",
	    "client credential generation failed"));
	  return;
	}
      }
      int64_t now = Zm::now().sec();
      Client client{.id = clientID, .appID = input.appID,
	.label = ZuMv(input.label), .secretDigest = ZuMv(digest),
	.secretVersion = 1, .redirects = ZuMv(input.redirectURIs),
	.created = now, .updated = now, .profile = profile,
	.grants = input.grants, .refreshAllowed = input.refreshAllowed,
	.identityScopes = ZuMv(input.identityScopes), .state = State::Active,
	.version = 1};
      ZuClear(random);
      ZmRef<AppEdit<ClientAddArgs>> add =
        new AppEdit<ClientAddArgs>{
          work, m_db, &m_rng,
          ClientAddArgs{
	  .before = Client{.id = client.id, .appID = client.appID},
	  .values = ZuMv(client), .request = ZuMv(request)},
	[
	  credit = work, secret = ZuMv(secret), complete = ZuMv(complete)](
	      AdminResult result) mutable {
          auto work = ZuMv(credit);
	  if (result.status == 201 && secret) {
	    if (!adminAddItemString(result, "client_secret", secret))
	      result = adminErrorResult(503, "unavailable", "response encoding failed");
	  }
	  if (secret) ZuClear(secret);
	  complete(ZuMv(result));
	}};
      add->start();
      return;
    }
    case MgmtOp::clientUpdate: {
      String id;
      ClientUpdateInput input;
      uint64_t seen;
      if (!pathValue(target, "/admin/clients/", {}, id) ||
	  !adminBodyFields<ClientUpdateFields>(body, input, seen)) {
	complete(adminErrorResult(400, "invalid_request",
	  "invalid client update"));
	return;
      }
      if (!ifMatch) {
	complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	return;
      }
      ZmRef<AppEdit<ClientEditArgs>> change = new AppEdit<ClientEditArgs>{work, m_db, &m_rng,
	ClientEditArgs{.before = Client{.id = ZuMv(id)}, .ifMatch = ZuMv(ifMatch),
	  .values = Client{.label = ZuMv(input.label), .redirects = ZuMv(input.redirectURIs),
	    .grants = input.grants, .identityScopes = ZuMv(input.identityScopes)},
	  .fields = uint8_t(seen), .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::clientAccessSet: {
      AppID appID;
      if (!adminTargetApp(target, appID)) break;
      String prefix{"/admin/apps/"};
      prefix << appID << "/client-access/";
      String clientID;
      ClientAccessInput input;
      if (!pathValue(target, prefix, {}, clientID) ||
	  !adminBody(body, input)) {
	complete(adminErrorResult(400, "invalid_request",
	  "invalid client access replacement"));
	return;
      }
      if (!roleCeiling(permit, input.roleIDs)) {
	complete(adminErrorResult(403, "forbidden",
	  "client roles exceed delegation"));
	return;
      }
      ZmRef<AppEdit<ClientAccessPutArgs>> change =
        new AppEdit<ClientAccessPutArgs>{
          work, m_db, &m_rng,
          ClientAccessPutArgs{
	  .before = ClientAccess{.clientID = clientID, .appID = appID},
	  .values = ClientAccess{.clientID = ZuMv(clientID), .appID = appID,
	    .roleIDs = ZuMv(input.roleIDs)}, .ifMatch = ZuMv(ifMatch),
	  .ifNoneMatch = ZuMv(ifNoneMatch), .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::clientAccessState: {
      AppID appID;
      if (!adminTargetApp(target, appID)) break;
      String prefix{"/admin/apps/"};
      prefix << appID << "/client-access/";
      String clientID;
      if (pathValue(target, prefix, "/state", clientID)) {
	State::T state;
	if (!stateBody(body, state)) {
	  complete(adminErrorResult(400, "invalid_request", "invalid state"));
	  return;
	}
	if (!ifMatch) {
	  complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	  return;
	}
	ZmRef<AppEdit<ClientAccessStateArgs>> change =
	  new AppEdit<ClientAccessStateArgs>{
	    work, m_db, &m_rng,
	    ClientAccessStateArgs{
	    .before = ClientAccess{.clientID = ZuMv(clientID), .appID = appID},
	    .ifMatch = ZuMv(ifMatch), .request = ZuMv(request), .state = state}, ZuMv(complete)};
	change->start();
	return;
      }
      break;
    }
    case MgmtOp::adminAccessSet: {
      if (!permit.superuser) {
	complete(adminErrorResult(403, "forbidden",
	  "superuser authority is required"));
	return;
      }
      AppID appID;
      if (!adminTargetApp(target, appID)) break;
      String prefix{"/admin/apps/"};
      prefix << appID << "/admin-access/";
      if (target.prefix(prefix) != prefix) break;
      ZuCSpan rest{target.data() + prefix.length(),
	target.length() - prefix.length()};
      auto slash = rest.find<"/">();
      if (slash <= 0 || unsigned(slash) + 1 >= rest.length()) break;
      ZuCSpan kindName{rest.data(), unsigned(slash)};
      String actorID{rest.data() + slash + 1,
	rest.length() - unsigned(slash) - 1};
      ActorKind::T kind = kindName == "user" ? ActorKind::User :
	kindName == "client" ? ActorKind::Client : ActorKind::T(-1);
      AdminAccessInput input;
      if (!adminActorID(kind, actorID) ||
	  !adminBody(body, input)) {
	complete(adminErrorResult(400, "invalid_request",
	  "invalid administrative access replacement"));
	return;
      }
      ZmRef<AppEdit<AdminAccessPutArgs>> change =
        new AppEdit<AdminAccessPutArgs>{
          work, m_db, &m_rng,
          AdminAccessPutArgs{
	  .before = AdminAccess{.actorKind = kind, .actorID = actorID, .appID = appID},
	  .values = AdminAccess{.actorKind = kind, .actorID = ZuMv(actorID), .appID = appID,
	    .operationIDs = ZuMv(input.operationIDs), .roleIDs = ZuMv(input.roleIDs)},
	  .ifMatch = ZuMv(ifMatch), .ifNoneMatch = ZuMv(ifNoneMatch),
	  .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::adminAccessState: {
      if (!permit.superuser) {
	complete(adminErrorResult(403, "forbidden",
	  "superuser authority is required"));
	return;
      }
      AppID appID;
      if (!adminTargetApp(target, appID)) break;
      String prefix{"/admin/apps/"};
      prefix << appID << "/admin-access/";
      if (target.prefix(prefix) != prefix ||
	  target.length() <= prefix.length() + 7) break;
      ZuCSpan rest{target.data() + prefix.length(),
	target.length() - prefix.length() - 6};
      if (ZuCSpan{target.data() + target.length() - 6, 6} != "/state")
	break;
      auto slash = rest.find<"/">();
      if (slash <= 0 || unsigned(slash) + 1 >= rest.length()) break;
      ZuCSpan kindName{rest.data(), unsigned(slash)};
      String actorID{rest.data() + slash + 1,
	rest.length() - unsigned(slash) - 1};
      ActorKind::T kind = kindName == "user" ? ActorKind::User :
	kindName == "client" ? ActorKind::Client : ActorKind::T(-1);
      if (!adminActorID(kind, actorID)) break;
      State::T state;
      if (!stateBody(body, state)) {
	complete(adminErrorResult(400, "invalid_request", "invalid state"));
	return;
      }
      if (!ifMatch) {
	complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	return;
      }
      ZmRef<AppEdit<AdminAccessStateArgs>> change =
        new AppEdit<AdminAccessStateArgs>{
          work, m_db, &m_rng,
          AdminAccessStateArgs{
	  .before = AdminAccess{.actorKind = kind, .actorID = ZuMv(actorID), .appID = appID},
	  .ifMatch = ZuMv(ifMatch), .request = ZuMv(request), .state = state}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::providerAdd: {
      if (!permit.superuser) {
	complete(adminErrorResult(403, "forbidden",
	  "superuser authority is required"));
	return;
      }
      ProviderInput input;
      uint64_t id;
      if (!adminBody(body, input) || !randomID(m_rng, id)) {
	complete(adminErrorResult(400, "invalid_request",
	  "invalid provider creation"));
	return;
      }
      ClaimSource::T source = ClaimSource::lookup(input.claimSource);
      if (source < 0 || source >= ClaimSource::N) {
	complete(adminErrorResult(400, "invalid_request",
	  "invalid provider claim source"));
	return;
      }
      Bytes protectedSecret;
      String recordID;
      recordID << id;
      if (input.clientSecret && !serverSecretEncrypt(m_rng, m_config.dbKey,
	  m_config.issuer, "provider", recordID, "clientSecret",
	  ZuBSpan{input.clientSecret}, protectedSecret)) {
	ZuClear(input.clientSecret);
	complete(adminErrorResult(503, "unavailable",
	  "provider secret encryption failed"));
	return;
      }
      if (input.clientSecret)
	ZuClear(input.clientSecret);
      ZmRef<AppEdit<ProviderAddArgs>> change =
        new AppEdit<ProviderAddArgs>{
          work, m_db, &m_rng,
          ProviderAddArgs{
	  .before = Provider{.id = id},
	  .values = Provider{.id = id, .name = ZuMv(input.name),
	    .issuer = ZuMv(input.issuer), .clientID = ZuMv(input.clientID),
	    .clientSecret = ZuMv(protectedSecret), .scopes = ZuMv(input.scopes),
	    .roleClaim = ZuMv(input.roleClaim), .claimSource = source},
	  .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::providerUpdate: {
      if (!permit.superuser) {
	complete(adminErrorResult(403, "forbidden",
	  "superuser authority is required"));
	return;
      }
      uint64_t id;
      ProviderUpdateInput input;
      uint64_t seen;
      if (!pathUInt(target, "/admin/providers/", {}, id) ||
	  !adminBodyFields<ProviderUpdateFields>(body, input, seen)) {
	complete(adminErrorResult(400, "invalid_request",
	  "invalid provider update"));
	return;
      }
      ClaimSource::T source = ClaimSource::IDToken;
      if (seen & 32) {
	source = ClaimSource::lookup(input.claimSource);
	if (source < 0 || source >= ClaimSource::N) {
	  complete(adminErrorResult(400, "invalid_request",
	    "invalid provider claim source"));
	  return;
	}
      }
      Bytes protectedSecret;
      if (seen & 4) {
	String recordID;
	recordID << id;
	if (!input.clientSecret || !serverSecretEncrypt(m_rng, m_config.dbKey,
	    m_config.issuer, "provider", recordID, "clientSecret",
	    ZuBSpan{input.clientSecret}, protectedSecret)) {
	  if (input.clientSecret)
	    ZuClear(input.clientSecret);
	  complete(adminErrorResult(400, "invalid_request",
	    "invalid provider secret"));
	  return;
	}
	ZuClear(input.clientSecret);
      }
      if (!ifMatch) {
	complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	return;
      }
      ZmRef<AppEdit<ProviderEditArgs>> change =
        new AppEdit<ProviderEditArgs>{
          work, m_db, &m_rng,
	ProviderEditArgs{.before = Provider{.id = id}, .ifMatch = ZuMv(ifMatch),
	  .values = Provider{.issuer = ZuMv(input.issuer), .clientID = ZuMv(input.clientID),
	    .clientSecret = ZuMv(protectedSecret), .scopes = ZuMv(input.scopes),
	    .roleClaim = ZuMv(input.roleClaim), .claimSource = source},
	  .fields = uint8_t(seen), .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::authPolicySet: {
      AppID appID;
      AuthPolicyInput input;
      if (!adminTargetApp(target, appID) || !adminBody(body, input)) break;
      EligibilityMode::T eligibility =
	EligibilityMode::lookup(input.eligibilityMode);
      ConsentPolicy::T consent = ConsentPolicy::lookup(input.consentPolicy);
      State::T state = input.state ? State::lookup(input.state) : State::Active;
      AuthPolicy policy{.appID = appID, .providerID = input.providerID,
	.localFirst = input.localFirst, .eligibilityMode = eligibility,
	.eligibilityClaim = ZuMv(input.eligibilityClaim),
	.eligibilityValues = ZuMv(input.eligibilityValues),
	.assignmentMaxAge = input.assignmentMaxAge,
	.sessionIdle = input.sessionIdle,
	.sessionAbsolute = input.sessionAbsolute,
	.tokenLifetime = input.tokenLifetime, .consentPolicy = consent,
	.state = state};
      ZmRef<AppEdit<PolicyPutArgs>> change =
        new AppEdit<PolicyPutArgs>{
          work, m_db, &m_rng,
          PolicyPutArgs{
	  .before = AuthPolicy{.appID = appID}, .values = ZuMv(policy),
	  .ifMatch = ZuMv(ifMatch), .ifNoneMatch = ZuMv(ifNoneMatch),
	  .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::roleMapSet: {
      AppID appID;
      if (!adminTargetApp(target, appID)) break;
      String prefix{"/admin/apps/"};
      prefix << appID << "/role-mappings/";
      if (target.prefix(prefix) != prefix) break;
      ZuCSpan rest{target.data() + prefix.length(),
	target.length() - prefix.length()};
      auto slash = rest.find<"/">();
      if (slash <= 0 || unsigned(slash) + 1 >= rest.length()) break;
      uint64_t providerID;
      if (!adminUInt({rest.data(), unsigned(slash)}, providerID) || !providerID) break;
      ZuCSpan encoded{rest.data() + slash + 1,
	rest.length() - unsigned(slash) - 1};
      Bytes decoded;
      decoded.length(ZuBase64URL::declen(encoded.length()), false);
      RoleMapInput input;
      if (!providerID || !adminBody(body, input) || !input.roleID ||
	  ZuBase64URL::decode(decoded, ZuBSpan{encoded}) != decoded.length() ||
	  !decoded) {
	complete(adminErrorResult(400, "invalid_request",
	  "invalid role mapping"));
	return;
      }
      if (!roleCeiling(permit, IDVec{input.roleID})) {
	complete(adminErrorResult(403, "forbidden",
	  "role mapping exceeds delegation"));
	return;
      }
      ZmRef<AppEdit<RoleMapPutArgs>> change =
        new AppEdit<RoleMapPutArgs>{
          work, m_db, &m_rng,
          RoleMapPutArgs{
	  .before = RoleMap{.appID = appID, .providerID = providerID,
	    .value = String{ZuCSpan{decoded}}}, .roleID = input.roleID,
	  .ifMatch = ZuMv(ifMatch), .ifNoneMatch = ZuMv(ifNoneMatch),
	  .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::roleMapDelete: {
      AppID appID;
      if (!adminTargetApp(target, appID)) break;
      if (!ifMatch) {
	complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	return;
      }
      String prefix{"/admin/apps/"};
      prefix << appID << "/role-mappings/";
      if (target.prefix(prefix) != prefix) break;
      ZuCSpan rest{target.data() + prefix.length(),
	target.length() - prefix.length()};
      auto slash = rest.find<"/">();
      if (slash <= 0 || unsigned(slash) + 1 >= rest.length()) break;
      uint64_t providerID;
      if (!adminUInt({rest.data(), unsigned(slash)}, providerID) || !providerID) break;
      ZuCSpan encoded{rest.data() + slash + 1,
	rest.length() - unsigned(slash) - 1};
      Bytes decoded;
      decoded.length(ZuBase64URL::declen(encoded.length()), false);
      if (!providerID ||
	  ZuBase64URL::decode(decoded, ZuBSpan{encoded}) != decoded.length() ||
	  !decoded) break;
      String value{decoded};
      ZmRef<AppEdit<RoleMapDeleteArgs>> change =
        new AppEdit<RoleMapDeleteArgs>{
          work, m_db, &m_rng,
          RoleMapDeleteArgs{
	  .before = RoleMap{.appID = appID, .providerID = providerID, .value = ZuMv(value)},
	  .ifMatch = ZuMv(ifMatch), .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::roleDelete: {
      AppID appID;
      if (!adminTargetApp(target, appID)) break;
      String prefix{"/admin/apps/"};
      prefix << appID << "/roles/";
      uint64_t roleID;
      if (!pathUInt(target, prefix, {}, roleID)) break;
      roleDelete_(work, appID, RoleID{roleID}, ZuMv(ifMatch),
        ZuMv(request), ZuMv(complete));
      return;
    }
    case MgmtOp::sessionRevoke: {
      SessionSelector input;
      if (!adminBody(body, input)) break;
      ZmRef<BulkRevoke> revoke = new BulkRevoke{work, m_db, &m_rng,
	BulkRevoke::Sessions, input.userID, {}, 0, input.limit,
	ZuMv(request), ZuMv(complete)};
      revoke->start();
      return;
    }
    case MgmtOp::consentRevoke: {
      ConsentSelector input;
      if (!adminBody(body, input)) break;
      ZmRef<BulkRevoke> revoke = new BulkRevoke{work, m_db, &m_rng,
	BulkRevoke::Consents, input.userID, ZuMv(input.clientID),
	input.appID, input.limit, ZuMv(request), ZuMv(complete)};
      revoke->start();
      return;
    }
    case MgmtOp::grantRevoke: {
      GrantSelector input;
      if (!adminBody(body, input) || !input.limit ||
          input.limit > AdminQueryLimit::Results)
	break;
      if (input.id) {
	Bytes id;
	id.length(ZuBase64URL::declen(input.id.length()), false);
	if (ZuBase64URL::decode(id, ZuBSpan{input.id}) != id.length() || !id ||
	    input.userID || input.appID) break;
	ZmRef<BulkRevoke> revoke = new BulkRevoke{work, m_db, &m_rng,
	  BulkRevoke::Grants, 0, {}, 0, 1, ZuMv(request), ZuMv(complete),
	  m_config.refreshRevoke};
	revoke->one(ZuMv(id));
	return;
      }
      ZmRef<BulkRevoke> revoke = new BulkRevoke{work, m_db, &m_rng,
	BulkRevoke::Grants, input.userID, {}, input.appID,
	input.limit, ZuMv(request), ZuMv(complete), m_config.refreshRevoke};
      revoke->start();
      return;
    }
    case MgmtOp::grantCleanup: {
      CleanupInput input;
      if (!adminBody(body, input) || input.before) break;
      ZmRef<BulkRevoke> cleanup = new BulkRevoke{work, m_db, &m_rng,
	BulkRevoke::Cleanup, 0, {}, 0, input.limit, ZuMv(request), ZuMv(complete)};
      cleanup->start();
      return;
    }
    case MgmtOp::signKeyAdd: {
      SignKeyInput input;
      if (!adminBody(body, input) || input.algorithm != "ES256" ||
	  !input.appID || input.providerRef || !input.privateMaterial) break;
      String issuer;
      if (!appIssuer(m_config.issuer, input.appID, issuer)) break;
      Bytes protectedMaterial;
      Bytes plain;
      plain.length(ZuBase64URL::declen(input.privateMaterial.length()), false);
      if (ZuBase64URL::decode(plain, ZuBSpan{input.privateMaterial}) !=
	  plain.length() || !plain || !signKeyMatch(m_rng,
	    SignKey{.id = input.id, .publicJwk = input.publicJwk}, plain) ||
	  !serverSecretEncrypt(m_rng,
	    m_config.dbKey, issuer, "zum.sign_key", input.id,
	    "privateMaterial", plain, protectedMaterial)) {
	if (plain) ZuClear(plain);
	ZuClear(input.privateMaterial);
	complete(adminErrorResult(400, "invalid_request",
	  "invalid signing private material"));
	return;
      }
      ZuClear(plain);
      ZuClear(input.privateMaterial);
      int64_t now = Zm::now().sec();
      SignKey key{.id = ZuMv(input.id), .issuer = ZuMv(issuer),
	.algorithm = ZuMv(input.algorithm),
	.providerRef = ZuMv(input.providerRef),
	.publicJwk = ZuMv(input.publicJwk),
	.privateMaterial = ZuMv(protectedMaterial),
	.notBefore = input.notBefore, .state = State::Active,
	.version = 1, .created = now, .updated = now};
      auto apps = m_db->apps;
      apps->run(0, [credit = work, this, apps, appID = input.appID, key = ZuMv(key),
	  request = ZuMv(request), complete = ZuMv(complete)]() mutable {
        auto work = ZuMv(credit);
	apps->find<0>(0, ZuFwdTuple(appID), [credit = work, this, key = ZuMv(key),
	    request = ZuMv(request), complete = ZuMv(complete)](
	      ZdbRowRef<App> app) mutable {
          auto work = ZuMv(credit);
	  if (!app || app->data().state != State::Active || app->data().owner) {
	    complete(adminErrorResult(404, "not_found",
	      "application not found"));
	    return;
	  }
	  ZmRef<AppEdit<KeyAddArgs>> add = new AppEdit<KeyAddArgs>{work, m_db, &m_rng,
	    KeyAddArgs{.before = SignKey{.id = key.id}, .values = ZuMv(key),
	      .request = ZuMv(request)}, ZuMv(complete)};
	  add->start();
	});
      });
      return;
    }
    case MgmtOp::signKeyRetire: {
      String id;
      RetireInput input;
      if (!pathValue(target, "/admin/signing-keys/", "/retire", id) ||
	  !adminBody(body, input)) break;
      if (!ifMatch) {
	complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	return;
      }
      ZmRef<AppEdit<KeyRetireArgs>> change = new AppEdit<KeyRetireArgs>{work, m_db, &m_rng,
	KeyRetireArgs{.before = SignKey{.id = ZuMv(id)}, .ifMatch = ZuMv(ifMatch),
	  .retireAfter = input.retireAfter, .request = ZuMv(request)}, ZuMv(complete)};
      change->start();
      return;
    }
    case MgmtOp::ssfRegister: {
      AppID appID;
      SSFRegistration input;
      if (!adminTargetApp(target, appID) || !adminBody(body, input)) break;
      if (principal.authMethod || permit.superuser ||
          permit.targetApp != appID || !principal.clientID) {
        complete(adminErrorResult(403, "forbidden",
          "receiver does not own the application"));
        return;
      }
      if (!m_ssf) {
        complete(adminErrorResult(503, "unavailable", "SSF unavailable"));
        return;
      }
      m_ssf->add(appID, ZuMv(principal.clientID), ZuMv(input),
        [credit = work, complete = ZuMv(complete)](unsigned status, SSFLease lease) mutable {
          auto work = ZuMv(credit);
          if (status != 200) {
            complete(adminErrorResult(status,
              status == 400 ? "invalid_request" :
              status == 403 ? "forbidden" :
              status == 429 ? "receiver_limit" : "unavailable",
              "SSF registration failed"));
            return;
          }
          complete(AdminResult{adminJSON(lease), status});
        });
      return;
    }
    case MgmtOp::catalogPublish: {
      AppID appID;
      CatalogInput input;
      if (!adminTargetApp(target, appID) || !adminBody(body, input)) break;
      if (principal.authMethod || permit.superuser ||
	  permit.targetApp != appID ||
	  (!principal.clientID && !principal.subject)) {
	complete(adminErrorResult(403, "forbidden",
	  "catalog publisher does not own the application"));
	return;
      }
      ZmRef<CatalogPublish> publish = new CatalogPublish{work, m_db, &m_rng,
	appID, ZuMv(input), ZuMv(ifMatch), ZuMv(request), ZuMv(complete)};
      publish->start();
      return;
    }
    case MgmtOp::appState: {
      uint64_t id;
      if (pathUInt(target, "/admin/apps/", "/state", id)) {
	State::T state;
	if (!stateBody(body, state)) {
	  complete(adminErrorResult(400, "invalid_request", "invalid state"));
	  return;
	}
	if (!ifMatch) {
	  complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	  return;
	}
	AdminDoneFn appComplete = ZuMv(complete);
	if (state == State::Revoked) {
	  complete = AdminDoneFn{[credit = work, this, id, appComplete = ZuMv(appComplete)](
	      AdminResult result) mutable {
            auto work = ZuMv(credit);
	    if (result.status != 200) { appComplete(ZuMv(result)); return; }
	    daemonAppCleanup(work, m_db, &m_rng, id,
      DaemonCleanupLimit::Rows,
      [credit = work, appComplete = ZuMv(appComplete), result = ZuMv(result)](
          MaintenanceResult cleanup) mutable {
        auto work = ZuMv(credit);
        if (cleanup.ok) appComplete(ZuMv(result));
	        else appComplete(adminErrorResult(503, "unavailable",
          "application cleanup failed"));
      });
	  }};
	} else complete = ZuMv(appComplete);
	ZmRef<AppEdit<AppChangeArgs>> change = new AppEdit<AppChangeArgs>{work, m_db, &m_rng,
	  AppChangeArgs{.before = App{.id = id}, .ifMatch = ZuMv(ifMatch),
	    .request = ZuMv(request), .stateOnly = true, .state = state}, ZuMv(complete)};
	change->start();
	return;
      }
      break;
    }
    case MgmtOp::userState: {
      uint64_t id;
      if (pathUInt(target, "/admin/users/", "/state", id)) {
	State::T state;
	if (!stateBody(body, state)) {
	  complete(adminErrorResult(400, "invalid_request", "invalid state"));
	  return;
	}
	if (!ifMatch) {
	  complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	  return;
	}
	ZmRef<AppEdit<UserEditArgs>> change = new AppEdit<UserEditArgs>{work, m_db, &m_rng,
	  UserEditArgs{.before = User{.id = id}, .ifMatch = ZuMv(ifMatch),
	    .request = ZuMv(request), .stateOnly = true, .state = state}, ZuMv(complete)};
	change->start();
	return;
      }
      break;
    }
    case MgmtOp::credentialState: {
      Bytes id;
      if (pathBytes(target, "/admin/credentials/", "/state", id)) {
	State::T state;
	if (!stateBody(body, state)) {
	  complete(adminErrorResult(400, "invalid_request", "invalid state"));
	  return;
	}
	if (!ifMatch) {
	  complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	  return;
	}
	ZmRef<AppEdit<CredEditArgs>> change = new AppEdit<CredEditArgs>{work, m_db, &m_rng,
	  CredEditArgs{.before = Cred{.id = ZuMv(id)}, .ifMatch = ZuMv(ifMatch),
	    .request = ZuMv(request), .stateOnly = true, .state = state}, ZuMv(complete)};
	change->start();
	return;
      }
      break;
    }
    case MgmtOp::assignmentState:
    case MgmtOp::actionState:
    case MgmtOp::roleState: {
      AppID appID;
      if (!adminTargetApp(target, appID)) break;
      String prefix{"/admin/apps/"};
      prefix << appID;
      switch (op) {
	case MgmtOp::assignmentState: prefix << "/assignments/"; break;
	case MgmtOp::actionState: prefix << "/actions/"; break;
	case MgmtOp::roleState: prefix << "/roles/"; break;
      }
      uint64_t id;
      if (!pathUInt(target, prefix, "/state", id, op == MgmtOp::actionState)) break;
      switch (op) {
	case MgmtOp::assignmentState: {
	  State::T state;
	  if (!stateBody(body, state)) {
	    complete(adminErrorResult(400, "invalid_request", "invalid state"));
	    return;
	  }
	  if (!ifMatch) {
	    complete(adminErrorResult(428, "precondition_required",
	      "If-Match is required"));
	    return;
	  }
	  ZmRef<AssignmentChange> change =
	    new AssignmentChange{
	      work, m_db, &m_rng,
	      appID, id, {}, state,
	    ZuMv(ifMatch), ZuMv(request), ZuMv(complete)};
	  change->start();
	  return;
	}
	case MgmtOp::actionState: {
	  if (id > UINT32_MAX) break;
	  State::T state;
	  if (!stateBody(body, state)) {
	    complete(adminErrorResult(400, "invalid_request", "invalid state"));
	    return;
	  }
	  if (!ifMatch) {
	    complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	    return;
	  }
	  ZmRef<AppEdit<ActionEditArgs>> change =
	    new AppEdit<ActionEditArgs>{
	      work, m_db, &m_rng,
	    ActionEditArgs{.app = App{.id = appID},
	      .before = Action{.appID = appID, .id = ActionID(id)},
	      .ifMatch = ZuMv(ifMatch), .request = ZuMv(request), .state = state},
	    ZuMv(complete)};
	  change->start();
	  return;
	}
	case MgmtOp::roleState: {
	  State::T state;
	  if (!stateBody(body, state)) {
	    complete(adminErrorResult(400, "invalid_request", "invalid state"));
	    return;
	  }
	  if (!ifMatch) {
	    complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	    return;
	  }
	  ZmRef<AppEdit<RoleEditArgs>> change = new AppEdit<RoleEditArgs>{work, m_db, &m_rng,
	    RoleEditArgs{.app = App{.id = appID}, .before = Role{.appID = appID, .id = id},
	      .ifMatch = ZuMv(ifMatch), .request = ZuMv(request),
	      .kind = RoleEditArgs::Status, .state = state}, ZuMv(complete)};
	  change->start();
	  return;
	}
      }
      break;
    }
    case MgmtOp::clientState: {
      String id;
      if (pathValue(target, "/admin/clients/", "/state", id)) {
	State::T state;
	if (!stateBody(body, state)) {
	  complete(adminErrorResult(400, "invalid_request", "invalid state"));
	  return;
	}
	if (!ifMatch) {
	  complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	  return;
	}
	ZmRef<AppEdit<ClientEditArgs>> change = new AppEdit<ClientEditArgs>{work, m_db, &m_rng,
	  ClientEditArgs{.before = Client{.id = ZuMv(id)}, .ifMatch = ZuMv(ifMatch),
	    .request = ZuMv(request), .stateOnly = true, .state = state}, ZuMv(complete)};
	change->start();
	return;
      }
      break;
    }
    case MgmtOp::providerState: {
      uint64_t id;
      if (pathUInt(target, "/admin/providers/", "/state", id)) {
	State::T state;
	if (!stateBody(body, state)) {
	  complete(adminErrorResult(400, "invalid_request", "invalid state"));
	  return;
	}
	if (!ifMatch) {
	  complete(adminErrorResult(428, "precondition_required", "If-Match is required"));
	  return;
	}
	ZmRef<AppEdit<ProviderEditArgs>> change =
	  new AppEdit<ProviderEditArgs>{
	    work, m_db, &m_rng,
	  ProviderEditArgs{.before = Provider{.id = id}, .ifMatch = ZuMv(ifMatch),
	    .request = ZuMv(request), .stateOnly = true, .state = state}, ZuMv(complete)};
	change->start();
	return;
      }
      break;
    }
    default:
      break;
  }
  complete(AdminResult{
    error_("invalid_request", "invalid operation input"), 400});
}

void Daemon::adminRequest_1(
    const Work &work, String authorization, AdminAuthFn complete)
{
  const ZuCSpan prefix = "Bearer ";
  if (authorization.length() <= prefix.length() ||
      ZuCSpan{authorization}.prefix(prefix) != prefix.length()) {
    complete(false, Principal{});
    return;
  }
  authorization.splice(0, prefix.length());
  JWTHeader header;
  int64_t now = Zm::now().sec();
  if (now <= 0 || !jwtHeader(authorization, JWTLimits{}, header)) {
    complete(false, Principal{});
    return;
  }
  m_db->signKeys->find<0>(0, ZuFwdTuple(ZuMv(header.keyID)), [credit = work,
    this, now, authorization = ZuMv(authorization),
    complete = ZuMv(complete)
  ](ZdbRowRef<SignKey> row) mutable {
    auto work = ZuMv(credit);
    Principal principal;
    bool valid = row && signKeyVerify(row->data(), authorization,
      row->data().issuer, {}, now, JWTLimits{}, principal);
    String appIssuer_;
    valid = valid && principal.appID &&
      (row->data().issuer == m_config.issuer ||
       (appIssuer(m_config.issuer, principal.appID, appIssuer_) &&
	appIssuer_ == row->data().issuer));
    if (!valid) {
      complete(false, Principal{});
      return;
    }
    AppID appID = principal.appID;
    m_db->apps->find<0>(0, ZuFwdTuple(appID), [credit = work,
      principal = ZuMv(principal), complete = ZuMv(complete)
    ](ZdbRowRef<App> app) mutable {
      auto work = ZuMv(credit);
      bool active = app && app->data().state == State::Active &&
	!app->data().owner && principal.audience == app->data().audience;
      complete(active, active ? ZuMv(principal) : Principal{});
    });
  });
}

void Daemon::adminRequest_0(
    const Work &work, int op, String authorization, String target,
    String query, String body, String ifMatch, String ifNoneMatch,
    String idempotence, String correlationID, AdminDoneFn complete)
{
  auto issuers = m_db->issuers;
  issuers->run(0, [credit = work, this, issuers, op, authorization = ZuMv(authorization),
      target = ZuMv(target), query = ZuMv(query), body = ZuMv(body),
      ifMatch = ZuMv(ifMatch), ifNoneMatch = ZuMv(ifNoneMatch),
      idempotence = ZuMv(idempotence), correlationID = ZuMv(correlationID),
      complete = ZuMv(complete)]() mutable {
    auto work = ZuMv(credit);
    issuers->find<0>(0, ZuFwdTuple(m_config.issuer), [credit = work, this, op,
        authorization = ZuMv(authorization), target = ZuMv(target),
        query = ZuMv(query), body = ZuMv(body), ifMatch = ZuMv(ifMatch),
        ifNoneMatch = ZuMv(ifNoneMatch), idempotence = ZuMv(idempotence),
        correlationID = ZuMv(correlationID), complete = ZuMv(complete)](
          ZdbRowRef<Issuer> row) mutable {
      auto work = ZuMv(credit);
      if (!m_requests->active() || !row ||
          row->data().bootstrapPhase != BootstrapPhase::Ready) {
	complete(AdminResult{error_("unavailable", "server is not ready"), 503});
	return;
      }
      adminRequest_1(work, ZuMv(authorization), [credit = work, this, op, target = ZuMv(target),
          query = ZuMv(query), body = ZuMv(body), ifMatch = ZuMv(ifMatch),
          ifNoneMatch = ZuMv(ifNoneMatch), idempotence = ZuMv(idempotence),
          correlationID = ZuMv(correlationID), complete = ZuMv(complete)](
            bool authenticated, Principal principal) mutable {
        auto work = ZuMv(credit);
	if (!authenticated) {
	  complete(AdminResult{error_("invalid_token", "invalid bearer token"), 401});
	  return;
	}
	String required = managementAction(op == MgmtOp::ssfRegister ?
	  MgmtOp::catalogPublish : op);
	bool permitted = false;
	for (const auto &action: principal.actions)
	  if (action == required) { permitted = true; break; }
	// An application's default same-name client receives its administrative
	// capabilities from AdminAccess. Its workload token therefore does not
	// carry these management actions in the core application's catalog.
	bool appAdmin = !principal.authMethod && principal.clientID &&
	 principal.clientID == principal.subject && principal.appID &&
	 (op == MgmtOp::catalogPublish || op == MgmtOp::operationQuery ||
	  op == MgmtOp::ssfRegister);
	if (!permitted && !appAdmin) {
	  complete(AdminResult{error_("forbidden", "operation is not permitted"), 403});
	  return;
	}
	String subject = principal.subject;
	bool interactive = bool(principal.authMethod);
	AppID targetApp = 0;
	bool appScoped = adminTargetApp(target, targetApp);
	adminAccess_(work, op == MgmtOp::ssfRegister ? MgmtOp::catalogPublish : op,
	  ZuMv(subject), interactive, targetApp, appScoped,
	  [credit = work, this, op, principal = ZuMv(principal), target = ZuMv(target),
	    query = ZuMv(query), body = ZuMv(body), ifMatch = ZuMv(ifMatch),
	    ifNoneMatch = ZuMv(ifNoneMatch), idempotence = ZuMv(idempotence),
	    correlationID = ZuMv(correlationID), complete = ZuMv(complete)](
	      AdminPermit permit) mutable {
            auto work = ZuMv(credit);
	    if (!permit.allowed) {
	      complete(AdminResult{error_("forbidden", "operation is not permitted"), 403});
	      return;
	    }
	    if (managementNeedsIdempotency(op) && !idempotence) {
	      complete(AdminResult{error_("invalid_request", "Idempotency-Key is required"), 400});
	      return;
	    }
	    auto actorKind = principal.authMethod ? ActorKind::User : ActorKind::Client;
	    String actorID = principal.subject;
	    String requestKey = idempotence;
	    Bytes requestDigest;
	    if (requestKey)
	      requestDigest = idemDigest(op, target, body, ifMatch, ifNoneMatch);
	    adminRequest_2(work, op, actorKind, ZuMv(actorID), ZuMv(requestDigest), ZuMv(requestKey),
	      [credit = work, this, op, principal = ZuMv(principal), permit = ZuMv(permit),
	        target = ZuMv(target), query = ZuMv(query), body = ZuMv(body),
	        ifMatch = ZuMv(ifMatch), ifNoneMatch = ZuMv(ifNoneMatch),
	        idempotence = ZuMv(idempotence), correlationID = ZuMv(correlationID),
	        complete = ZuMv(complete)](IdemBegin idem) mutable {
                auto work = ZuMv(credit);
		if (!idem.execute) { complete(ZuMv(idem.result)); return; }
		String auditActor = principal.subject;
		AppID auditAppID = permit.targetApp;
		String auditTarget = target;
		adminRequest_3(work, op, ZuMv(principal), ZuMv(permit), ZuMv(target), ZuMv(query),
		  ZuMv(body), ZuMv(ifMatch), ZuMv(ifNoneMatch), ZuMv(idempotence),
		  ZuMv(idem.request), [
		    credit = work, this, op, auditActor = ZuMv(auditActor), auditAppID,
		    auditTarget = ZuMv(auditTarget), correlationID = ZuMv(correlationID),
		    complete = ZuMv(complete)](AdminResult result) mutable {
                    auto work = ZuMv(credit);
		    adminRequest_4(work, op, ZuMv(auditActor), auditAppID, ZuMv(auditTarget),
		      ZuMv(correlationID), ZuMv(result), ZuMv(complete));
		  });
	      });
	  });
      });
    });
  });
}

static bool decodeSubject(ZuCSpan subject, Bytes &handle)
{
  if (!subject) return false;
  Bytes next;
  next.length(ZuBase64URL::declen(subject.length()), false);
  if (ZuBase64URL::decode(next, ZuBSpan{subject}) != next.length())
    return false;
  handle = ZuMv(next);
  return handle;
}

static void adminDelegation(
    const ZmRef<ZmPolymorph> &work, DB *db, ActorKind::T actorKind, String actorID,
    AppID appID, int op, AdminAccessFn complete)
{
  auto access = db->adminAccess;
  access->run(0, [scope = work, access, actorKind, actorID = ZuMv(actorID), appID, op,
      complete = ZuMv(complete)]() mutable {
    access->find<0>(0,
      ZuFwdTuple(actorKind, ZuMv(actorID), appID), [scope = ZuMv(scope), op, appID,
        complete = ZuMv(complete)](ZdbRowRef<AdminAccess> row) mutable {
      if (!row || row->data().owner || row->data().state != State::Active) {
	complete(AdminPermit{.targetApp = appID});
	return;
      }
      for (auto permitted: row->data().operationIDs)
	if (permitted == unsigned(op)) {
	  complete(AdminPermit{.roleIDs = row->data().roleIDs,
	    .targetApp = appID, .allowed = true});
	  return;
	}
      complete(AdminPermit{.targetApp = appID});
    });
  });
}

static void adminDelegation(
    const ZmRef<ZmPolymorph> &work, DB *db, String actorID, int op, AdminAccessFn complete)
{
  enum { UniqueLimit = 2 };
  using Table = AdminAccessTable;
  using Tuple = Table::Tuple;
  auto access = db->adminAccess;
  access->run(0, [scope = work, access, actorID = ZuMv(actorID), op,
      complete = ZuMv(complete)]() mutable {
    access->selectRows<1>(
      ZuFwdTuple(ActorKind::Client, ZuMv(actorID)), UniqueLimit, [
        scope = ZuMv(scope), op, complete = ZuMv(complete), permit = AdminPermit{},
        ambiguous = false](ZuUnion<void, Tuple> result,
          unsigned count) mutable {
      if (result.template is<Tuple>()) {
	if (count >= UniqueLimit) {
	  ambiguous = true;
	  return;
	}
	auto tuple = ZuMv(result).template p<Tuple>();
	ZuTupleCall(ZuMv(tuple), [&permit, op](auto &&...args) mutable {
	  AdminAccess row{ZuFwd<decltype(args)>(args)...};
	  permit.targetApp = row.appID;
	  if (row.owner || row.state != State::Active) return;
	  for (auto permitted: row.operationIDs)
	    if (permitted == unsigned(op)) {
	      permit.roleIDs = ZuMv(row.roleIDs);
	      permit.allowed = true;
	      return;
	    }
	});
	return;
      }
      complete(ambiguous ? AdminPermit{} : ZuMv(permit));
    });
  });
}

void Daemon::adminAccess_(
    const Work &work, int op, String subject, bool interactive, AppID targetApp, bool appScoped,
    AdminAccessFn complete)
{
  static constexpr RoleID superuserRoleID = CoreRole::Superuser;
  if (!interactive) {
    auto clients = m_db->clients;
    String clientID = ZuMv(subject);
    clients->run(0, [credit = work, this, clients, clientID = ZuMv(clientID),
        targetApp, appScoped, op, complete = ZuMv(complete)]() mutable {
      auto work = ZuMv(credit);
      String lookup = clientID;
      clients->find<0>(0, ZuFwdTuple(ZuMv(lookup)), [credit = work, this,
          clientID = ZuMv(clientID), targetApp, appScoped, op,
          complete = ZuMv(complete)](ZdbRowRef<Client> row) mutable {
        auto work = ZuMv(credit);
	if (!row || row->data().owner || row->data().state != State::Active) {
	  complete(AdminPermit{});
	  return;
	}
	if (!appScoped && op == MgmtOp::operationQuery) {
	  adminDelegation(work, m_db, ZuMv(clientID), op, ZuMv(complete));
	  return;
	}
	if (!appScoped) { complete(AdminPermit{}); return; }
	adminDelegation(work, m_db, ActorKind::Client, ZuMv(clientID),
	  targetApp, op, ZuMv(complete));
      });
    });
    return;
  }

  Bytes handle;
  if (!decodeSubject(subject, handle)) {
    complete(AdminPermit{});
    return;
  }
  auto users = m_db->users;
  users->run(0, [credit = work, this, users, handle = ZuMv(handle), targetApp,
      appScoped, op, complete = ZuMv(complete)]() mutable {
    auto work = ZuMv(credit);
    users->find<1>(0, ZuFwdTuple(ZuMv(handle)), [credit = work, this, targetApp,
        appScoped, op, complete = ZuMv(complete)](
          ZdbRowRef<User> user) mutable {
      auto work = ZuMv(credit);
      if (!user || user->data().owner ||
          user->data().source != UserSource::Local ||
          user->data().state != State::Active) {
	complete(AdminPermit{});
	return;
      }
      UserID userID = user->data().id;
      auto issuers = m_db->issuers;
      issuers->run(0, [credit = work, this, issuers, userID, targetApp, appScoped, op,
          complete = ZuMv(complete)]() mutable {
        auto work = ZuMv(credit);
	String issuer = m_config.issuer;
	issuers->find<0>(0, ZuFwdTuple(ZuMv(issuer)), [credit = work, this, userID,
	    targetApp, appScoped, op, complete = ZuMv(complete)](
	      ZdbRowRef<Issuer> issuer) mutable {
          auto work = ZuMv(credit);
	  if (!issuer) { complete(AdminPermit{}); return; }
	  AppID coreApp = issuer->data().coreAppID;
	  auto assignments = m_db->assignments;
	  assignments->run(0, [credit = work, this, assignments, userID, coreApp,
	      targetApp, appScoped, op, complete = ZuMv(complete)]() mutable {
            auto work = ZuMv(credit);
	    assignments->find<0>(0, ZuFwdTuple(coreApp, userID), [credit = work, this,
	        userID, coreApp, targetApp, appScoped, op,
	        complete = ZuMv(complete)](
	          ZdbRowRef<Assignment> assignment) mutable {
              auto work = ZuMv(credit);
	      bool assigned = false;
	      if (assignment && !assignment->data().owner &&
	          assignment->data().state == State::Active)
	        for (auto roleID: assignment->data().roleIDs)
	          if (roleID == superuserRoleID) { assigned = true; break; }
	      if (!assigned) {
	        if (!appScoped) { complete(AdminPermit{}); return; }
	        String actorID;
	        actorID << userID;
	        adminDelegation(work, m_db, ActorKind::User, ZuMv(actorID),
	          targetApp, op, ZuMv(complete));
	        return;
	      }
	      auto roles = m_db->roles;
	      roles->run(0, [credit = work, roles, coreApp,
	          complete = ZuMv(complete)]() mutable {
                auto work = ZuMv(credit);
	        roles->find<0>(0, ZuFwdTuple(coreApp, superuserRoleID), [credit = work, coreApp,
	            complete = ZuMv(complete)](ZdbRowRef<Role> role) mutable {
                  auto work = ZuMv(credit);
	          bool allowed = role && !role->data().owner &&
	            role->data().state == State::Active &&
	            !role->data().tombstone;
	          complete(AdminPermit{.targetApp = coreApp,
	            .allowed = allowed, .superuser = allowed});
	        });
	      });
	    });
	  });
	});
      });
    });
  });
}

Bytes Daemon::idemDigest(int op,
    ZuCSpan target, ZuCSpan body, ZuCSpan ifMatch, ZuCSpan ifNoneMatch)
{
  String canonical;
  canonical << op << '\n' << target << '\n' << ifMatch << '\n' <<
    ifNoneMatch << '\n' << body;
  Bytes digest;
  digest.length(Ztls::MD<>::Size, false);
  Ztls::MD<> md;
  md.update(ZuBSpan{canonical});
  md.finish(digest);
  ZuClear(canonical);
  return digest;
}

void Daemon::adminRequest_2(
    const Work &work, int op, ActorKind::T actorKind, String actorID,
    Bytes digest, String idemKey, IdemBeginFn complete)
{
  auto route = managementRoute(op);
  if (!idemKey || (route && route->method == Zhttp::Method::GET)) {
    complete(IdemBegin{.execute = true});
    return;
  }
  auto requests = m_db->requests;
  requests->run(0, [credit = work, requests, actorKind, actorID = ZuMv(actorID), op,
      idemKey = ZuMv(idemKey), digest = ZuMv(digest),
      complete = ZuMv(complete)]() mutable {
    auto work = ZuMv(credit);
    String lookupActor = actorID;
    String lookupKey = idemKey;
    requests->find<0>(0, ZuFwdTuple(actorKind, ZuMv(lookupActor),
      ActionID(op), ZuMv(lookupKey)), [credit = work, actorKind,
        actorID = ZuMv(actorID), op, idemKey = ZuMv(idemKey),
        digest = ZuMv(digest), complete = ZuMv(complete)](
          ZdbRowRef<IdemRequest> row) mutable {
      auto work = ZuMv(credit);
      if (row) {
	if (!Ztls::ctEqual(row->data().requestDigest, digest)) {
	  complete(IdemBegin{.result = adminErrorResult(409, "conflict",
	    "idempotency key reused with different request")});
	  return;
	}
	if (row->data().status == RequestStatus::Complete) {
	  complete(IdemBegin{.result = AdminResult{adminJSON(AdminIdem{
	    idemKey, "complete", row->data().resultIDs}), 200}});
	} else if (row->data().status == RequestStatus::Pending) {
	  complete(IdemBegin{.result = AdminResult{adminJSON(AdminIdem{
	    idemKey, "pending", {}}), 202}});
	} else {
	  complete(IdemBegin{.result = adminErrorResult(
	    503, "unavailable", "invalid request state")});
	}
	return;
      }
      int64_t now = Zm::now().sec();
      IdemRequest request{.actorKind = actorKind, .actorID = actorID,
	.operation = ActionID(op), .idempotence = idemKey,
	.requestDigest = digest, .status = RequestStatus::Pending,
	.expires = now + 86400, .version = 1,
	.created = now, .updated = now};
      complete(IdemBegin{.request = ZuMv(request), .execute = true});
    });
  });
}

} // namespace Zum
