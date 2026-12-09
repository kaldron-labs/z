//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_role_add_HH
#define zumd_role_add_HH

#include <zof/zumd_saga_role_add.hh>

namespace Zum {

struct RoleAddSaga : public ZmHeap<RoleAddSaga>,
    public ZdbSaga<RoleAddSaga, DB> {
friend inline ZuStringT<"Zum.RoleAddSaga"> ZmHeapID(RoleAddSaga *);
friend Zfb::AsTable<"Zum.fbs.RoleAdd"> ZfbFmt(RoleAddSaga *);

  using Base = ZdbSaga<RoleAddSaga, DB>;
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
  using Type = ZuStringT<"roleAdd.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<Role>>;

  App		app;
  Role		before;
  Role		values;
  int64_t	updated = 0;
  IdemRequest	request;
  unsigned	error = 0;
  ResultRef	response;
  void setError(unsigned value) {
    error = value;
    if (response) response->error = value;
  }

  bool unchanged() const;
  unsigned appError(const App &) const;
  void validate(Zdb_::SagaCompleteFn);
  Role result() const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void lockApp(CompleteFn complete);
  template <bool Fwd> void insertRole(CompleteFn complete);
  template <bool Fwd> void releaseRole(CompleteFn complete);
  template <bool Fwd> void publishApp(CompleteFn complete);
  void finish(CompleteFn complete);

  RoleAddSaga() = default;
  RoleAddSaga(App app_, Role before_, Role values_, int64_t updated_,
      IdemRequest request_, ResultRef response_ = {});
  RoleAddSaga(RoleAddArgs args);
  static const Zdb_::SagaDef &def();
  ~RoleAddSaga() override;
};

} // namespace Zum

#endif /* zumd_role_add_HH */
