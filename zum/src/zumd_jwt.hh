//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ES256 access-token preparation and resource authorization

#ifndef zumd_jwt_HH
#define zumd_jwt_HH

#ifndef ZumLib_HH
#include <zof/ZumLib.hh>
#endif

#include <zof/ZuArray.hh>

#include <zof/zumd.hh>
#include <zof/ZumJWTVerify.hh>

namespace Ztls { class Random; }

namespace Zum {

// JWT IDs use 128 bits; ES256 hashes the signing input with SHA-256.
enum { JWTIDSize = 16, JWTDigestSize = 32 };

struct AccessClaims {
  String	issuerURL;
  String	subject;
  String	audience;
  String	clientID;
  String	jti;
  String	scope;
  StringVec	actions;
  StringVec	amr;
  int64_t	iat = 0;
  int64_t	nbf = 0;
  int64_t	exp = 0;
  int64_t	authTime = 0;
  AppID		appID = 0;
};

struct IDClaims {
  String	issuerURL;
  String	subject;
  String	audience;
  String	nonce;
  String	name;
  String	preferredUserName;
  String	email;
  StringVec	amr;
  int64_t	iat = 0;
  int64_t	exp = 0;
  int64_t	authTime = 0;
};

struct PreparedJWT {
  String	token;
  ZuBArray<JWTDigestSize> digest;

  PreparedJWT() : digest(JWTDigestSize, false) { }
};

ZumExtern bool interactiveClaims(
  Ztls::Random &, ZuCSpan issuerURL, const App &, const User &, const Client &,
  const ScopeSelection &, const ActionBitmap &, ZuSpan<const Action>,
  ZuCSpan authMethod, int64_t authTime, int64_t now, int64_t expires,
  AccessClaims &);
ZumExtern bool clientClaims(
  Ztls::Random &, ZuCSpan issuerURL, const App &, const Client &,
  const ScopeSelection &, const ActionBitmap &, ZuSpan<const Action>,
  AppID clientAppID, int64_t now, int64_t expires, AccessClaims &);
ZumExtern bool jwtPrepare(
  const AccessClaims &, ZuCSpan kid, const JWTLimits &, PreparedJWT &);
ZumExtern bool idClaims(
  ZuCSpan issuerURL, const User &, const Client &, const ScopeSelection &,
  ZuCSpan nonce,
  ZuCSpan authMethod, int64_t authTime, int64_t now, int64_t expires,
  IDClaims &);
ZumExtern bool idTokenPrepare(
  const IDClaims &, ZuCSpan kid, const JWTLimits &, PreparedJWT &);
ZumExtern bool scopeContains(ZuCSpan, ZuCSpan);
ZumExtern bool jwtFinish(
  PreparedJWT &, ZuBSpan derSignature, const JWTLimits &);
ZumExtern bool userInfoJSON(const User &, const Principal &, String &);
ZumExtern bool signKeyCreate(Ztls::Random &, ZuBSpan dbKey,
  ZuCSpan issuerURL, ZuCSpan id, int64_t now, SignKey &);

} // namespace Zum

#endif /* zumd_jwt_HH */
