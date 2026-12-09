//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_assignment_add_HH
#define zumd_assignment_add_HH

#include <zof/zumd_saga_assignment_add.hh>

namespace Zum {

struct AssignmentAddSaga : public ZmHeap<AssignmentAddSaga>,
    public ZdbSaga<AssignmentAddSaga, DB> {
friend inline ZuStringT<"Zum.AssignmentAddSaga"> ZmHeapID(AssignmentAddSaga *);
friend Zfb::AsTable<"Zum.fbs.AssignmentAdd"> ZfbFmt(AssignmentAddSaga *);

  using Base = ZdbSaga<AssignmentAddSaga, DB>;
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
  using Type = ZuStringT<"assignmentAdd.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AssignmentAddResult>;

  AppID		appID = 0;
  UserID	userID = 0;
  int64_t	created = 0;
  IdemRequest	request;
  unsigned	error = 503; // Live response only; not recovery state.
  ResultRef	result;
  void setError(unsigned value) {
    error = value;
    if (result) result->error = value;
  }

  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void insertAssignment(CompleteFn complete);
  template <bool Fwd> void updateAssignment(CompleteFn complete);
  void finish(CompleteFn complete);

  AssignmentAddSaga() = default;
  AssignmentAddSaga(AppID appID_, UserID userID_, int64_t created_,
      IdemRequest request_, ResultRef result_ = {});
  AssignmentAddSaga(AssignmentAddArgs args);
  static const Zdb_::SagaDef &def();
  ~AssignmentAddSaga() override;
};

} // namespace Zum

#endif /* zumd_assignment_add_HH */
