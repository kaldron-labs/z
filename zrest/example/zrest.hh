//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zrest_HH
#define zrest_HH

#include <zof/ZuDerive.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmObject.hh>
#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>
#include <zof/ZfJSON.hh>
#include <zof/ZfURI.hh>

enum {
  OAuthAppIDMax = 64,
  OAuthClientIDMax = 128,
  OAuthURLMax = 2048,
  OAuthScopeMax = 512,
  OAuthStateMax = 256,
  OAuthCodeMax = 256,
  OAuthVerifierMax = 128,
  OAuthTokenMax = 16U<<10,
  OAuthErrorDescMax = 512
};

ZuDerive(OAuthString, (ZtString<ZtStringHeapID<"zrest.OAuthString">>));
ZuDerive(OAuthSecret, (ZtString<ZtStringSecret<true,
  ZtStringHeapID<"zrest.OAuthString">>>));
ZuDerive(OAuthStringArray, (ZtArray<OAuthString,
  ZtArrayHeapID<"zrest.OAuthStrings">>));
struct OAuthStringVec : public OAuthStringArray {
  ZuDerive_(OAuthStringVec, OAuthStringArray);
  friend ZfJSON::AsArray<ZfFieldTC::String> ZfJSON_Fmt(OAuthStringVec *);
};

// Path components are deliberately represented as URI fields.  Callers load
// and save these objects, then validate the fixed profile components.
struct OAuthIssuerPath {
  OAuthString oauth2{"oauth2"};
  OAuthString app;
};
ZfStruct(, (OAuthIssuerPath, URI),
  (oauth2, (URI::PathIndex<0>, Required),	String),
  (app,    (URI::PathIndex<1>, Required),	String));

struct OAuthEndpointPath {
  OAuthString oauth2{"oauth2"};
  OAuthString app;
  OAuthString version{"v1"};
  OAuthString endpoint;
};
ZfStruct(, (OAuthEndpointPath, URI),
  (oauth2,   (URI::PathIndex<0>, Required),	String),
  (app,      (URI::PathIndex<1>, Required),	String),
  (version,  (URI::PathIndex<2>, Required),	String),
  (endpoint, (URI::PathIndex<3>, Required),	String));

struct OAuthMetadataPath {
  OAuthString wellKnown{".well-known"};
  OAuthString metadata{"oauth-authorization-server"};
  OAuthString oauth2{"oauth2"};
  OAuthString app;
};
ZfStruct(, (OAuthMetadataPath, URI),
  (wellKnown, (URI::PathIndex<0>, Required),		String),
  (metadata,  (URI::PathIndex<1>, Required),		String),
  (oauth2,    (URI::PathIndex<2>, Required),		String),
  (app,       (URI::PathIndex<3>, Required),		String));

struct OAuthAuthorizeReq : public ZmHeap<OAuthAuthorizeReq>, public ZmObject {
friend inline ZuStringT<"zrest.OAuthAuthorizeReq"> ZmHeapID(OAuthAuthorizeReq *);

  OAuthString responseType;
  OAuthString clientID;
  OAuthString redirectURI;
  OAuthString scope;
  OAuthString state;
  OAuthString codeChallenge;
  OAuthString codeChallengeMethod;
};

ZfStruct(, (OAuthAuthorizeReq, URI),
  (responseType, (URI::ID<"response_type">, Required),		String),
  (clientID, (URI::ID<"client_id">, Required),			String),
  (redirectURI, (URI::ID<"redirect_uri">, Required),		String),
  (scope, (Required),						String),
  (state, (Required),						String),
  (codeChallenge, (URI::ID<"code_challenge">, Required),	String),
  (codeChallengeMethod,
    (URI::ID<"code_challenge_method">, Required),		String));

struct OAuthCodeTokenReq : public ZmHeap<OAuthCodeTokenReq>, public ZmObject {
friend inline ZuStringT<"zrest.OAuthCodeTokenReq"> ZmHeapID(OAuthCodeTokenReq *);

  OAuthString grantType;
  OAuthString code;
  OAuthString redirectURI;
  OAuthString clientID;
  OAuthString codeVerifier;
};

ZfStruct(, (OAuthCodeTokenReq, URI),
  (grantType, (URI::ID<"grant_type">, Required),		String),
  (code, (Required),						String),
  (redirectURI, (URI::ID<"redirect_uri">, Required),		String),
  (clientID, (URI::ID<"client_id">, Required),			String),
  (codeVerifier, (URI::ID<"code_verifier">, Required),		String));

struct OAuthRefreshTokenReq : public ZmHeap<OAuthRefreshTokenReq>, public ZmObject {
friend inline ZuStringT<"zrest.OAuthRefreshTokenReq"> ZmHeapID(OAuthRefreshTokenReq *);

  OAuthString grantType;
  OAuthString refreshToken;
  OAuthString scope;
  OAuthString clientID;
};

ZfStruct(, (OAuthRefreshTokenReq, URI),
  (grantType, (URI::ID<"grant_type">, Required),		String),
  (refreshToken, (URI::ID<"refresh_token">, Required),		String),
  (scope, (JSON::Opt),						String),
  (clientID, (URI::ID<"client_id">, Required),			String));

struct OAuthRevokeReq : public ZmHeap<OAuthRevokeReq>, public ZmObject {
friend inline ZuStringT<"zrest.OAuthRevokeReq"> ZmHeapID(OAuthRevokeReq *);

  OAuthString token;
  OAuthString tokenTypeHint;
  OAuthString clientID;
};

ZfStruct(, (OAuthRevokeReq, URI),
  (token, (Required),						String),
  (tokenTypeHint, (URI::ID<"token_type_hint">, JSON::Opt),	String),
  (clientID, (URI::ID<"client_id">, Required),			String));

struct OAuthAuthorizeCodeRes {
  OAuthString code;
  OAuthString state;
  OAuthString issuerURL;
};
ZfStruct(, (OAuthAuthorizeCodeRes, URI),
  (code, (Required),				String),
  (state, (Required),				String),
  (issuerURL, (URI::ID<"iss">, Required),	String));

struct OAuthAuthorizeErrorRes {
  OAuthString error;
  OAuthString errorDescription;
  OAuthString state;
  OAuthString issuerURL;
};
ZfStruct(, (OAuthAuthorizeErrorRes, URI),
  (error, (Required),				String),
  (errorDescription,
    (URI::ID<"error_description">, JSON::Opt),	String),
  (state, (JSON::Opt),				String),
  (issuerURL, (URI::ID<"iss">, Required),	String));

struct OAuthTokenRes : public ZmHeap<OAuthTokenRes>, public ZmObject {
friend inline ZuStringT<"zrest.OAuthTokenRes"> ZmHeapID(OAuthTokenRes *);

  OAuthSecret accessToken;
  OAuthString tokenType;
  uint64_t expiresIn = 0;
  OAuthSecret refreshToken;
  OAuthString scope;
};

ZfStruct(, (OAuthTokenRes, JSON),
  (accessToken, (Name<"access_token">, Required),		String),
  (tokenType, (Name<"token_type">, Required),			String),
  (expiresIn, (Name<"expires_in">, Required),			UInt64),
  (refreshToken, (Name<"refresh_token">, JSON::Opt),		String),
  (scope, (Required),						String));

struct OAuthError : public ZmHeap<OAuthError>, public ZmObject {
friend inline ZuStringT<"zrest.OAuthError"> ZmHeapID(OAuthError *);

  OAuthString error;
  OAuthString errorDescription;
};

ZfStruct(, (OAuthError, JSON),
  (error, (Required),					String),
  (errorDescription,
    (Name<"error_description">, JSON::Opt),		String));

struct OAuthMetadata : public ZmHeap<OAuthMetadata>, public ZmObject {
friend inline ZuStringT<"zrest.OAuthMetadata"> ZmHeapID(OAuthMetadata *);

  OAuthString issuerURL;
  OAuthString authorizationEndpoint;
  OAuthString tokenEndpoint;
  OAuthString revocationEndpoint;
  OAuthString jwksURI;
  OAuthStringVec responseTypes;
  OAuthStringVec grantTypes;
  OAuthStringVec codeChallengeMethods;
  OAuthStringVec scopes;
  OAuthStringVec tokenAuthMethods;
  OAuthStringVec revokeAuthMethods;
};

ZfStruct(, (OAuthMetadata, JSON),
  (issuerURL, (Name<"issuer">, Required),					String),
  (authorizationEndpoint,
    (Name<"authorization_endpoint">, Required),					String),
  (tokenEndpoint,
    (Name<"token_endpoint">, Required),						String),
  (revocationEndpoint,
    (Name<"revocation_endpoint">, Required),					String),
  (jwksURI, (Name<"jwks_uri">, Required),					String),
  (responseTypes,
    (Name<"response_types_supported">, Required),				StringVec),
  (grantTypes,
    (Name<"grant_types_supported">, Required),					StringVec),
  (codeChallengeMethods,
    (Name<"code_challenge_methods_supported">, Required),			StringVec),
  (scopes, (Name<"scopes_supported">, Required),				StringVec),
  (tokenAuthMethods,
    (Name<"token_endpoint_auth_methods_supported">, Required),			StringVec),
  (revokeAuthMethods,
    (Name<"revocation_endpoint_auth_methods_supported">, Required),		StringVec));

struct OAuthAccessClaims {
  OAuthString issuerURL;
  OAuthString audience;
  OAuthString subject;
  OAuthString clientID;
  OAuthString scope;
  int64_t issuedAt = 0;
  int64_t notBefore = 0;
  int64_t expiry = 0;
  OAuthString tokenID;
};
ZfStruct(, (OAuthAccessClaims, JSON),
  (issuerURL, (Name<"iss">, Required),			String),
  (audience, (Name<"aud">, Required),			String),
  (subject, (Name<"sub">, Required),			String),
  (clientID, (Name<"client_id">, Required),		String),
  (scope, (Required),					String),
  (issuedAt, (Name<"iat">, Required),			Int64),
  (notBefore, (Name<"nbf">, Required),			Int64),
  (expiry, (Name<"exp">, Required),			Int64),
  (tokenID, (Name<"jti">, Required),			String));

struct OAuthJWK {
  OAuthString keyID;
  OAuthString keyType;
  OAuthString curve;
  OAuthString use;
  OAuthString algorithm;
  OAuthString x;
  OAuthString y;
};
ZfStruct(, (OAuthJWK, JSON),
  (keyID, (Name<"kid">, Required),		String),
  (keyType, (Name<"kty">, Required),		String),
  (curve, (Name<"crv">, Required),		String),
  (use, (Required),				String),
  (algorithm, (Name<"alg">, Required),		String),
  (x, (Required),				String),
  (y, (Required),				String));
ZuDerive(OAuthJWKArray, (ZtArray<OAuthJWK,
  ZtArrayHeapID<"zrest.OAuthJWKs">>));
struct OAuthJWKVec : public OAuthJWKArray {
  ZuDerive_(OAuthJWKVec, OAuthJWKArray);
  friend ZfJSON::AsArray<ZfFieldTC::UDT> ZfJSON_Fmt(OAuthJWKVec *);
};
struct OAuthJWKS : public ZmHeap<OAuthJWKS>, public ZmObject {
friend inline ZuStringT<"zrest.OAuthJWKS"> ZmHeapID(OAuthJWKS *);
 OAuthJWKVec keys; };

ZfStruct(, (OAuthJWKS, JSON), (keys, (Required), UDT));

using PingPath = ZuStringT<"/api/ping">;

struct Ping : public ZmHeap<Ping>, public ZmObject {
friend inline ZuStringT<"zrest.Ping"> ZmHeapID(Ping *);
 bool ping = false; };

struct Pong : public ZmHeap<Pong>, public ZmObject {
friend inline ZuStringT<"zrest.Pong"> ZmHeapID(Pong *);
 bool pong = false; };

ZfStruct(, (Ping, URI), (ping, (Required), Bool));
ZfStruct(, (Pong, JSON), (pong, (Required), Bool));

#endif /* zrest_HH */
