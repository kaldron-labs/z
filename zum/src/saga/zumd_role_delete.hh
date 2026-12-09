//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_role_delete_HH
#define zumd_role_delete_HH

#include <zof/zumd_saga_role_delete.hh>

namespace Zum {

struct RoleDeleteSaga : public ZmHeap<RoleDeleteSaga>,
    public ZdbSaga<RoleDeleteSaga, DB> {
friend inline ZuStringT<"Zum.RoleDeleteSaga"> ZmHeapID(RoleDeleteSaga *);
friend Zfb::AsTable<"Zum.fbs.RoleDelete"> ZfbFmt(RoleDeleteSaga *);

  using Base = ZdbSaga<RoleDeleteSaga, DB>;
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
  using Type = ZuStringT<"roleDelete.v2">;
  static const ZdbSagaPhase	phases[];

  App		app;
  Role		role;
  BytesVec	members;
  BytesVec	clients;
  BytesVec	admins;
  BytesVec	maps;
  int64_t	updated = 0;
  IdemRequest	request;
  template <typename T>
  static auto authVersion(const T &item);
  template <typename T>
  static void authVersion(T &item, uint64_t value);
  template <bool Fwd, bool Release, typename Table>
  void refs(Table *table, const BytesVec &images, CompleteFn complete);
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void updateApp(CompleteFn complete);
  template <bool Fwd> void updateRole(CompleteFn complete);
  template <bool Fwd> void changeAssignment(CompleteFn complete);
  template <bool Fwd> void changeClientAccess(CompleteFn complete);
  template <bool Fwd> void changeAdminAccess(CompleteFn complete);
  template <bool Fwd> void deleteRoleMap(CompleteFn complete);
  template <bool Fwd> void releaseAssignment(CompleteFn complete);
  template <bool Fwd> void releaseClientAccess(CompleteFn complete);
  template <bool Fwd> void releaseAdminAccess(CompleteFn complete);
  template <bool Fwd> void releaseRole(CompleteFn complete);
  template <bool Fwd> void releaseApp(CompleteFn complete);
  void finish(CompleteFn complete);

  RoleDeleteSaga() = default;
  RoleDeleteSaga(App app_, Role role_, BytesVec members_, BytesVec clients_,
      BytesVec admins_, BytesVec maps_, int64_t updated_, IdemRequest request_);
  RoleDeleteSaga(RoleDeleteArgs args);
  static const Zdb_::SagaDef &def();
  ~RoleDeleteSaga() override;
};

} // namespace Zum

#endif /* zumd_role_delete_HH */
