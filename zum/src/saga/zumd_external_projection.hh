//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_external_projection_HH
#define zumd_external_projection_HH

#include <zof/zumd_saga_ext_projection.hh>

namespace Zum {

struct ExternalProjectionSaga : public ZmHeap<ExternalProjectionSaga>,
    public ZdbSaga<ExternalProjectionSaga, DB> {
friend inline ZuStringT<"Zum.ExternalProjectionSaga"> ZmHeapID(ExternalProjectionSaga *);
friend Zfb::AsTable<"Zum.fbs.ExternalProjection"> ZfbFmt(ExternalProjectionSaga *);

  using Base = ZdbSaga<ExternalProjectionSaga, DB>;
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
  using Type = ZuStringT<"externalProjection.v1">;
  static const ZdbSagaPhase	phases[];

  ProviderID	providerID = 0;
  String	issuer;
  String	subject;
  UserID	userID = 0;
  String	name;
  Bytes		handle;
  int64_t	created = 0;
  template <bool Fwd> void insertExtIdentity(CompleteFn complete);
  template <bool Fwd> void insertUser(CompleteFn complete);
  template <bool Fwd> void updateUser(CompleteFn complete);
  template <bool Fwd> void releaseUser(CompleteFn complete);
  void finish(CompleteFn complete);

  ExternalProjectionSaga() = default;
  ExternalProjectionSaga(
      ProviderID providerID_, String issuer_,
      String subject_, UserID userID_,
      String name_, Bytes handle_,
      int64_t created_);
  ExternalProjectionSaga(ExternalProjectionArgs args);
  static const Zdb_::SagaDef &def();
  ~ExternalProjectionSaga() override;
};

} // namespace Zum

#endif /* zumd_external_projection_HH */
