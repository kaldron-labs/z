//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_app_action_add.hh"

namespace Zum {

ZfStruct(, (AppActionAddSaga, FB),
  (appID,		(Ctor<0>),	UInt64),
  (actionID,		(Ctor<1>),	UInt32),
  (name,		(Ctor<2>),	String),
  (label,		(Ctor<3>),	String),
  (created,		(Ctor<4>),	Int64),
  (oldAppVersion,	(Ctor<5>),	UInt64),
  (oldAuthVersion,	(Ctor<6>),	UInt64),
  (oldUpdated,		(Ctor<7>),	Int64),
  (request,		(Ctor<8>),	UDT));

AppActionAddSaga::AppActionAddSaga(
  AppID appID_, ActionID actionID_, String name_, String label_, int64_t created_,
  uint64_t oldAppVersion_, uint64_t oldAuthVersion_, int64_t oldUpdated_,
  IdemRequest request_)
:
  appID{ZuMv(appID_)},
  actionID{ZuMv(actionID_)},
  name{ZuMv(name_)},
  label{ZuMv(label_)},
  created{ZuMv(created_)},
  oldAppVersion{ZuMv(oldAppVersion_)},
  oldAuthVersion{ZuMv(oldAuthVersion_)},
  oldUpdated{ZuMv(oldUpdated_)},
  request{ZuMv(request_)} { }

AppActionAddSaga::AppActionAddSaga(AppActionAddArgs args) :
  AppActionAddSaga{
    ZuMv(args.appID), ZuMv(args.actionID), ZuMv(args.name), ZuMv(args.label),
    ZuMv(args.created), ZuMv(args.oldAppVersion), ZuMv(args.oldAuthVersion),
    ZuMv(args.oldUpdated), ZuMv(args.request)}
{
}

AppActionAddSaga::~AppActionAddSaga() = default;

SagaRef appActionAdd(ZuBSpan data) {
  return AppActionAddSaga::load(data);
}

Zdb_::SagaDef appActionAddDef() {
  return AppActionAddSaga::def();
}

SagaRef appActionAdd(AppActionAddArgs args) {
  return new AppActionAddSaga{ZuMv(args)};
}

} // namespace Zum
