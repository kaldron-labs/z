//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_admin_access_put_HH
#define zumd_admin_access_put_HH

#include <zof/zumd_saga_admin_access.hh>

namespace Zum {

struct AdminAccessPutSaga : public ZmHeap<AdminAccessPutSaga>,
    public ZdbSaga<AdminAccessPutSaga, DB> {
friend inline ZuStringT<"Zum.AdminAccessPutSaga"> ZmHeapID(AdminAccessPutSaga *);
friend Zfb::AsTable<"Zum.fbs.AdminAccessPut"> ZfbFmt(AdminAccessPutSaga *);

  using Base = ZdbSaga<AdminAccessPutSaga, DB>;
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
  using Type = ZuStringT<"adminAccessPut.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<AdminAccess>>;

  App		app;
  AdminAccess	before;
  AdminAccess	values;
  String	ifMatch;
  String	ifNoneMatch;
  int64_t	updated = 0;
  IdemRequest	request;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI unsigned appError(const App &) const;
  ZumAPI unsigned recordError(const AdminAccess &) const;
  ZumAPI void validate(Zdb_::SagaCompleteFn);
  ZumAPI AdminAccess result() const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void lockApp(CompleteFn complete);
  template <bool Fwd> void insertAdminAccess(CompleteFn complete);
  template <bool Fwd> void updateAdminAccess(CompleteFn complete);
  template <bool Fwd> void releaseAdminAccess(CompleteFn complete);
  template <bool Fwd> void publishApp(CompleteFn complete);
  void finish(CompleteFn complete);

  AdminAccessPutSaga() = default;
  AdminAccessPutSaga(
    App app_, AdminAccess before_, AdminAccess values_, String ifMatch_,
    String ifNoneMatch_, int64_t updated_, IdemRequest request_);
  AdminAccessPutSaga(AdminAccessPutArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~AdminAccessPutSaga() override;
};

} // namespace Zum

#endif /* zumd_admin_access_put_HH */
