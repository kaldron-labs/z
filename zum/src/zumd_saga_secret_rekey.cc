//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_secret_rekey.hh"

namespace Zum {

ZfStruct(, (SecretRekeySaga, FB),
  (field,	(Ctor<0>, Deflt<SecretRekeySaga::ProviderField>),	UInt32),
  (providerID,	(Ctor<1>),					UInt64),
  (appID,	(Ctor<2>),					UInt64),
  (userID,	(Ctor<3>),					UInt64),
  (keyID,	(Ctor<4>),					String),
  (before,	(Ctor<5>),					Bytes),
  (after,	(Ctor<6>),					Bytes));

SecretRekeySaga::SecretRekeySaga(unsigned field_, ProviderID providerID_, AppID appID_,
    UserID userID_, String keyID_, Bytes before_, Bytes after_) :
  field{field_}, providerID{providerID_}, appID{appID_}, userID{userID_},
  keyID{ZuMv(keyID_)}, before{ZuMv(before_)}, after{ZuMv(after_)} { }

SecretRekeySaga::SecretRekeySaga(SecretRekeyArgs args) :
  SecretRekeySaga{args.field, args.providerID, args.appID, args.userID,
    ZuMv(args.keyID), ZuMv(args.before), ZuMv(args.after)} { }

SecretRekeySaga::~SecretRekeySaga() = default;

SagaRef secretRekey(ZuBSpan data) {
  return SecretRekeySaga::load(data);
}

Zdb_::SagaDef secretRekeyDef() {
  return SecretRekeySaga::def();
}

SagaRef secretRekey(SecretRekeyArgs args) {
  return new SecretRekeySaga{ZuMv(args)};
}

} // namespace Zum
