//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_saga_provider_add.hh>
#include <zof/zumd_identity_db.hh>
#include <zof/zumd_app_db.hh>
#include <zof/zumd_provider_db.hh>
#include <zof/zumd_key_db.hh>
#include <zof/zumd_request_db.hh>
#include <zof/zumd_saga_admin_ops.hh>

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

  bool unchanged() const { return false; }
  ZumAPI void validate(Zdb_::SagaCompleteFn);
  ZumAPI Provider result() const;

  template <bool Fwd> void openRequest(CompleteFn complete) {
    requestInsert<Fwd>(this, db()->requests, request, ZuMv(complete));
  }
  template <bool Fwd> void insertProvider(CompleteFn complete) {
    recordPut<Fwd, true>(this, db()->providers, ZuMv(complete));
  }
  template <bool Fwd> void releaseProvider(CompleteFn complete) {
    appEditRelease<Fwd>(this, db()->providers, ZuMv(complete));
  }
  void finish(CompleteFn complete) {
    StringVec ids;
    ids.push(String{} << values.id);
    requestComplete(this, db()->requests, request, ZuMv(ids), updated, ZuMv(complete));
  }

  ProviderAddSaga() = default;
  ProviderAddSaga(Provider before_, Provider values_, int64_t updated_, IdemRequest request_) :
    before{ZuMv(before_)},
    values{ZuMv(values_)},
    updated{ZuMv(updated_)},
    request{ZuMv(request_)} { }
  ProviderAddSaga(ProviderAddArgs args) :
    ProviderAddSaga{
      ZuMv(args.before), ZuMv(args.values), ZuMv(args.updated), ZuMv(args.request)}
  {
    response = ZuMv(args.result);
    if (response) response->item = result();
  }
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  ~ProviderAddSaga() override;
};

constexpr ZdbSagaPhase ProviderAddSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.provider, Insert, ZdbSagaBoth(insertProvider)),
  ZdbSagaPhase(zum.provider, Update, ZdbSagaBoth(releaseProvider)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

ZfStruct(, (ProviderAddSaga, FB),
  (before,	(Ctor<0>),	UDT),
  (values,	(Ctor<1>),	UDT),
  (updated,	(Ctor<2>),	Int64),
  (request,	(Ctor<3>),	UDT));

Provider ProviderAddSaga::result() const
{
  Provider item = values;
  item.state = State::Active;
  item.version = 1;
  item.created = item.updated = updated;
  item.owner = 0;
  return item;
}

void ProviderAddSaga::validate(Zdb_::SagaCompleteFn complete)
{
  if (!values.id || values.id == UINT64_MAX || values.id != before.id ||
      !values.name || !values.issuer || !values.clientID || !values.roleClaim ||
      values.claimSource < 0 || values.claimSource >= ClaimSource::N) {
    setError(400); complete(false); return;
  }
  if (before.version) { setError(409); complete(false); return; }
  complete(true);
}

ProviderAddSaga::~ProviderAddSaga() = default;

SagaRef providerAdd(ZuBSpan data) {
  return ProviderAddSaga::load(data);
}

Zdb_::SagaDef providerAddDef() {
  return ProviderAddSaga::def();
}
SagaRef providerAdd(ProviderAddArgs args) {
  return new ProviderAddSaga{ZuMv(args)};
}

} // namespace Zum
