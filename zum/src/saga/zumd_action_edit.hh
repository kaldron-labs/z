//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_action_edit_HH
#define zumd_action_edit_HH

#include <zof/zumd_saga_action_edit.hh>

namespace Zum {

struct ActionEditSaga : public ZmHeap<ActionEditSaga>,
    public ZdbSaga<ActionEditSaga, DB> {
friend inline ZuStringT<"Zum.ActionEditSaga"> ZmHeapID(ActionEditSaga *);
friend Zfb::AsTable<"Zum.fbs.ActionEdit"> ZfbFmt(ActionEditSaga *);

  using Base = ZdbSaga<ActionEditSaga, DB>;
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
  using Type = ZuStringT<"actionEdit.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<Action>>;

  App		app;
  Action	before;
  String	ifMatch;
  int64_t	updated = 0;
  IdemRequest	request;
  State::T	state = State::Pending;
  unsigned	error = 0;
  ResultRef	response;
  void setError(unsigned value) {
    error = value;
    if (response) response->error = value;
  }

  bool unchanged() const;
  unsigned appError(const App &) const;
  unsigned actionError(const Action &) const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void lockApp(CompleteFn complete);
  template <bool Fwd> void updateAction(CompleteFn complete);
  template <bool Fwd> void releaseAction(CompleteFn complete);
  template <bool Fwd> void publishApp(CompleteFn complete);
  void finish(CompleteFn complete);

  ActionEditSaga() = default;
  ActionEditSaga(App app_, Action before_, String ifMatch_, int64_t updated_,
      IdemRequest request_, State::T state_,
      ResultRef response_ = {});
  ActionEditSaga(ActionEditArgs args);
  static const Zdb_::SagaDef &def();
  ~ActionEditSaga() override;
};

} // namespace Zum

#endif /* zumd_action_edit_HH */
