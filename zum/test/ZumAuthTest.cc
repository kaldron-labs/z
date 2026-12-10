//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZuBase64URL.hh>
#include <zof/ZuMatcher.hh>

#include <string.h>

#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>

#include <zof/ZfCf.hh>

#include "../../zdb/test/ZdbTestCf.hh"
#include <zof/ZiLog.hh>

#include <zof/ZiMxConfig.hh>

#include <zof/ZdbMemStore.hh>

#include <zof/zumd_admin.hh>
#include <zof/zumd_authorize.hh>
#include <zof/zumd_db.hh>
#include <zof/zumd_db_ops.hh>
#include <zof/zumd_key_db.hh>
#include <zof/zumd_saga_admin_ops.hh>
#include <zof/zumd_discovery.hh>
#include <zof/zumd_http.hh>
#include <zof/zumd_jwt.hh>
#include <zof/zumd_oauth.hh>
#include <zof/zumd_oidc.hh>
#include <zof/zumd_passkey.hh>
#include <zof/zumd_request.hh>
#include <zof/zumd_session.hh>
#include <zof/zumd_token.hh>
#include <zof/zumd_revoke.hh>
#include <zof/zumd_webauthn.hh>

#include <zof/ZtlsMD.hh>
#include <zof/ZtlsCOSE.hh>
#include <zof/ZtlsPK.hh>
#include <zof/ZtlsRandom.hh>
#include <zof/ZtlsSec.hh>

#include "ZumTestSupport.hh"

using namespace ZuTestUtil;
using namespace zumtest;


static void actions()
{
  ZuTestScope(actions);
  Zum::ActionBitmap durable{128U};
  durable.set(1);
  durable.set(2);
  durable.set(65);
  Zum::ActionBitmap delegated{128U};
  delegated.set(2);
  delegated.set(65);
  delegated.set(66);

  auto effective = Zum::intersectActions(ZuMv(durable), delegated);
  ZuCheck(!effective[1]);
  ZuCheck(effective[2]);
  ZuCheck(effective[65]);
  ZuCheck(!effective[66]);

  Zum::ActionBitmap ceiling{128U};
  ceiling.set(2);
  auto narrowed = Zum::intersectActions(ZuMv(effective), ceiling);
  Zum::ActionBitmap wide{130U};
  wide.set(1).set(129);
  Zum::ActionBitmap shortLimit{2U};
  shortLimit.set(1);
  auto shortResult = Zum::intersectActions(Zum::ActionBitmap{wide}, shortLimit);
  ZuCheck(shortResult[1] && !shortResult[129]);
  auto emptyResult = Zum::intersectActions(ZuMv(wide), Zum::ActionBitmap{});
  ZuCheck(!emptyResult[1] && !emptyResult[129] && !emptyResult.length());
  ZuCheck(narrowed[2]);
  ZuCheck(!narrowed[65]);

  Zum::Client client{.id = "browser", .appID = 1};
  client.identityScopes.push("openid");
  client.identityScopes.push("profile");
  ZuCheck(Zum::clientType(Zum::ClientProfile::Browser) ==
    Zum::ClientType::Public);
  ZuCheck(Zum::clientType(Zum::ClientProfile::Native) ==
    Zum::ClientType::Public);
  ZuCheck(Zum::clientType(Zum::ClientProfile::Server) ==
    Zum::ClientType::Confidential);
  ZuCheck(Zum::clientType(Zum::ClientProfile::T(-1)) < 0);
  Zum::StringVec redirects;
  redirects.push("https://app.example/callback");
  ZuCheck(!Zum::clientConfigValid(Zum::ClientProfile::Native,
    Zum::ClientGrant::AuthCode(), true, redirects));
  ZuCheck(Zum::clientConfigValid(Zum::ClientProfile::Native,
    Zum::ClientGrant::AuthCode() | Zum::ClientGrant::Refresh(),
    true, redirects));
  // A native client stays public even when it persists tokens in a vault.
  ZuCheck(!Zum::clientConfigValid(Zum::ClientProfile::Native,
    Zum::ClientGrant::ClientCredentials(), false, redirects));
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(actions);
  return 0;
}
