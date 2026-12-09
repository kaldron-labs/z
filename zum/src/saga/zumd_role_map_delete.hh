//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_role_map_delete_HH
#define zumd_role_map_delete_HH

#include <zof/zumd_saga_role_map_delete.hh>

namespace Zum {

struct RoleMapDeleteSaga : public ZmHeap<RoleMapDeleteSaga>,
    public ZdbSaga<RoleMapDeleteSaga, DB> {
friend inline ZuStringT<"Zum.RoleMapDeleteSaga"> ZmHeapID(RoleMapDeleteSaga *);
friend Zfb::AsTable<"Zum.fbs.RoleMapDelete"> ZfbFmt(RoleMapDeleteSaga *);

  using Base = ZdbSaga<RoleMapDeleteSaga, DB>;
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
  using Type = ZuStringT<"roleMapDelete.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<RoleMap>>;

  App		app;
  RoleMap	before;
  String	ifMatch;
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
  unsigned recordError(const RoleMap &) const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void lockApp(CompleteFn complete);
  template <bool Fwd> void deleteRoleMap(CompleteFn complete);
  template <bool Fwd> void publishApp(CompleteFn complete);
  void finish(CompleteFn complete);

  RoleMapDeleteSaga() = default;
  RoleMapDeleteSaga(App app_, RoleMap before_, String ifMatch_,
      int64_t updated_, IdemRequest request_,
      ResultRef response_ = {});
  RoleMapDeleteSaga(RoleMapDeleteArgs args);
  static const Zdb_::SagaDef &def();
  ~RoleMapDeleteSaga() override;
};

} // namespace Zum

#endif /* zumd_role_map_delete_HH */
