//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_saga_role_add.hh>
#include <zof/zumd_app_db.hh>
#include <zof/zumd_saga_admin_ops.hh>
#include <zof/zumd_request_db.hh>

namespace Zum {

struct RoleAddSaga : public ZmHeap<RoleAddSaga>,
    public ZdbSaga<RoleAddSaga, DB> {
friend inline ZuStringT<"Zum.RoleAddSaga"> ZmHeapID(RoleAddSaga *);
friend Zfb::AsTable<"Zum.fbs.RoleAdd"> ZfbFmt(RoleAddSaga *);

  using Base = ZdbSaga<RoleAddSaga, DB>;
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
  using Type = ZuStringT<"roleAdd.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<Role>>;

  App		app;
  Role		before;
  Role		values;
  int64_t	updated = 0;
  IdemRequest	request;
  unsigned	error = 0;
  ResultRef	response;

  void setError(unsigned value) {
    error = value;
    if (response) response->error = value;
  }

  bool unchanged() const { return false; }
  unsigned appError(const App &) const;
  void validate(Zdb_::SagaCompleteFn);
  Role result() const;

  template <bool Fwd> void openRequest(CompleteFn complete) {
    requestInsert<Fwd>(this, db()->requests, request, ZuMv(complete));
  }
  template <bool Fwd> void lockApp(CompleteFn complete) {
    appEditStart<Fwd>(this, ZuMv(complete));
  }
  template <bool Fwd> void insertRole(CompleteFn complete) {
    recordPut<Fwd, true>(this, db()->roles, ZuMv(complete));
  }
  template <bool Fwd> void releaseRole(CompleteFn complete) {
    appEditRelease<Fwd>(this, db()->roles, ZuMv(complete));
  }
  template <bool Fwd> void publishApp(CompleteFn complete) {
    appEditPublish<Fwd>(this, true, ZuMv(complete));
  }
  void finish(CompleteFn complete) {
    StringVec ids;
    ids.push(String{} << values.id);
    requestComplete(this, db()->requests, request, ZuMv(ids), updated, ZuMv(complete));
  }

  RoleAddSaga() = default;
  RoleAddSaga(App app_, Role before_, Role values_, int64_t updated_,
      IdemRequest request_, ResultRef response_ = {}) :
    app{ZuMv(app_)}, before{ZuMv(before_)}, values{ZuMv(values_)},
    updated{updated_}, request{ZuMv(request_)}, response{ZuMv(response_)} {
    if (response) response->item = result();
  }
  RoleAddSaga(RoleAddArgs args) :
    RoleAddSaga{
      ZuMv(args.app), ZuMv(args.before), ZuMv(args.values), args.updated,
      ZuMv(args.request), ZuMv(args.result)}
  { }
  ~RoleAddSaga() override;
};

constexpr ZdbSagaPhase RoleAddSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.role, Insert, ZdbSagaBoth(insertRole)),
  ZdbSagaPhase(zum.role, Update, ZdbSagaBoth(releaseRole)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

ZfStruct(ZumAPI, (RoleAddSaga, FB),
  (app,		(Ctor<0>),	UDT),
  (before,	(Ctor<1>),	UDT),
  (values,	(Ctor<2>),	UDT),
  (updated,	(Ctor<3>),	Int64),
  (request,	(Ctor<4>),	UDT));

unsigned RoleAddSaga::appError(const App &item) const
{
  return appVersionError(app, item);
}

Role RoleAddSaga::result() const
{
  return Role{.appID = values.appID, .id = values.id, .name = values.name,
    .label = values.label, .state = State::Active, .origin = Origin::Custom,
    .version = 1, .created = updated, .updated = updated};
}

void RoleAddSaga::validate(Zdb_::SagaCompleteFn complete)
{
  setError(catalogAddError(*this));
  if (error) { complete(false); return; }
  // The app is owned by this saga until publication. Names, including
  // tombstones, remain reserved throughout that interval.
  auto roles = db()->roles;
  roles->run(0, [this, roles, complete = ZuMv(complete)]() mutable {
    roles->template find<1>(0, ZuFwdTuple(values.appID, values.name),
	[this, complete = ZuMv(complete)](ZdbRowRef<Role> row) mutable {
      // A recovered insert can have reached the later release step before
      // restart, leaving this saga's row with no owner. The saved insert UN
      // still determines whether to replay the insert or skip its effect.
      if (row && !(row->data().id == values.id &&
	  (row->data().owner == id() || !row->data().owner) &&
	  row->data().version == 1)) {
	setError(409); complete(false); return;
      }
      complete(true);
    });
  });
}

RoleAddSaga::~RoleAddSaga() = default;

SagaRef roleAdd(ZuBSpan data) {
  return RoleAddSaga::load(data);
}

Zdb_::SagaDef roleAddDef() {
  return RoleAddSaga::def();
}
SagaRef roleAdd(RoleAddArgs args) { return new RoleAddSaga{ZuMv(args)}; }

} // namespace Zum
