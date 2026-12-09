//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_client_access_put_HH
#define zumd_client_access_put_HH

#include <zof/zumd_saga_client_access.hh>

namespace Zum {

struct ClientAccessPutSaga : public ZmHeap<ClientAccessPutSaga>,
    public ZdbSaga<ClientAccessPutSaga, DB> {
friend inline ZuStringT<"Zum.ClientAccessPutSaga"> ZmHeapID(ClientAccessPutSaga *);
friend Zfb::AsTable<"Zum.fbs.ClientAccessPut"> ZfbFmt(ClientAccessPutSaga *);

  using Base = ZdbSaga<ClientAccessPutSaga, DB>;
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
  using Type = ZuStringT<"clientAccessPut.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<ClientAccess>>;

  App		app;
  ClientAccess	before;
  ClientAccess	values;
  String	ifMatch;
  String	ifNoneMatch;
  int64_t	updated = 0;
  IdemRequest	request;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI unsigned appError(const App &) const;
  ZumAPI unsigned recordError(const ClientAccess &) const;
  ZumAPI void validate(Zdb_::SagaCompleteFn);
  ZumAPI ClientAccess result() const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void lockApp(CompleteFn complete);
  template <bool Fwd> void insertClientAccess(CompleteFn complete);
  template <bool Fwd> void updateClientAccess(CompleteFn complete);
  template <bool Fwd> void releaseClientAccess(CompleteFn complete);
  template <bool Fwd> void publishApp(CompleteFn complete);
  void finish(CompleteFn complete);

  ClientAccessPutSaga() = default;
  ClientAccessPutSaga(
    App app_, ClientAccess before_, ClientAccess values_, String ifMatch_,
    String ifNoneMatch_, int64_t updated_, IdemRequest request_);
  ClientAccessPutSaga(ClientAccessPutArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~ClientAccessPutSaga() override;
};

} // namespace Zum

#endif /* zumd_client_access_put_HH */
