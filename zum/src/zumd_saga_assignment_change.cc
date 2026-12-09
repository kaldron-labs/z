//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_assignment_change.hh"

namespace Zum {

ZfStruct(, (AssignmentChangeSaga, FB),
  (appID,		(Ctor<0>),			UInt64),
  (userID,		(Ctor<1>),			UInt64),
  (oldRoles,		(Ctor<2>),			UInt64Vec),
  (newRoles,		(Ctor<3>),			UInt64Vec),
  (oldState,		(Ctor<4>, Enum<State::Map>),	Int8),
  (newState,		(Ctor<5>, Enum<State::Map>),	Int8),
  (version,		(Ctor<6>),			UInt64),
  (authVersion,		(Ctor<7>),			UInt64),
  (oldUpdated,		(Ctor<8>),			Int64),
  (updated,		(Ctor<9>),			Int64),
  (appVersion,		(Ctor<10>),			UInt64),
  (appAuthVersion,	(Ctor<11>),			UInt64),
  (appUpdated,		(Ctor<12>),			Int64),
  (request,		(Ctor<13>),			UDT),
  (assignRoles,		(Ctor<14>),			Bool),
  (ifMatch,		(Ctor<15>),			String));

AssignmentChangeSaga::AssignmentChangeSaga(
  AppID appID_, UserID userID_, IDVec oldRoles_, IDVec newRoles_, State::T oldState_,
  State::T newState_, uint64_t version_, uint64_t authVersion_, int64_t oldUpdated_,
  int64_t updated_, uint64_t appVersion_, uint64_t appAuthVersion_, int64_t appUpdated_,
  IdemRequest request_, bool assignRoles_, String ifMatch_)
:
  appID{ZuMv(appID_)},
  userID{ZuMv(userID_)},
  oldRoles{ZuMv(oldRoles_)},
  newRoles{ZuMv(newRoles_)},
  oldState{ZuMv(oldState_)},
  newState{ZuMv(newState_)},
  version{ZuMv(version_)},
  authVersion{ZuMv(authVersion_)},
  oldUpdated{ZuMv(oldUpdated_)},
  updated{ZuMv(updated_)},
  appVersion{ZuMv(appVersion_)},
  appAuthVersion{ZuMv(appAuthVersion_)},
  appUpdated{ZuMv(appUpdated_)},
  request{ZuMv(request_)},
  assignRoles{ZuMv(assignRoles_)},
  ifMatch{ZuMv(ifMatch_)} { }

AssignmentChangeSaga::AssignmentChangeSaga(AssignmentChangeArgs args) :
  AssignmentChangeSaga{
    ZuMv(args.appID), ZuMv(args.userID), ZuMv(args.oldRoles), ZuMv(args.newRoles),
    ZuMv(args.oldState), ZuMv(args.newState), ZuMv(args.version), ZuMv(args.authVersion),
    ZuMv(args.oldUpdated), ZuMv(args.updated), ZuMv(args.appVersion),
    ZuMv(args.appAuthVersion), ZuMv(args.appUpdated), ZuMv(args.request),
    ZuMv(args.assignRoles), ZuMv(args.ifMatch)}
{
  response = ZuMv(args.result);
}

AssignmentChangeSaga::~AssignmentChangeSaga() = default;

SagaRef assignmentChange(ZuBSpan data) {
  return AssignmentChangeSaga::load(data);
}

Zdb_::SagaDef assignmentChangeDef() {
  return AssignmentChangeSaga::def();
}

SagaRef assignmentChange(AssignmentChangeArgs args) {
  return new AssignmentChangeSaga{ZuMv(args)};
}

} // namespace Zum
