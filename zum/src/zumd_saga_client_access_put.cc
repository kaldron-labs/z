//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_saga_client_access.hh>
#include <zof/zumd_identity_db.hh>
#include <zof/zumd_app_db.hh>
#include <zof/zumd_provider_db.hh>
#include <zof/zumd_key_db.hh>
#include <zof/zumd_request_db.hh>
#include <zof/zumd_saga_admin_ops.hh>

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

  bool unchanged() const { return false; }
  ZumAPI unsigned appError(const App &) const;
  ZumAPI unsigned recordError(const ClientAccess &) const;
  ZumAPI void validate(Zdb_::SagaCompleteFn);
  ZumAPI ClientAccess result() const;

  template <bool Fwd> void openRequest(CompleteFn complete) {
    requestInsert<Fwd>(this, db()->requests, request, ZuMv(complete));
  }
  template <bool Fwd> void lockApp(CompleteFn complete) {
    appEditStart<Fwd>(this, ZuMv(complete));
  }
  template <bool Fwd> void insertClientAccess(CompleteFn complete) {
    recordPut<Fwd, true>(this, db()->clientAccess, ZuMv(complete));
  }
  template <bool Fwd> void updateClientAccess(CompleteFn complete) {
    recordPut<Fwd, false>(this, db()->clientAccess, ZuMv(complete));
  }
  template <bool Fwd> void releaseClientAccess(CompleteFn complete) {
    appEditRelease<Fwd>(this, db()->clientAccess, ZuMv(complete));
  }
  template <bool Fwd> void publishApp(CompleteFn complete) {
    appEditPublish<Fwd>(this, true, ZuMv(complete));
  }
  void finish(CompleteFn complete) {
    requestComplete(this, db()->requests, request, {}, updated, ZuMv(complete));
  }

  ClientAccessPutSaga() = default;
  ClientAccessPutSaga(
    App app_, ClientAccess before_, ClientAccess values_, String ifMatch_,
    String ifNoneMatch_, int64_t updated_, IdemRequest request_)
  :
    app{ZuMv(app_)},
    before{ZuMv(before_)},
    values{ZuMv(values_)},
    ifMatch{ZuMv(ifMatch_)},
    ifNoneMatch{ZuMv(ifNoneMatch_)},
    updated{ZuMv(updated_)},
    request{ZuMv(request_)} { }
  ClientAccessPutSaga(ClientAccessPutArgs args) :
    ClientAccessPutSaga{
      ZuMv(args.app), ZuMv(args.before), ZuMv(args.values), ZuMv(args.ifMatch),
      ZuMv(args.ifNoneMatch), ZuMv(args.updated), ZuMv(args.request)}
  {
    response = ZuMv(args.result);
    if (response) response->item = result();
  }
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  ~ClientAccessPutSaga() override;
};

constexpr ZdbSagaPhase ClientAccessPutSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.client_access, Insert, ZdbSagaBoth(insertClientAccess)),
  ZdbSagaPhase(zum.client_access, Update, ZdbSagaBoth(updateClientAccess)),
  ZdbSagaPhase(zum.client_access, Update, ZdbSagaBoth(releaseClientAccess)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

ZfStruct(, (ClientAccessPutSaga, FB),
  (app,		(Ctor<0>),	UDT),
  (before,	(Ctor<1>),	UDT),
  (values,	(Ctor<2>),	UDT),
  (ifMatch,	(Ctor<3>),	String),
  (ifNoneMatch,	(Ctor<4>),	String),
  (updated,	(Ctor<5>),	Int64),
  (request,	(Ctor<6>),	UDT));

unsigned ClientAccessPutSaga::appError(const App &item) const
{
  return appVersionError(app, item);
}

unsigned ClientAccessPutSaga::recordError(const ClientAccess &item) const
{
  if (auto code = putError(*this, item)) return code;
  return item.authVersion != before.authVersion || before.authVersion == UINT64_MAX ? 409 : 0;
}

ClientAccess ClientAccessPutSaga::result() const { return accessResult(*this); }

void ClientAccessPutSaga::validate(Zdb_::SagaCompleteFn complete)
{
  if (!values.appID || values.appID != app.id || values.appID != before.appID ||
      !values.clientID || values.clientID != before.clientID ||
      !uniqueRefs(values.roleIDs)) {
    setError(400); complete(false); return;
  }
  if (!before.version && (ifMatch || ifNoneMatch != "*")) {
    setError(ifMatch ? 412 : 428); complete(false); return;
  }
  auto clients = db()->clients;
  clients->run(0, [this, clients, complete = ZuMv(complete)]() mutable {
    clients->template find<0>(0, ZuFwdTuple(values.clientID),
      [this, complete = ZuMv(complete)](ZdbRowRef<Client> row) mutable {
	if (!row || row->data().owner || row->data().state != State::Active) {
	  setError(400); complete(false); return;
	}
	accessRefs(this, 0, ZuMv(complete));
      });
  });
}

ClientAccessPutSaga::~ClientAccessPutSaga() = default;

SagaRef clientAccessPut(ZuBSpan data) {
  return ClientAccessPutSaga::load(data);
}

Zdb_::SagaDef clientAccessPutDef() {
  return ClientAccessPutSaga::def();
}
SagaRef clientAccessPut(ClientAccessPutArgs args) {
  return new ClientAccessPutSaga{ZuMv(args)};
}

} // namespace Zum
