//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_app_action_add_HH
#define zumd_app_action_add_HH

#include <zof/zumd_saga_app_action_add.hh>

namespace Zum {

struct AppActionAddSaga : public ZmHeap<AppActionAddSaga>,
    public ZdbSaga<AppActionAddSaga, DB> {
friend inline ZuStringT<"Zum.AppActionAddSaga"> ZmHeapID(AppActionAddSaga *);
friend Zfb::AsTable<"Zum.fbs.AppActionAdd"> ZfbFmt(AppActionAddSaga *);

  using Base = ZdbSaga<AppActionAddSaga, DB>;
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
  using Type = ZuStringT<"appActionAdd.v2">;
  static const ZdbSagaPhase	phases[];

  AppID		appID = 0;
  ActionID	actionID = 0;
  String	name;
  String	label;
  int64_t	created = 0;
  uint64_t	oldAppVersion = 0;
  uint64_t	oldAuthVersion = 0;
  int64_t	oldUpdated = 0;
  IdemRequest	request;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void updateApp(CompleteFn complete);
  template <bool Fwd> void insertAction(CompleteFn complete);
  template <bool Fwd> void updateAction(CompleteFn complete);
  template <bool Fwd> void releaseApp(CompleteFn complete);
  void finish(CompleteFn complete);

  AppActionAddSaga() = default;
  AppActionAddSaga(
    AppID appID_, ActionID actionID_, String name_, String label_, int64_t created_,
    uint64_t oldAppVersion_, uint64_t oldAuthVersion_, int64_t oldUpdated_,
    IdemRequest request_);
  AppActionAddSaga(AppActionAddArgs args);
  static const Zdb_::SagaDef &def();
  ~AppActionAddSaga() override;
};

} // namespace Zum

#endif /* zumd_app_action_add_HH */
