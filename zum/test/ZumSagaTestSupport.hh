//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZumSagaTestSupport_HH
#define ZumSagaTestSupport_HH

#include <zof/ZuTestUtil.hh>
#include <zof/zumd_saga.hh>

using namespace ZuTestUtil;

static void roundTrip_(const Zdb_::SagaDef &def,
    Zum::SagaRef saga)
{
  ZuTestScopeRT(roundTrip);
  ZuCheckRT(bool(saga));
  ZuCheckRT(saga->type() == def.type);
  ZuCheckRT(saga->definition().phases.length() == def.phases.length());
  Zdb_::SagaPayload payload;
  ZuCheckRT(saga->save(payload) == Zfb::Error::OK);
  auto loaded = def.load(payload);
  ZuCheckRT(bool(loaded));
  ZuCheckRT(loaded->type() == saga->type());
  ZuCheckRT(loaded->definition().phases.length() == saga->definition().phases.length());
  auto pos = saga->position(), restored = loaded->position();
  ZuCheckRT(restored.size() == pos.size());
  for (unsigned step = 0; step < pos.size(); ++step) {
    auto phase = pos.seek(step), restoredPhase = restored.seek(step);
    ZuCheckRT(phase && restoredPhase && phase->table == restoredPhase->table &&
      phase->op == restoredPhase->op && pos.iteration() == restored.iteration());
  }
  Zdb_::SagaPayload again;
  ZuCheckRT(loaded->save(again) == Zfb::Error::OK);
  ZuCheckRT((ZuBSpan{payload} ==
    ZuBSpan{again}));
}

static void distinct_(const Zdb_::SagaDef &def,
    Zum::SagaRef populated, Zum::SagaRef empty)
{
  ZuTestScope(distinct);
  ZuTestCall(roundTrip_, def, populated);
  Zdb_::SagaPayload first, second;
  ZuCheck(populated->save(first) == Zfb::Error::OK);
  ZuCheck(empty->save(second) == Zfb::Error::OK);
  ZuCheck((ZuBSpan{first} !=
    ZuBSpan{second}));
}

static void phase_(const Zdb_::SagaDef &def,
    unsigned index, ZuCSpan table, ZdbSagaOp::T op)
{
  ZuTestScope(phase);
  Zdb_::SagaTypePhase row;
  ZuCheck(index < def.phases.length() && def.phaseDef(index, row));
  ZuCheck(row.table == table && row.op == op);
}

#define roundTrip(...) ZuTestCall(roundTrip_, __VA_ARGS__)
#define distinct(...) ZuTestCall(distinct_, __VA_ARGS__)
#define phase(...) ZuTestCall(phase_, __VA_ARGS__)

#endif /* ZumSagaTestSupport_HH */
