//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_external_projection.hh"

namespace Zum {

ZfStruct(, (ExternalProjectionSaga, FB),
  (providerID,	(Ctor<0>),	UInt64),
  (issuer,	(Ctor<1>),	String),
  (subject,	(Ctor<2>),	String),
  (userID,	(Ctor<3>),	UInt64),
  (name,	(Ctor<4>),	String),
  (handle,	(Ctor<5>),	Bytes),
  (created,	(Ctor<6>),	Int64));

ExternalProjectionSaga::ExternalProjectionSaga(
    ProviderID providerID_, String issuer_,
    String subject_, UserID userID_,
    String name_, Bytes handle_,
    int64_t created_) :
  providerID{ZuMv(providerID_)},
  issuer{ZuMv(issuer_)},
  subject{ZuMv(subject_)},
  userID{ZuMv(userID_)},
  name{ZuMv(name_)},
  handle{ZuMv(handle_)},
  created{ZuMv(created_)} { }

ExternalProjectionSaga::ExternalProjectionSaga(ExternalProjectionArgs args) :
  ExternalProjectionSaga{
    ZuMv(args.providerID), ZuMv(args.issuer), ZuMv(args.subject),
    ZuMv(args.userID), ZuMv(args.name), ZuMv(args.handle),
    ZuMv(args.created)} { }

ExternalProjectionSaga::~ExternalProjectionSaga() = default;

SagaRef externalProjection(ZuBSpan data) {
  return ExternalProjectionSaga::load(data);
}

Zdb_::SagaDef externalProjectionDef() {
  return ExternalProjectionSaga::def();
}

SagaRef externalProjection(ExternalProjectionArgs args) {
  return new ExternalProjectionSaga{ZuMv(args)};
}

} // namespace Zum
