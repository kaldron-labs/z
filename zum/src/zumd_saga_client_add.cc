//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_saga_client_add.hh>
#include <zof/zumd_identity_db.hh>
#include <zof/zumd_app_db.hh>
#include <zof/zumd_provider_db.hh>
#include <zof/zumd_key_db.hh>
#include <zof/zumd_request_db.hh>
#include <zof/zumd_saga_admin_ops.hh>
#include <zof/ZtlsSec.hh>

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

  bool unchanged() const { return false; }
  ZumAPI unsigned appError(const App &) const;
  ZumAPI void validate(Zdb_::SagaCompleteFn);
  ZumAPI Client result() const;

  template <bool Fwd> void openRequest(CompleteFn complete) {
    requestInsert<Fwd>(this, db()->requests, request, ZuMv(complete));
  }
  template <bool Fwd> void lockApp(CompleteFn complete) {
    appEditStart<Fwd>(this, ZuMv(complete));
  }
  template <bool Fwd> void insertClient(CompleteFn complete) {
    recordPut<Fwd, true>(this, db()->clients, ZuMv(complete));
  }
  template <bool Fwd> void releaseClient(CompleteFn complete) {
    appEditRelease<Fwd>(this, db()->clients, ZuMv(complete));
  }
  template <bool Fwd> void publishApp(CompleteFn complete) {
    appEditPublish<Fwd>(this, true, ZuMv(complete));
  }
  void finish(CompleteFn complete) {
    StringVec ids;
    ids.push(values.id);
    requestComplete(this, db()->requests, request, ZuMv(ids), updated, ZuMv(complete));
  }

  ClientAddSaga() = default;
  ClientAddSaga(
    App app_, Client before_, Client values_, int64_t updated_, IdemRequest request_)
  :
    app{ZuMv(app_)},
    before{ZuMv(before_)},
    values{ZuMv(values_)},
    updated{ZuMv(updated_)},
    request{ZuMv(request_)} { }
  ClientAddSaga(ClientAddArgs args) :
    ClientAddSaga{
      ZuMv(args.app), ZuMv(args.before), ZuMv(args.values), ZuMv(args.updated),
      ZuMv(args.request)}
  {
    response = ZuMv(args.result);
    if (response) response->item = result();
  }
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  ~ClientAddSaga() override;
};

constexpr ZdbSagaPhase ClientAddSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.client, Insert, ZdbSagaBoth(insertClient)),
  ZdbSagaPhase(zum.client, Update, ZdbSagaBoth(releaseClient)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

ZfStruct(, (ClientAddSaga, FB),
  (app,		(Ctor<0>),	UDT),
  (before,	(Ctor<1>),	UDT),
  (values,	(Ctor<2>),	UDT),
  (updated,	(Ctor<3>),	Int64),
  (request,	(Ctor<4>),	UDT));

unsigned ClientAddSaga::appError(const App &item) const
{
  return appVersionError(app, item);
}

Client ClientAddSaga::result() const
{
  Client item = values;
  item.state = State::Active;
  item.version = item.secretVersion = 1;
  item.created = item.updated = updated;
  item.owner = 0;
  return item;
}

void ClientAddSaga::validate(Zdb_::SagaCompleteFn complete)
{
  if (!values.id || values.id != before.id || !values.appID ||
      values.appID != app.id || values.appID != before.appID ||
      !clientConfigValid(values.profile, values.grants, values.refreshAllowed,
        values.redirects)) {
    setError(400); complete(false); return;
  }
  if (clientType(values.profile) == ClientType::Confidential ?
      values.secretDigest.length() != Ztls::SecretHash::Size :
      bool(values.secretDigest)) {
    setError(400); complete(false); return;
  }
  if (before.version) { setError(409); complete(false); return; }
  complete(true);
}

ClientAddSaga::~ClientAddSaga() = default;

SagaRef clientAdd(ZuBSpan data) {
  return ClientAddSaga::load(data);
}

Zdb_::SagaDef clientAddDef() {
  return ClientAddSaga::def();
}
SagaRef clientAdd(ClientAddArgs args) {
  return new ClientAddSaga{ZuMv(args)};
}

} // namespace Zum
