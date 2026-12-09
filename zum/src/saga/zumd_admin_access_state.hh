//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_admin_access_state_HH
#define zumd_admin_access_state_HH

#include <zof/zumd_saga_admin_acc_state.hh>

namespace Zum {

struct AdminAccessStateSaga : public ZmHeap<AdminAccessStateSaga>,
    public ZdbSaga<AdminAccessStateSaga, DB> {
friend inline ZuStringT<"Zum.AdminAccessStateSaga"> ZmHeapID(AdminAccessStateSaga *);
friend Zfb::AsTable<"Zum.fbs.AdminAccessState"> ZfbFmt(AdminAccessStateSaga *);

  using Base = ZdbSaga<AdminAccessStateSaga, DB>;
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
  using Type = ZuStringT<"adminAccessState.v1">;
  enum { stateOnly = false };
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<AdminAccess>>;

  AdminAccess	before;
  String	ifMatch;
  int64_t	updated = 0;
  IdemRequest	request;
  State::T	state = State::Pending;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI unsigned recordError(const AdminAccess &) const;
  void edit(AdminAccess &item) const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void updateAdminAccess(CompleteFn complete);
  template <bool Fwd> void releaseAdminAccess(CompleteFn complete);
  void finish(CompleteFn complete);

  AdminAccessStateSaga() = default;
  AdminAccessStateSaga(
    AdminAccess before_, String ifMatch_, int64_t updated_, IdemRequest request_,
    State::T state_);
  AdminAccessStateSaga(AdminAccessStateArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~AdminAccessStateSaga() override;
};

} // namespace Zum

#endif /* zumd_admin_access_state_HH */
