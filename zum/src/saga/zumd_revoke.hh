//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_revoke_HH
#define zumd_revoke_HH

#include <zof/zumd_saga_revoke.hh>

namespace Zum {

struct RevokeSaga : public ZmHeap<RevokeSaga>,
    public ZdbSaga<RevokeSaga, DB> {
friend inline ZuStringT<"Zum.RevokeSaga"> ZmHeapID(RevokeSaga *);
friend Zfb::AsTable<"Zum.fbs.Revoke"> ZfbFmt(RevokeSaga *);

  using Base = ZdbSaga<RevokeSaga, DB>;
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
  using Type = ZuStringT<"revoke.v2">;
  static const ZdbSagaPhase	phases[];

  BytesVec		sessions;
  BytesVec		consents;
  BytesVec		grants;
  int64_t		updated = 0;
  IdemRequest		request;
  unsigned		error = 0;
  ZmRef<RevokeResult>	result;
  void setError(unsigned value) {
    error = value;
    if (result) result->error = value;
  }

  template <bool Fwd, bool Release, typename Table>
  void change(Table *table, const BytesVec &images, CompleteFn complete);
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void changeSession(CompleteFn complete);
  template <bool Fwd> void changeConsent(CompleteFn complete);
  template <bool Fwd> void changeGrant(CompleteFn complete);
  template <bool Fwd> void releaseSession(CompleteFn complete);
  template <bool Fwd> void releaseConsent(CompleteFn complete);
  template <bool Fwd> void releaseGrant(CompleteFn complete);
  void finish(CompleteFn complete);

  RevokeSaga() = default;
  RevokeSaga(BytesVec sessions_, BytesVec consents_, BytesVec grants_,
      int64_t updated_, IdemRequest request_,
      ZmRef<RevokeResult> result_ = {});
  RevokeSaga(RevokeArgs args);
  static const Zdb_::SagaDef &def();
  ~RevokeSaga() override;
};

} // namespace Zum

#endif /* zumd_revoke_HH */
