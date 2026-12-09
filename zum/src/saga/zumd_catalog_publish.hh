//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_catalog_publish_HH
#define zumd_catalog_publish_HH

#include <zof/zumd_saga_catalog_publish.hh>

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
  template <typename T> bool valid(const T &item) const;
  template <bool Fwd, typename Table>
  void insertRows(Table *table, const BytesVec &images, CompleteFn complete);
  template <bool Fwd, typename Table>
  void change(Table *table, const BytesVec &images, CompleteFn complete);
  template <bool Fwd> struct Release {
    CatalogPublishSaga	*saga;
    uint64_t		version;

    template <typename Row>
    void operator ()(Row *row, Zdb_::SagaCompleteFn &&complete);
  };
  template <bool Fwd, bool Added, typename Table>
  void release(Table *table, const BytesVec &images, CompleteFn complete);
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void lockApp(CompleteFn complete);
  template <bool Fwd> void insertAction(CompleteFn complete);
  template <bool Fwd> void updateAction(CompleteFn complete);
  template <bool Fwd> void insertRole(CompleteFn complete);
  template <bool Fwd> void updateRole(CompleteFn complete);
  template <bool Fwd> void insertClient(CompleteFn complete);
  template <bool Fwd> void updateClient(CompleteFn complete);
  template <bool Fwd> void insertClientAccess(CompleteFn complete);
  template <bool Fwd> void updateClientAccess(CompleteFn complete);
  template <bool Fwd> void releaseAddedAction(CompleteFn complete);
  template <bool Fwd> void releaseChangedAction(CompleteFn complete);
  template <bool Fwd> void releaseAddedRole(CompleteFn complete);
  template <bool Fwd> void releaseChangedRole(CompleteFn complete);
  template <bool Fwd> void releaseAddedClient(CompleteFn complete);
  template <bool Fwd> void releaseChangedClient(CompleteFn complete);
  template <bool Fwd> void releaseAddedClientAccess(CompleteFn complete);
  template <bool Fwd> void releaseChangedClientAccess(CompleteFn complete);
  template <bool Fwd> void publishApp(CompleteFn complete);
  void finish(CompleteFn complete);

  CatalogPublishSaga() = default;
  CatalogPublishSaga(App before_, App after_, CatalogRows actions_,
      CatalogRows roles_, CatalogRows clients_, CatalogRows clientAccess_,
      IdemRequest request_);
  CatalogPublishSaga(CatalogPublishArgs args);
  static const Zdb_::SagaDef &def();
  ~CatalogPublishSaga() override;
};

} // namespace Zum

#endif /* zumd_catalog_publish_HH */
