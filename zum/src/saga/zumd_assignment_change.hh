//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_assignment_change_HH
#define zumd_assignment_change_HH

#include <zof/zumd_saga_assign_change.hh>

namespace Zum {

struct AssignmentChangeSaga : public ZmHeap<AssignmentChangeSaga>,
    public ZdbSaga<AssignmentChangeSaga, DB> {
friend inline ZuStringT<"Zum.AssignmentChangeSaga"> ZmHeapID(AssignmentChangeSaga *);
friend Zfb::AsTable<"Zum.fbs.AssignmentChange"> ZfbFmt(AssignmentChangeSaga *);

  using Base = ZdbSaga<AssignmentChangeSaga, DB>;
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
  using Type = ZuStringT<"assignmentChange.v2">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<Assignment>>;

  AppID		appID = 0;
  UserID	userID = 0;
  IDVec		oldRoles;
  IDVec		newRoles;
  State::T	oldState = State::Pending;
  State::T	newState = State::Pending;
  uint64_t	version = 0;
  uint64_t	authVersion = 0;
  int64_t	oldUpdated = 0;
  int64_t	updated = 0;
  uint64_t	appVersion = 0;
  uint64_t	appAuthVersion = 0;
  int64_t	appUpdated = 0;

  IdemRequest	request;

  bool		assignRoles = false;
  String	ifMatch;
  unsigned	error = 0; // Live response only; not recovery state.
  ResultRef	response;

  ZumAPI bool appValid(const App &, bool) const;
  ZumAPI unsigned memberError(const Assignment &, bool) const;
  ZumAPI void validate(Zdb_::SagaCompleteFn);
  ZumAPI void roles(unsigned, Zdb_::SagaCompleteFn);
  bool unchanged() const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void updateApp(CompleteFn complete);
  template <bool Fwd> void updateAssignment(CompleteFn complete);
  template <bool Fwd> void releaseAssignment(CompleteFn complete);
  template <bool Fwd> void releaseApp(CompleteFn complete);
  void finish(CompleteFn complete);

  AssignmentChangeSaga() = default;
  AssignmentChangeSaga(
    AppID appID_, UserID userID_, IDVec oldRoles_, IDVec newRoles_, State::T oldState_,
    State::T newState_, uint64_t version_, uint64_t authVersion_, int64_t oldUpdated_,
    int64_t updated_, uint64_t appVersion_, uint64_t appAuthVersion_, int64_t appUpdated_,
    IdemRequest request_, bool assignRoles_, String ifMatch_);
  AssignmentChangeSaga(AssignmentChangeArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~AssignmentChangeSaga() override;
};

} // namespace Zum

#endif /* zumd_assignment_change_HH */
