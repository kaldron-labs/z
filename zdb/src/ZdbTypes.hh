//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z Database vocabulary types

#ifndef ZdbTypes_HH
#define ZdbTypes_HH

#ifndef ZdbLib_HH
#include <zof/ZdbLib.hh>
#endif

#include <zof/ZuInt.hh>
#include <zof/ZuCmp.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZtString.hh>

namespace Zdb_ {

// Owned binary reflection schema; views borrow this storage until store close.
ZuDerive(SchemaBuf, (ZtArray<uint8_t, ZtArrayHeapID<"Zdb.Schema">>));

// shard
using Shard = uint8_t;

// various upper limits
constexpr unsigned maxFields() { return 0x3fff; }
constexpr unsigned maxKeys() { return 0x7f; }
using KeyID = int8_t;

// Note: at 100K TPS sustained it takes 262,000 years to exhaust a 64bit UN

// update number - secondary key used for replication/recovery
using UN = uint64_t;
constexpr UN maxUN() { return ZuCmp<UN>::maximum(); }
constexpr UN nullUN() { return ZuCmp<UN>::null(); }

// database sequence number
using SN = uint128_t;
constexpr SN maxSN() { return ZuCmp<SN>::maximum(); }
constexpr SN nullSN() { return ZuCmp<SN>::null(); }

// record version number - negative indicates a deleted record
using VN = int64_t;

// identifier used for tables, columns, etc.
// - Postgres requires this to be null-terminated
constexpr unsigned IDSize = 64;		  // aligns with Postgres
constexpr unsigned IDSize_ = IDSize - 16; // Zdb requires 16 bytes of suffix
ZuDerive(IDString,
  (ZtString<ZtStringBuiltin<IDSize, ZtStringHeapID<"Zdb.ID">>>));

ZtEnumNS(ZdbAPI, RowState, int8_t,
  Undefined,
  Insert,
  Update,
  Committed,
  Delete,
  Deleted,
  Aborted);

ZtEnumNS(ZdbAPI, OpResult, int8_t,
  Invalid,
  Executed,
  Skipped,
  NotReady,
  Missing);

ZuDerive(String, (ZtString<ZtStringHeapID<"Zdb.String">>));
ZuDerive(Threads, (ZtArray<String, ZtArrayHeapID<"Zdb.Threads">>));
ZuDerive(SIDs, (ZtArray<unsigned, ZtArrayHeapID<"Zdb.SIDs">>));

} // Zdb_

using ZdbShard = Zdb_::Shard;

using ZdbUN = Zdb_::UN;
#define ZdbNullUN Zdb_::nullUN
#define ZdbMaxUN Zdb_::maxUN
using ZdbSN = Zdb_::SN;
using ZdbVN = Zdb_::VN;
#define ZdbNullSN Zdb_::nullSN
#define ZdbMaxSN Zdb_::maxSN

namespace ZdbRowState = Zdb_::RowState;
namespace ZdbOpResult = Zdb_::OpResult;

#endif /* ZdbTypes_HH */
