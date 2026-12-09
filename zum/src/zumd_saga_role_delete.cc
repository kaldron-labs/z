//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_role_delete.hh"

namespace Zum {

ZfStruct(ZumAPI, (RoleDeleteSaga, FB),
  (app,		(Ctor<0>),	UDT),
  (role,	(Ctor<1>),	UDT),
  (members,	(Ctor<2>),	BytesVec),
  (clients,	(Ctor<3>),	BytesVec),
  (admins,	(Ctor<4>),	BytesVec),
  (maps,	(Ctor<5>),	BytesVec),
  (updated,	(Ctor<6>),	Int64),
  (request,	(Ctor<7>),	UDT));

RoleDeleteSaga::RoleDeleteSaga(App app_, Role role_, BytesVec members_, BytesVec clients_,
    BytesVec admins_, BytesVec maps_, int64_t updated_, IdemRequest request_) :
  app{ZuMv(app_)}, role{ZuMv(role_)}, members(ZuMv(members_)),
  clients(ZuMv(clients_)), admins(ZuMv(admins_)), maps(ZuMv(maps_)),
  updated{updated_}, request{ZuMv(request_)} { }

RoleDeleteSaga::RoleDeleteSaga(RoleDeleteArgs args) :
  RoleDeleteSaga{ZuMv(args.app), ZuMv(args.role), ZuMv(args.members),
    ZuMv(args.clients), ZuMv(args.admins), ZuMv(args.maps), args.updated,
    ZuMv(args.request)} { }

RoleDeleteSaga::~RoleDeleteSaga() = default;

SagaRef roleDelete(ZuBSpan data) {
  return RoleDeleteSaga::load(data);
}

Zdb_::SagaDef roleDeleteDef() {
  return RoleDeleteSaga::def();
}

SagaRef roleDelete(RoleDeleteArgs args) { return new RoleDeleteSaga{ZuMv(args)}; }

} // namespace Zum
