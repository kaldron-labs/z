//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_client_add_HH
#define zumd_client_add_HH

#include <zof/zumd_saga_client_add.hh>

namespace Zum {

struct ClientAddSaga : public ZmHeap<ClientAddSaga>,
    public ZdbSaga<ClientAddSaga, DB> {
friend inline ZuStringT<"Zum.ClientAddSaga"> ZmHeapID(ClientAddSaga *);
friend Zfb::AsTable<"Zum.fbs.ClientAdd"> ZfbFmt(ClientAddSaga *);

  using Base = ZdbSaga<ClientAddSaga, DB>;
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
  using Type = ZuStringT<"clientAdd.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<Client>>;

  App		app;
  Client	before;
  Client	values;
  int64_t	updated = 0;
  IdemRequest	request;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI unsigned appError(const App &) const;
  ZumAPI void validate(Zdb_::SagaCompleteFn);
  ZumAPI Client result() const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void lockApp(CompleteFn complete);
  template <bool Fwd> void insertClient(CompleteFn complete);
  template <bool Fwd> void releaseClient(CompleteFn complete);
  template <bool Fwd> void publishApp(CompleteFn complete);
  void finish(CompleteFn complete);

  ClientAddSaga() = default;
  ClientAddSaga(
    App app_, Client before_, Client values_, int64_t updated_, IdemRequest request_);
  ClientAddSaga(ClientAddArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~ClientAddSaga() override;
};

} // namespace Zum

#endif /* zumd_client_add_HH */
