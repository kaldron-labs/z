//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_client_access_state_HH
#define zumd_client_access_state_HH

#include <zof/zumd_saga_cli_acc_state.hh>

namespace Zum {

struct ClientAccessStateSaga : public ZmHeap<ClientAccessStateSaga>,
    public ZdbSaga<ClientAccessStateSaga, DB> {
friend inline ZuStringT<"Zum.ClientAccessStateSaga"> ZmHeapID(ClientAccessStateSaga *);
friend Zfb::AsTable<"Zum.fbs.ClientAccessState"> ZfbFmt(ClientAccessStateSaga *);

  using Base = ZdbSaga<ClientAccessStateSaga, DB>;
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
  using Type = ZuStringT<"clientAccessState.v1">;
  enum { stateOnly = false };
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<ClientAccess>>;

  ClientAccess	before;
  String	ifMatch;
  int64_t	updated = 0;
  IdemRequest	request;
  State::T	state = State::Pending;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI unsigned recordError(const ClientAccess &) const;
  void edit(ClientAccess &item) const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void updateClientAccess(CompleteFn complete);
  template <bool Fwd> void releaseClientAccess(CompleteFn complete);
  void finish(CompleteFn complete);

  ClientAccessStateSaga() = default;
  ClientAccessStateSaga(
    ClientAccess before_, String ifMatch_, int64_t updated_, IdemRequest request_,
    State::T state_);
  ClientAccessStateSaga(ClientAccessStateArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~ClientAccessStateSaga() override;
};

} // namespace Zum

#endif /* zumd_client_access_state_HH */
