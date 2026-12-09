//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_provider_add_HH
#define zumd_provider_add_HH

#include <zof/zumd_saga_provider_add.hh>

namespace Zum {

struct ProviderAddSaga : public ZmHeap<ProviderAddSaga>,
    public ZdbSaga<ProviderAddSaga, DB> {
friend inline ZuStringT<"Zum.ProviderAddSaga"> ZmHeapID(ProviderAddSaga *);
friend Zfb::AsTable<"Zum.fbs.ProviderAdd"> ZfbFmt(ProviderAddSaga *);

  using Base = ZdbSaga<ProviderAddSaga, DB>;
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
  using Type = ZuStringT<"providerAdd.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<Provider>>;

  Provider	before;
  Provider	values;
  int64_t	updated = 0;
  IdemRequest	request;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI void validate(Zdb_::SagaCompleteFn);
  ZumAPI Provider result() const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void insertProvider(CompleteFn complete);
  template <bool Fwd> void releaseProvider(CompleteFn complete);
  void finish(CompleteFn complete);

  ProviderAddSaga() = default;
  ProviderAddSaga(Provider before_, Provider values_, int64_t updated_, IdemRequest request_);
  ProviderAddSaga(ProviderAddArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~ProviderAddSaga() override;
};

} // namespace Zum

#endif /* zumd_provider_add_HH */
