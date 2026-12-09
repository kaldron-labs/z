//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_catalog_publish.hh"

namespace Zum {

ZfStruct(, (CatalogPublishSaga, FB),
  (before,		(Ctor<0>),	UDT),
  (after,		(Ctor<1>),	UDT),
  (actions,		(Ctor<2>),	UDT),
  (roles,		(Ctor<3>),	UDT),
  (clients,		(Ctor<4>),	UDT),
  (clientAccess,	(Ctor<5>),	UDT),
  (request,		(Ctor<6>),	UDT));

CatalogPublishSaga::CatalogPublishSaga(App before_, App after_, CatalogRows actions_,
    CatalogRows roles_, CatalogRows clients_, CatalogRows clientAccess_,
    IdemRequest request_) : before{ZuMv(before_)}, after{ZuMv(after_)},
  actions{ZuMv(actions_)}, roles{ZuMv(roles_)}, clients{ZuMv(clients_)},
  clientAccess{ZuMv(clientAccess_)}, request{ZuMv(request_)} { }

CatalogPublishSaga::CatalogPublishSaga(CatalogPublishArgs args) :
  CatalogPublishSaga{ZuMv(args.before), ZuMv(args.after),
    ZuMv(args.actions), ZuMv(args.roles), ZuMv(args.clients),
    ZuMv(args.clientAccess), ZuMv(args.request)} { }

CatalogPublishSaga::~CatalogPublishSaga() = default;

SagaRef catalogPublish(ZuBSpan data) {
  return CatalogPublishSaga::load(data);
}

Zdb_::SagaDef catalogPublishDef() {
  return CatalogPublishSaga::def();
}

SagaRef catalogPublish(CatalogPublishArgs args) {
  return new CatalogPublishSaga{ZuMv(args)};
}

} // namespace Zum
