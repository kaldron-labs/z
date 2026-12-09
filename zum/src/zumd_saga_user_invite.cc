//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_user_invite.hh"

namespace Zum {

ZfStruct(, (UserInviteSaga, FB),
  (before,	(Ctor<0>),	UDT),
  (values,	(Ctor<1>),	UDT),
  (updated,	(Ctor<3>),	Int64),
  (request,	(Ctor<4>),	UDT),
  (grant,	(Ctor<2>),	UDT),
  (external,	(Ctor<5>),	UDT));

UserInviteSaga::UserInviteSaga(
  User before_, User values_, Grant grant_, int64_t updated_, IdemRequest request_,
  User external_)
:
  before{ZuMv(before_)},
  values{ZuMv(values_)},
  grant{ZuMv(grant_)},
  updated{ZuMv(updated_)},
  request{ZuMv(request_)},
  external{ZuMv(external_)} { }

UserInviteSaga::UserInviteSaga(UserInviteArgs args) :
  UserInviteSaga{
    ZuMv(args.before), ZuMv(args.values), ZuMv(args.grant), ZuMv(args.updated),
    ZuMv(args.request), ZuMv(args.external)}
{
  response = ZuMv(args.result);
  if (response) response->item = result();
}

UserInviteSaga::~UserInviteSaga() = default;

SagaRef userInvite(ZuBSpan data) {
  return UserInviteSaga::load(data);
}

Zdb_::SagaDef userInviteDef() {
  return UserInviteSaga::def();
}

SagaRef userInvite(UserInviteArgs args) {
  return new UserInviteSaga{ZuMv(args)};
}

} // namespace Zum
