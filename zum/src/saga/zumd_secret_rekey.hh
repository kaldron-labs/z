//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_secret_rekey_HH
#define zumd_secret_rekey_HH

#include <zof/zumd_saga_secret_rekey.hh>

namespace Zum {

struct SecretRekeySaga : public ZmHeap<SecretRekeySaga>,
    public ZdbSaga<SecretRekeySaga, DB> {
friend inline ZuStringT<"Zum.SecretRekeySaga"> ZmHeapID(SecretRekeySaga *);
friend Zfb::AsTable<"Zum.fbs.SecretRekey"> ZfbFmt(SecretRekeySaga *);

  using Base = ZdbSaga<SecretRekeySaga, DB>;
  using Base::db;
  using Base::id;
  using Base::iteration;
  using Base::skip;
  using Base::insert;
  using Base::update;
  using Base::findUpd;
  using Base::findDel;
  using Base::result_;
  using Base::shard;
  using Type = ZuStringT<"secretRekey.v2">;
  static const ZdbSagaPhase	phases[];
  enum { ProviderField, EvidenceField, SignKeyField, SSFField };

  unsigned	field = ProviderField;
  ProviderID	providerID = 0;
  AppID		appID = 0;
  UserID	userID = 0;
  String	keyID;
  Bytes		before;
  Bytes		after;
  template <bool Fwd, auto Field, typename Table, typename Key>
  void replace(Table *table, Key key, Zdb_::SagaCompleteFn complete);
  template <bool Fwd> void updateProvider(CompleteFn complete);
  template <bool Fwd> void updateEvidence(CompleteFn complete);
  template <bool Fwd> void updateSignKey(CompleteFn complete);
  void finish(CompleteFn complete);
  SecretRekeySaga() = default;
  SecretRekeySaga(unsigned field_, ProviderID providerID_, AppID appID_,
      UserID userID_, String keyID_, Bytes before_, Bytes after_);
  SecretRekeySaga(SecretRekeyArgs args);
  static const Zdb_::SagaDef &def();
  ~SecretRekeySaga() override;
};

} // namespace Zum

#endif /* zumd_secret_rekey_HH */
