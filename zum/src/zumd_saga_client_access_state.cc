//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_saga_cli_acc_state.hh>
#include <zof/zumd_identity_db.hh>
#include <zof/zumd_app_db.hh>
#include <zof/zumd_provider_db.hh>
#include <zof/zumd_key_db.hh>
#include <zof/zumd_request_db.hh>
#include <zof/zumd_saga_admin_ops.hh>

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

  bool unchanged() const { return state == before.state; }
  ZumAPI unsigned recordError(const ClientAccess &) const;
  void edit(ClientAccess &item) const
  {
    item.state = state;
    item.authVersion = before.authVersion + 1;
  }

  template <bool Fwd> void openRequest(CompleteFn complete) {
    requestInsert<Fwd>(this, db()->requests, request, ZuMv(complete));
  }
  template <bool Fwd> void updateClientAccess(CompleteFn complete) {
    recordEdit<Fwd>(this, db()->clientAccess, ZuMv(complete));
  }
  template <bool Fwd> void releaseClientAccess(CompleteFn complete) {
    appEditRelease<Fwd>(this, db()->clientAccess, ZuMv(complete));
  }
  void finish(CompleteFn complete) {
    requestComplete(this, db()->requests, request, {}, updated, ZuMv(complete));
  }

  ClientAccessStateSaga() = default;
  ClientAccessStateSaga(
    ClientAccess before_, String ifMatch_, int64_t updated_, IdemRequest request_,
    State::T state_)
  :
    before{ZuMv(before_)},
    ifMatch{ZuMv(ifMatch_)},
    updated{ZuMv(updated_)},
    request{ZuMv(request_)},
    state{ZuMv(state_)} { }
  ClientAccessStateSaga(ClientAccessStateArgs args) :
    ClientAccessStateSaga{
      ZuMv(args.before), ZuMv(args.ifMatch), ZuMv(args.updated), ZuMv(args.request),
      ZuMv(args.state)}
  {
    response = ZuMv(args.result);
  }
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  ~ClientAccessStateSaga() override;
};

constexpr ZdbSagaPhase ClientAccessStateSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.client_access, Update, ZdbSagaBoth(updateClientAccess)),
  ZdbSagaPhase(zum.client_access, Update, ZdbSagaBoth(releaseClientAccess)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

ZfStruct(, (ClientAccessStateSaga, FB),
  (before,	(Ctor<0>),			UDT),
  (ifMatch,	(Ctor<1>),			String),
  (updated,	(Ctor<2>),			Int64),
  (request,	(Ctor<3>),			UDT),
  (state,	(Ctor<4>, Enum<State::Map>),	Int8));

unsigned ClientAccessStateSaga::recordError(const ClientAccess &item) const
{
  return accessStateError(*this, item);
}

ClientAccessStateSaga::~ClientAccessStateSaga() = default;

SagaRef clientAccessState(ZuBSpan data) {
  return ClientAccessStateSaga::load(data);
}

Zdb_::SagaDef clientAccessStateDef() {
  return ClientAccessStateSaga::def();
}
SagaRef clientAccessState(ClientAccessStateArgs args) {
  return new ClientAccessStateSaga{ZuMv(args)};
}

} // namespace Zum
