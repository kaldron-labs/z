//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_saga_catalog_publish.hh>
#include <zof/zumd_provider_db.hh>
#include <zof/zumd_request_db.hh>

namespace Zum {

struct CatalogPublishSaga : public ZmHeap<CatalogPublishSaga>,
    public ZdbSaga<CatalogPublishSaga, DB> {
friend inline ZuStringT<"Zum.CatalogPublishSaga"> ZmHeapID(CatalogPublishSaga *);
friend Zfb::AsTable<"Zum.fbs.CatalogPublish"> ZfbFmt(CatalogPublishSaga *);

  using Base = ZdbSaga<CatalogPublishSaga, DB>;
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
  using Type = ZuStringT<"catalogPublish.v3">;
  static const ZdbSagaPhase	phases[];

  App		before;
  App		after;
  CatalogRows	actions;
  CatalogRows	roles;
  CatalogRows	clients;
  CatalogRows	clientAccess;
  IdemRequest	request;

  template <typename T> bool valid(const T &item) const {
    if constexpr (ZuIsSame<T, Client>{})
      return item.appID == before.id && !item.owner && item.version &&
        item.state != State::Pending;
    else if constexpr (ZuIsSame<T, ClientAccess>{})
      return item.appID == before.id && !item.owner && item.version &&
        item.state != State::Pending;
    else
      return item.appID == before.id && !item.owner &&
        item.origin == Origin::Standard && item.version;
  }

  template <bool Fwd, typename Table>
  void insertRows(Table *table, const BytesVec &images, CompleteFn complete)
  {
    using T = Table::T;
    auto image = &images[iteration()];
    table->run(0, [this, table, image, complete = ZuMv(complete)]() mutable {
      T item;
      if (!SagaImage::load(*image, item) || !valid(item) || item.version != 1) {
	complete(false); return;
      }
      if constexpr (Fwd) {
	auto apply = [this, table, complete = ZuMv(complete)](T item, bool ok) mutable {
	  if (!ok) { complete(false); return; }
	  ZdbRowRef<T> row = new ZdbRow<T>{table, ZdbShard{0}};
	  this->insert(
	    table, ZuMv(row), ZuMv(complete),
	    [this, item = ZuMv(item)](ZdbRow<T> *row, CompleteFn &&complete) mutable {
	      new (row->ptr()) T{ZuMv(item)};
	      row->data().owner = id();
	      complete(row->commit());
	    });
	};
	if constexpr (ZuIsSame<T, Role>{}) {
	  auto roleID = item.id;
	  auto key = ZuStructKeyT<Role, 1>{ZuStructKey<1>(item)};
	  table->template find<1>(0, ZuMv(key),
	    [roleID, item = ZuMv(item), apply = ZuMv(apply)](
		ZdbRowRef<Role> row) mutable {
	      // A later release can have cleared the owner before this
	      // insertion is replayed.  Let the saga's intended UN decide
	      // whether the insertion already committed.
	      bool ok = !row || row->data().id == roleID;
	      apply(ZuMv(item), ok);
	    });
	} else apply(ZuMv(item), true);
      } else {
	ZuStructKeyT<T, 0> key{ZuStructKey<0>(item)};
	this->template findDel<0>(table, 0, ZuMv(key), ZuMv(complete),
	  [this](ZdbRow<T> *row, CompleteFn &&complete) mutable {
	    if (!row) { complete(true); return; }
	    if (row->data().owner != id() || row->data().version != 1) {
	      complete(false); return;
	    }
	    complete(row->commit());
	  });
      }
    });
  }

  template <bool Fwd, typename Table>
  void change(Table *table, const BytesVec &images, CompleteFn complete)
  {
    using T = Table::T;
    auto image = &images[iteration()];
    table->run(0, [this, table, image, complete = ZuMv(complete)]() mutable {
      CatalogEdit edit;
      T old, next;
      if (!SagaImage::load(*image, edit) ||
	  !SagaImage::load(edit.before, old) || !SagaImage::load(edit.after, next) ||
	  !valid(old) || !valid(next) || old.version == UINT64_MAX ||
	  next.version != old.version + 1 ||
	  ZuStructKey<0>(old) != ZuStructKey<0>(next) ||
	  ZuStructKey<1>(old) != ZuStructKey<1>(next)) {
	complete(false); return;
      }
      ZuStructKeyT<T, 0> key{ZuStructKey<0>(old)};
      this->template findUpd<0>(table, 0, ZuMv(key), ZuMv(complete),
	[this, old = ZuMv(old), next = ZuMv(next)](
	    ZdbRow<T> *row, CompleteFn &&complete) mutable {
	  if (!row) { complete(!Fwd); return; }
	  auto &item = row->data();
	  if (item.owner != (Fwd ? uint128_t{0} : id()) ||
	      item.version != (Fwd ? old.version : next.version)) {
	    complete(false); return;
	  }
	  item = Fwd ? ZuMv(next) : ZuMv(old);
	  item.owner = Fwd ? id() : uint128_t{0};
	  complete(row->commit());
	});
    });
  }

  template <bool Fwd> struct Release {
    CatalogPublishSaga	*saga;
    uint64_t		version;

    template <typename Row>
    void operator ()(Row *row, Zdb_::SagaCompleteFn &&complete) {
      if (!row) { complete(!Fwd); return; }
      if (row->data().owner != (Fwd ? saga->id() : uint128_t{0}) ||
	  row->data().version != version) {
	complete(false); return;
      }
      row->data().owner = Fwd ? uint128_t{0} : saga->id();
      complete(row->commit());
    }
  };

  template <bool Fwd, bool Added, typename Table>
  void release(Table *table, const BytesVec &images, CompleteFn complete)
  {
    using T = Table::T;
    auto image = &images[iteration()];
    table->run(0, [this, table, image, complete = ZuMv(complete)]() mutable {
      T next;
      bool loaded;
      if constexpr (Added) loaded = SagaImage::load(*image, next);
      else {
	CatalogEdit edit;
	loaded = SagaImage::load(*image, edit) && SagaImage::load(edit.after, next);
      }
      if (!loaded || !valid(next)) { complete(false); return; }
      ZuStructKeyT<T, 0> key{ZuStructKey<0>(next)};
      this->template findUpd<0>(table, 0, ZuMv(key), ZuMv(complete),
	Release<Fwd>{this, next.version});
    });
  }

  template <bool Fwd> void openRequest(CompleteFn complete) {
    requestInsert<Fwd>(this, db()->requests, request, ZuMv(complete));
  }

  template <bool Fwd> void lockApp(CompleteFn complete) {
    if (before.version == after.version) {
      skip(ZuMv(complete)); return;
    }
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      this->template findUpd<0>(db()->apps, 0, ZuFwdTuple(before.id), ZuMv(complete),
	[this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	  if (!row) { complete(!Fwd); return; }
	  auto &app = row->data();
	  if (!before.id || before.owner || after.owner || before.id != after.id ||
	      before.state != State::Active || before.version == UINT64_MAX ||
	      before.authVersion == UINT64_MAX || after.version != before.version + 1 ||
	      after.authVersion != before.authVersion + 1 ||
	      after.catalogRevision < before.catalogRevision ||
	      after.nextActionID < before.nextActionID ||
	      app.owner != (Fwd ? uint128_t{0} : id()) ||
	      app.version != before.version || app.authVersion != before.authVersion) {
	    complete(false); return;
	  }
	  app.owner = Fwd ? id() : uint128_t{0};
	  complete(row->commit());
	});
    });
  }

  template <bool Fwd> void insertAction(CompleteFn complete) {
    insertRows<Fwd>(db()->actions, actions.added, ZuMv(complete));
  }
  template <bool Fwd> void updateAction(CompleteFn complete) {
    change<Fwd>(db()->actions, actions.changed, ZuMv(complete));
  }
  template <bool Fwd> void insertRole(CompleteFn complete) {
    insertRows<Fwd>(db()->roles, roles.added, ZuMv(complete));
  }
  template <bool Fwd> void updateRole(CompleteFn complete) {
    change<Fwd>(db()->roles, roles.changed, ZuMv(complete));
  }
  template <bool Fwd> void insertClient(CompleteFn complete) {
    insertRows<Fwd>(db()->clients, clients.added, ZuMv(complete));
  }
  template <bool Fwd> void updateClient(CompleteFn complete) {
    change<Fwd>(db()->clients, clients.changed, ZuMv(complete));
  }
  template <bool Fwd> void insertClientAccess(CompleteFn complete) {
    insertRows<Fwd>(db()->clientAccess, clientAccess.added, ZuMv(complete));
  }
  template <bool Fwd> void updateClientAccess(CompleteFn complete) {
    change<Fwd>(db()->clientAccess, clientAccess.changed, ZuMv(complete));
  }
  template <bool Fwd> void releaseAddedAction(CompleteFn complete) {
    release<Fwd, true>(db()->actions, actions.added, ZuMv(complete));
  }
  template <bool Fwd> void releaseChangedAction(CompleteFn complete) {
    release<Fwd, false>(db()->actions, actions.changed, ZuMv(complete));
  }
  template <bool Fwd> void releaseAddedRole(CompleteFn complete) {
    release<Fwd, true>(db()->roles, roles.added, ZuMv(complete));
  }
  template <bool Fwd> void releaseChangedRole(CompleteFn complete) {
    release<Fwd, false>(db()->roles, roles.changed, ZuMv(complete));
  }
  template <bool Fwd> void releaseAddedClient(CompleteFn complete) {
    release<Fwd, true>(db()->clients, clients.added, ZuMv(complete));
  }
  template <bool Fwd> void releaseChangedClient(CompleteFn complete) {
    release<Fwd, false>(db()->clients, clients.changed, ZuMv(complete));
  }
  template <bool Fwd> void releaseAddedClientAccess(CompleteFn complete) {
    release<Fwd, true>(db()->clientAccess, clientAccess.added, ZuMv(complete));
  }
  template <bool Fwd> void releaseChangedClientAccess(CompleteFn complete) {
    release<Fwd, false>(db()->clientAccess, clientAccess.changed, ZuMv(complete));
  }
  template <bool Fwd> void publishApp(CompleteFn complete) {
    if (before.version == after.version) {
      skip(ZuMv(complete)); return;
    }
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      this->template findUpd<0>(db()->apps, 0, ZuFwdTuple(before.id), ZuMv(complete),
	[this](ZdbRow<App> *row, CompleteFn &&complete) mutable {
	  if (!row) { complete(!Fwd); return; }
	  auto &app = row->data();
	  const auto &expected = Fwd ? before : after;
	  if (app.owner != (Fwd ? id() : uint128_t{0}) ||
	      app.version != expected.version ||
	      app.authVersion != expected.authVersion) { complete(!Fwd); return; }
	  app = Fwd ? after : before;
	  if constexpr (!Fwd) app.owner = id();
	  complete(row->commit());
	});
    });
  }
  void finish(CompleteFn complete) {
    StringVec ids;
    ids.push(String{} << before.id);
    requestComplete(this, db()->requests, request, ZuMv(ids),
      before.version == after.version ? request.created : after.updated,
      ZuMv(complete));
  }

  CatalogPublishSaga() = default;
  CatalogPublishSaga(App before_, App after_, CatalogRows actions_,
      CatalogRows roles_, CatalogRows clients_, CatalogRows clientAccess_,
      IdemRequest request_) : before{ZuMv(before_)}, after{ZuMv(after_)},
    actions{ZuMv(actions_)}, roles{ZuMv(roles_)}, clients{ZuMv(clients_)},
    clientAccess{ZuMv(clientAccess_)}, request{ZuMv(request_)} { }
  CatalogPublishSaga(CatalogPublishArgs args) :
    CatalogPublishSaga{ZuMv(args.before), ZuMv(args.after),
      ZuMv(args.actions), ZuMv(args.roles), ZuMv(args.clients),
      ZuMv(args.clientAccess), ZuMv(args.request)} { }
  ~CatalogPublishSaga() override;
};

constexpr ZdbSagaPhase CatalogPublishSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(lockApp)),
  ZdbSagaRepeatPhase(zum.action, Insert, saga.actions.added.length(), ZdbSagaBoth(insertAction)),
  ZdbSagaRepeatPhase(zum.action, Update, saga.actions.changed.length(),
    ZdbSagaBoth(updateAction)),
  ZdbSagaRepeatPhase(zum.role, Insert, saga.roles.added.length(), ZdbSagaBoth(insertRole)),
  ZdbSagaRepeatPhase(zum.role, Update, saga.roles.changed.length(), ZdbSagaBoth(updateRole)),
  ZdbSagaRepeatPhase(zum.client, Insert, saga.clients.added.length(), ZdbSagaBoth(insertClient)),
  ZdbSagaRepeatPhase(zum.client, Update, saga.clients.changed.length(),
    ZdbSagaBoth(updateClient)),
  ZdbSagaRepeatPhase(zum.client_access, Insert, saga.clientAccess.added.length(),
    ZdbSagaBoth(insertClientAccess)),
  ZdbSagaRepeatPhase(zum.client_access, Update, saga.clientAccess.changed.length(),
    ZdbSagaBoth(updateClientAccess)),
  ZdbSagaRepeatPhase(zum.action, Update, saga.actions.added.length(),
    ZdbSagaBoth(releaseAddedAction)),
  ZdbSagaRepeatPhase(zum.action, Update, saga.actions.changed.length(),
    ZdbSagaBoth(releaseChangedAction)),
  ZdbSagaRepeatPhase(zum.role, Update, saga.roles.added.length(), ZdbSagaBoth(releaseAddedRole)),
  ZdbSagaRepeatPhase(zum.role, Update, saga.roles.changed.length(),
    ZdbSagaBoth(releaseChangedRole)),
  ZdbSagaRepeatPhase(zum.client, Update, saga.clients.added.length(),
    ZdbSagaBoth(releaseAddedClient)),
  ZdbSagaRepeatPhase(zum.client, Update, saga.clients.changed.length(),
    ZdbSagaBoth(releaseChangedClient)),
  ZdbSagaRepeatPhase(zum.client_access, Update, saga.clientAccess.added.length(),
    ZdbSagaBoth(releaseAddedClientAccess)),
  ZdbSagaRepeatPhase(zum.client_access, Update, saga.clientAccess.changed.length(),
    ZdbSagaBoth(releaseChangedClientAccess)),
  ZdbSagaPhase(zum.app, Update, ZdbSagaBoth(publishApp)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

ZfStruct(, (CatalogPublishSaga, FB),
  (before,		(Ctor<0>),	UDT),
  (after,		(Ctor<1>),	UDT),
  (actions,		(Ctor<2>),	UDT),
  (roles,		(Ctor<3>),	UDT),
  (clients,		(Ctor<4>),	UDT),
  (clientAccess,	(Ctor<5>),	UDT),
  (request,		(Ctor<6>),	UDT));

CatalogPublishSaga::~CatalogPublishSaga() = default;

SagaRef catalogPublish(ZuBSpan data) {
  return CatalogPublishSaga::load(data);
}

Zdb_::SagaDef catalogPublishDef() {
  return CatalogPublishSaga::def();
}
SagaRef catalogPublish(CatalogPublishArgs args) {
  return new CatalogPublishSaga{ZuMv(args)};
}

} // namespace Zum
