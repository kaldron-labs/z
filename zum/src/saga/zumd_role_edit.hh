//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_role_edit_HH
#define zumd_role_edit_HH

#include <zof/zumd_saga_role_edit.hh>

namespace Zum {

struct RoleEditSaga : public ZmHeap<RoleEditSaga>,
    public ZdbSaga<RoleEditSaga, DB> {
friend inline ZuStringT<"Zum.RoleEditSaga"> ZmHeapID(RoleEditSaga *);
friend Zfb::AsTable<"Zum.fbs.RoleEdit"> ZfbFmt(RoleEditSaga *);

  using Base = ZdbSaga<RoleEditSaga, DB>;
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
  using Type = ZuStringT<"roleEdit.v1">;
  static const ZdbSagaPhase	phases[];
  enum { Actions, Label, Status };

  using ResultRef = ZmRef<AdminEditResult<Role>>;

  App		app;
  Role		before;
  ActionIDVec	actionIDs;
  String	ifMatch;
  int64_t	updated = 0;
  IdemRequest	request;
  int8_t	kind = Actions;
  String	label;
  State::T	state = State::Pending;
  unsigned	error = 0;
  ResultRef	response;
  ActionBitmap	actions; // Reconstructed by the phase; not recovery state.

  void setError(unsigned value) {
    error = value;
    if (response) response->error = value;
  }

  bool unchanged() const;
  unsigned appError(const App &) const;
  unsigned roleError(const Role &) const;
  void validate(unsigned, Zdb_::SagaCompleteFn);
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void lockApp(CompleteFn complete);
  template <bool Fwd> void updateRole(CompleteFn complete);
  template <bool Fwd> void releaseRole(CompleteFn complete);
  template <bool Fwd> void publishApp(CompleteFn complete);
  void finish(CompleteFn complete);

  RoleEditSaga() = default;
  RoleEditSaga(App app_, Role before_, ActionIDVec actionIDs_,
      String ifMatch_, int64_t updated_, IdemRequest request_, int8_t kind_,
      String label_, State::T state_,
      ResultRef response_ = {});
  RoleEditSaga(RoleEditArgs args);
  static const Zdb_::SagaDef &def();
  ~RoleEditSaga() override;
};

} // namespace Zum

#endif /* zumd_role_edit_HH */
