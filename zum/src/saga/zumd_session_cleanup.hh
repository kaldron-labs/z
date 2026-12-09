//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_session_cleanup_HH
#define zumd_session_cleanup_HH

#include <zof/zumd_saga_session_cleanup.hh>

namespace Zum {

struct SessionCleanupSaga : public ZmHeap<SessionCleanupSaga>,
    public ZdbSaga<SessionCleanupSaga, DB> {
friend inline ZuStringT<"Zum.SessionCleanupSaga"> ZmHeapID(SessionCleanupSaga *);
friend Zfb::AsTable<"Zum.fbs.SessionCleanup"> ZfbFmt(SessionCleanupSaga *);

  using Base = ZdbSaga<SessionCleanupSaga, DB>;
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
  using Type = ZuStringT<"sessionCleanup.v2">;
  static const ZdbSagaPhase	phases[];

  SessionDeleteVec	sessions;
  int64_t		updated = 0;
  unsigned		error = 0;
  template <bool Fwd> void deleteSession(CompleteFn complete);
  void finish(CompleteFn complete);

  SessionCleanupSaga() = default;
  SessionCleanupSaga(SessionDeleteVec sessions_, int64_t updated_);
  SessionCleanupSaga(SessionCleanupArgs args);
  static const Zdb_::SagaDef &def();
  ~SessionCleanupSaga() override;
};

} // namespace Zum

#endif /* zumd_session_cleanup_HH */
