//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_key_retire_HH
#define zumd_key_retire_HH

#include <zof/zumd_saga_key_retire.hh>

namespace Zum {

struct KeyRetireSaga : public ZmHeap<KeyRetireSaga>,
    public ZdbSaga<KeyRetireSaga, DB> {
friend inline ZuStringT<"Zum.KeyRetireSaga"> ZmHeapID(KeyRetireSaga *);
friend Zfb::AsTable<"Zum.fbs.KeyRetire"> ZfbFmt(KeyRetireSaga *);

  using Base = ZdbSaga<KeyRetireSaga, DB>;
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
  using Type = ZuStringT<"keyRetire.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<SignKey>>;

  SignKey	before;
  String	ifMatch;
  int64_t	retireAfter = 0;
  int64_t	updated = 0;
  IdemRequest	request;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI unsigned recordError(const SignKey &) const;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void updateSignKey(CompleteFn complete);
  void finish(CompleteFn complete);

  KeyRetireSaga() = default;
  KeyRetireSaga(
    SignKey before_, String ifMatch_, int64_t retireAfter_, int64_t updated_,
    IdemRequest request_);
  KeyRetireSaga(KeyRetireArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~KeyRetireSaga() override;
};

} // namespace Zum

#endif /* zumd_key_retire_HH */
