//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_client_edit_HH
#define zumd_client_edit_HH

#include <zof/zumd_saga_client_edit.hh>

namespace Zum {

struct ClientEditSaga : public ZmHeap<ClientEditSaga>,
    public ZdbSaga<ClientEditSaga, DB> {
friend inline ZuStringT<"Zum.ClientEditSaga"> ZmHeapID(ClientEditSaga *);
friend Zfb::AsTable<"Zum.fbs.ClientEdit"> ZfbFmt(ClientEditSaga *);

  using Base = ZdbSaga<ClientEditSaga, DB>;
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
  using Type = ZuStringT<"clientEdit.v1">;
  enum { Secret = 16 };
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<Client>>;

  Client	before;
  String	ifMatch;
  Client	values;
  uint8_t	fields = 0;
  int64_t	updated = 0;
  IdemRequest	request;
  bool		stateOnly = false;
  State::T	state = State::Pending;
  uint32_t	overlapSeconds = 0;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI unsigned recordError(const Client &) const;
  ZumAPI void edit(Client &) const;
  ZumAPI Client result() const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void updateClient(CompleteFn complete);
  template <bool Fwd> void releaseClient(CompleteFn complete);
  void finish(CompleteFn complete);

  ClientEditSaga() = default;
  ClientEditSaga(
    Client before_, String ifMatch_, Client values_, uint8_t fields_, int64_t updated_,
    IdemRequest request_, bool stateOnly_, State::T state_, uint32_t overlapSeconds_);
  ClientEditSaga(ClientEditArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~ClientEditSaga() override;
};

} // namespace Zum

#endif /* zumd_client_edit_HH */
