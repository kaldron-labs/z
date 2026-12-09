//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_consent_code_HH
#define zumd_consent_code_HH

#include <zof/zumd_saga_consent_code.hh>

namespace Zum {

struct ConsentCodeSaga : public ZmHeap<ConsentCodeSaga>,
    public ZdbSaga<ConsentCodeSaga, DB> {
friend inline ZuStringT<"Zum.ConsentCodeSaga"> ZmHeapID(ConsentCodeSaga *);
friend Zfb::AsTable<"Zum.fbs.ConsentCode"> ZfbFmt(ConsentCodeSaga *);

  using Base = ZdbSaga<ConsentCodeSaga, DB>;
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
  using Type = ZuStringT<"consentCode.v1">;
  static const ZdbSagaPhase	phases[];

  Grant		beforeGrant;
  Grant		afterGrant;
  Consent	beforeConsent;
  IDVec		roleIDs;
  int64_t	now = 0;

  ZuStructKeyT<Consent, 0> consentKey() const;

  Consent result() const;
  template <typename Complete> void validate(Complete complete);
  template <bool Fwd, bool Publish>
  void grant(CompleteFn complete);
  template <bool Fwd> void updateGrant(CompleteFn complete);
  template <bool Fwd> void insertConsent(CompleteFn complete);
  template <bool Fwd> void updateConsent(CompleteFn complete);
  template <bool Fwd> void releaseGrant(CompleteFn complete);
  void finish(CompleteFn complete);

  ConsentCodeSaga() = default;
  ConsentCodeSaga(Grant beforeGrant_, Grant afterGrant_,
      Consent beforeConsent_, IDVec roleIDs_, int64_t now_);
  ConsentCodeSaga(ConsentCodeArgs args);
  static const Zdb_::SagaDef &def();
  ~ConsentCodeSaga() override;
};

} // namespace Zum

#endif /* zumd_consent_code_HH */
