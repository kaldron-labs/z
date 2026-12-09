//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_policy_put_HH
#define zumd_policy_put_HH

#include <zof/zumd_saga_policy_put.hh>

namespace Zum {

struct PolicyPutSaga : public ZmHeap<PolicyPutSaga>,
    public ZdbSaga<PolicyPutSaga, DB> {
friend inline ZuStringT<"Zum.PolicyPutSaga"> ZmHeapID(PolicyPutSaga *);
friend Zfb::AsTable<"Zum.fbs.PolicyPut"> ZfbFmt(PolicyPutSaga *);

  using Base = ZdbSaga<PolicyPutSaga, DB>;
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
  using Type = ZuStringT<"policyPut.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<AuthPolicy>>;

  App		app;
  AuthPolicy	before;
  AuthPolicy	values;
  String	ifMatch;
  String	ifNoneMatch;
  int64_t	updated = 0;
  IdemRequest	request;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI unsigned appError(const App &) const;
  ZumAPI unsigned recordError(const AuthPolicy &) const;
  ZumAPI void validate(Zdb_::SagaCompleteFn);
  ZumAPI AuthPolicy result() const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void lockApp(CompleteFn complete);
  template <bool Fwd> void insertAuthPolicy(CompleteFn complete);
  template <bool Fwd> void updateAuthPolicy(CompleteFn complete);
  template <bool Fwd> void releaseAuthPolicy(CompleteFn complete);
  template <bool Fwd> void publishApp(CompleteFn complete);
  void finish(CompleteFn complete);

  PolicyPutSaga() = default;
  PolicyPutSaga(
    App app_, AuthPolicy before_, AuthPolicy values_, String ifMatch_, String ifNoneMatch_,
    int64_t updated_, IdemRequest request_);
  PolicyPutSaga(PolicyPutArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~PolicyPutSaga() override;
};

} // namespace Zum

#endif /* zumd_policy_put_HH */
