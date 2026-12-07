//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_saga_role_map_delete.hh>
#include <zof/zumd_app_db.hh>
#include <zof/zumd_provider_db.hh>
#include <zof/zumd_saga_admin_ops.hh>
#include <zof/zumd_request_db.hh>

namespace Zum {

struct RoleMapDeleteSaga : public ZmHeap<RoleMapDeleteSaga>,
    public ZdbSaga<RoleMapDeleteSaga, DB> {
friend inline ZuStringT<"Zum.RoleMapDeleteSaga"> ZmHeapID(RoleMapDeleteSaga *);
friend Zfb::AsTable<"Zum.fbs.RoleMapDelete"> ZfbFmt(RoleMapDeleteSaga *);

  using Base = ZdbSaga<RoleMapDeleteSaga, DB>;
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
  using Type = ZuStringT<"roleMapDelete.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<RoleMap>>;

  App		app;
  RoleMap	before;
  String	ifMatch;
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
  unsigned recordError(const RoleMap &) const;

  template <bool Fwd> void openRequest(CompleteFn complete) {
    requestInsert<Fwd>(this, db()->requests, request, ZuMv(complete));
  }
  template <bool Fwd> void lockApp(CompleteFn complete) {
    appEditStart<Fwd>(this, ZuMv(complete));
  }
  template <bool Fwd> void deleteRoleMap(CompleteFn complete) {
    auto table = db()->roleMaps;
    table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
      if constexpr (Fwd) {
        RoleMapTable::Key<0> key{ZuStructKey<0>(before)};
        this->template findDel<0>(table, 0, key, ZuMv(complete),
	  [this](ZdbRow<RoleMap> *row, CompleteFn &&complete) mutable {
	    if (!row) { setError(404); complete(false); return; }
	    if (auto code = recordError(row->data())) {
	      setError(code); complete(false); return;
	    }
	    complete(row->commit());
	  });
      } else {
        ZdbRowRef<RoleMap> row = new ZdbRow<RoleMap>{table, ZdbShard{0}};
        insert(table, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<RoleMap> *row, CompleteFn &&complete) mutable {
	    new (row->ptr()) RoleMap{before};
	    complete(row->commit());
	  });
      }
    });
  }
  template <bool Fwd> void publishApp(CompleteFn complete) {
    appEditPublish<Fwd>(this, true, ZuMv(complete));
  }
  void finish(CompleteFn complete) {
    requestComplete(this, db()->requests, request, {}, updated, ZuMv(complete));
  }

  RoleMapDeleteSaga() = default;
  RoleMapDeleteSaga(App app_, RoleMap before_, String ifMatch_,
      int64_t updated_, IdemRequest request_,
      ResultRef response_ = {}) :
    app{ZuMv(app_)}, before{ZuMv(before_)}, ifMatch{ZuMv(ifMatch_)},
    updated{updated_}, request{ZuMv(request_)}, response{ZuMv(response_)} { }
  RoleMapDeleteSaga(RoleMapDeleteArgs args) :
    RoleMapDeleteSaga{
      ZuMv(args.app), ZuMv(args.before), ZuMv(args.ifMatch), args.updated,
      ZuMv(args.request), ZuMv(args.result)}
  { }
  ~RoleMapDeleteSaga() override;
};

constexpr ZdbSagaPhase RoleMapDeleteSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaPhase(zum.role_map, Delete, ZdbSagaBoth(deleteRoleMap)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

ZfStruct(ZumAPI, (RoleMapDeleteSaga, FB),
  (app,		(Ctor<0>),	UDT),
  (before,	(Ctor<1>),	UDT),
  (ifMatch,	(Ctor<2>),	String),
  (updated,	(Ctor<3>),	Int64),
  (request,	(Ctor<4>),	UDT));

unsigned RoleMapDeleteSaga::appError(const App &item) const
{
  return appVersionError(app, item);
}

unsigned RoleMapDeleteSaga::recordError(const RoleMap &item) const
{
  String etag{"\"v"};
  etag << item.version << '"';
  if (ifMatch != etag || item.version != before.version) return 412;
  return !before.version || before.appID != app.id || before.owner || item.owner ? 409 : 0;
}

RoleMapDeleteSaga::~RoleMapDeleteSaga() = default;

SagaRef roleMapDelete(ZuBSpan data) {
  return RoleMapDeleteSaga::load(data);
}

Zdb_::SagaDef roleMapDeleteDef() {
  return RoleMapDeleteSaga::def();
}
SagaRef roleMapDelete(RoleMapDeleteArgs args) { return new RoleMapDeleteSaga{ZuMv(args)}; }

} // namespace Zum
