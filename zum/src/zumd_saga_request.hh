//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_saga_request_HH
#define zumd_saga_request_HH

#include <zof/zumd_saga.hh>
#include <zof/ZumTypes.hh>

namespace Zum {

struct IdemRequest;

// The completion keeps the saga and its request member alive across shard calls.
template <bool Fwd>
void requestInsert(
  ZdbAnySaga *saga,
  const IdemRequest &request, Zdb_::SagaCompleteFn complete);
void requestComplete(
  ZdbAnySaga *saga, const IdemRequest &request,
  StringVec ids, int64_t updated, Zdb_::SagaCompleteFn complete);

} // namespace Zum

#endif /* zumd_saga_request_HH */
