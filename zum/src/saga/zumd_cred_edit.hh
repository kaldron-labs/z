//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_cred_edit_HH
#define zumd_cred_edit_HH

#include <zof/zumd_saga_cred_edit.hh>

namespace Zum {

struct CredEditSaga : public ZmHeap<CredEditSaga>,
    public ZdbSaga<CredEditSaga, DB> {
friend inline ZuStringT<"Zum.CredEditSaga"> ZmHeapID(CredEditSaga *);
friend Zfb::AsTable<"Zum.fbs.CredEdit"> ZfbFmt(CredEditSaga *);

  using Base = ZdbSaga<CredEditSaga, DB>;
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
  using Type = ZuStringT<"credEdit.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<Cred>>;

  Cred		before;
  String	ifMatch;
  String	label;
  int64_t	updated = 0;
  IdemRequest	request;
  bool		stateOnly = false;
  State::T	state = State::Pending;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI unsigned credError(const Cred &) const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void updateCred(CompleteFn complete);
  template <bool Fwd> void releaseCred(CompleteFn complete);
  void finish(CompleteFn complete);

  CredEditSaga() = default;
  CredEditSaga(
    Cred before_, String ifMatch_, String label_, int64_t updated_, IdemRequest request_,
    bool stateOnly_, State::T state_);
  CredEditSaga(CredEditArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~CredEditSaga() override;
};

} // namespace Zum

#endif /* zumd_cred_edit_HH */
