//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_key_add_HH
#define zumd_key_add_HH

#include <zof/zumd_saga_key_add.hh>

namespace Zum {

struct KeyAddSaga : public ZmHeap<KeyAddSaga>,
    public ZdbSaga<KeyAddSaga, DB> {
friend inline ZuStringT<"Zum.KeyAddSaga"> ZmHeapID(KeyAddSaga *);
friend Zfb::AsTable<"Zum.fbs.KeyAdd"> ZfbFmt(KeyAddSaga *);

  using Base = ZdbSaga<KeyAddSaga, DB>;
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
  using Type = ZuStringT<"keyAdd.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<SignKey>>;

  SignKey	before;
  SignKey	values;
  int64_t	updated = 0;
  IdemRequest	request;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI unsigned validate() const;
  ZumAPI SignKey result() const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void insertSignKey(CompleteFn complete);
  void finish(CompleteFn complete);

  KeyAddSaga() = default;
  KeyAddSaga(SignKey before_, SignKey values_, int64_t updated_, IdemRequest request_);
  KeyAddSaga(KeyAddArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~KeyAddSaga() override;
};

} // namespace Zum

#endif /* zumd_key_add_HH */
