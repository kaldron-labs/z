//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_session_cleanup.hh"

namespace Zum {

ZfStruct(, (SessionCleanupSaga, FB),
  (sessions,	(Ctor<0>),	UDTVec),
  (updated,	(Ctor<1>),	Int64));

SessionCleanupSaga::SessionCleanupSaga(SessionDeleteVec sessions_, int64_t updated_) :
  sessions(ZuMv(sessions_)), updated{updated_} { }

SessionCleanupSaga::SessionCleanupSaga(SessionCleanupArgs args) :
  SessionCleanupSaga{ZuMv(args.sessions), args.updated} { }

SessionCleanupSaga::~SessionCleanupSaga() = default;

SagaRef sessionCleanup(ZuBSpan data) {
  return SessionCleanupSaga::load(data);
}

Zdb_::SagaDef sessionCleanupDef() {
  return SessionCleanupSaga::def();
}

SagaRef sessionCleanup(SessionCleanupArgs args) {
  return new SessionCleanupSaga{ZuMv(args)};
}

} // namespace Zum
