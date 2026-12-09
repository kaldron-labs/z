//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_provider_edit_HH
#define zumd_provider_edit_HH

#include <zof/zumd_saga_provider_edit.hh>

namespace Zum {

struct ProviderEditSaga : public ZmHeap<ProviderEditSaga>,
    public ZdbSaga<ProviderEditSaga, DB> {
friend inline ZuStringT<"Zum.ProviderEditSaga"> ZmHeapID(ProviderEditSaga *);
friend Zfb::AsTable<"Zum.fbs.ProviderEdit"> ZfbFmt(ProviderEditSaga *);

  using Base = ZdbSaga<ProviderEditSaga, DB>;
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
  using Type = ZuStringT<"providerEdit.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<Provider>>;

  Provider	before;
  String	ifMatch;
  Provider	values;
  uint8_t	fields = 0;
  int64_t	updated = 0;
  IdemRequest	request;
  bool		stateOnly = false;
  State::T	state = State::Pending;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI unsigned recordError(const Provider &) const;
  ZumAPI void edit(Provider &) const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void updateProvider(CompleteFn complete);
  template <bool Fwd> void releaseProvider(CompleteFn complete);
  void finish(CompleteFn complete);

  ProviderEditSaga() = default;
  ProviderEditSaga(
    Provider before_, String ifMatch_, Provider values_, uint8_t fields_, int64_t updated_,
    IdemRequest request_, bool stateOnly_, State::T state_);
  ProviderEditSaga(ProviderEditArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~ProviderEditSaga() override;
};

} // namespace Zum

#endif /* zumd_provider_edit_HH */
