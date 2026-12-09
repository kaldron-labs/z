//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_assignment_add.hh"

namespace Zum {

ZfStruct(, (AssignmentAddSaga, FB),
  (appID,	(Ctor<0>),	UInt64),
  (userID,	(Ctor<1>),	UInt64),
  (created,	(Ctor<2>),	Int64),
  (request,	(Ctor<3>),	UDT));

AssignmentAddSaga::AssignmentAddSaga(AppID appID_, UserID userID_, int64_t created_,
    IdemRequest request_, ResultRef result_) :
  appID{appID_}, userID{userID_}, created{created_},
  request{ZuMv(request_)}, result{ZuMv(result_)} { }

AssignmentAddSaga::AssignmentAddSaga(AssignmentAddArgs args) :
  AssignmentAddSaga{args.appID, args.userID, args.created,
    ZuMv(args.request), ZuMv(args.result)} { }

AssignmentAddSaga::~AssignmentAddSaga() = default;

SagaRef assignmentAdd(ZuBSpan data) {
  return AssignmentAddSaga::load(data);
}

Zdb_::SagaDef assignmentAddDef() {
  return AssignmentAddSaga::def();
}

SagaRef assignmentAdd(AssignmentAddArgs args) {
  return new AssignmentAddSaga{ZuMv(args)};
}

} // namespace Zum
