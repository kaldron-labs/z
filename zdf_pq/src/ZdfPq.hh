//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Load Parquet observations into Zdf and save frames by key.

#ifndef ZdfPq_HH
#define ZdfPq_HH

#ifndef ZdfPqLib_HH
#include <zof/ZdfPqLib.hh>
#endif

#include <zof/ZuSpan.hh>
#include <zof/ZmFn.hh>
#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZePlatform.hh>
#include <zof/ZiFile.hh>
#include <zof/ZdfTypes.hh>
#include <zof/ZdfDBTable.hh>

namespace ZdfPq {

using ConstantNames =
  ZtArray<Zdf::TableString, ZtArrayHeapID<"ZdfPq.ConstantNames">>;

ZtEnumNS(ZdfPqAPI, Compression, int8_t, Raw, Zstd, Snappy, Lz4);

struct LoadIssue {
  ZeException		event;
  Zdf::TableKey		key;
  Zdf::TableString	field;
  uint64_t		row = Zdf::MaxOffset;
  unsigned		group = unsigned(-1);
  Zi::Path		path;
  Zdf::BlkOffset	block = Zdf::MaxOffset;
};

using DiagnosticFn = ZmFn<
  void(const LoadIssue &), ZmFnHeapID<"ZdfPq.DiagnosticFn">>;

struct LoadPosition {
  Zdf::TableKey	key;
  Zdf::Offset	at;
};

using LoadPositions = ZtArray<LoadPosition, ZtArrayHeapID<"ZdfPq.LoadPositions">>;
using ConvModes = ZtArray<Zdf::ConvMode::T, ZtArrayHeapID<"ZdfPq.ConvModes">>;

struct LoadOptions {
  Zdf::TableString	nameSpace;
  ZuSemVer		version;
  Zdf::TableString	id;
  Zdf::TableString	time;
  ConstantNames		constants;
  Zdf::OpenEpoch	epoch;
  DiagnosticFn		diagnostic;
  LoadPositions		positions;
  ConvModes		modes;
};

struct LoadReport {
  Zdf::TblIOContext	io;
  LoadIssue		issue;
  Zdf::Offset		rowsSubmitted = 0;
  Zdf::Offset		rowsCompleted = 0;
  Zdf::Offset		conversionErrors = 0;
};

using LoadFn = ZmFn<void(LoadReport), ZmFnHeapID<"ZdfPq.LoadFn">>;
using SaveFn = ZmFn<void(Zdf::TblIOContext), ZmFnHeapID<"ZdfPq.SaveFn">>;

// Resolve an open table on its owning shard. A null schema requests lookup.
using ResolveFn = ZmFn<void(
  Zdf::TableKey, ZuSemVer, ZfVSchema *, Zdf::OpenEpoch, const void *,
  ZdfDB::OpenTblFn), ZmFnHeapID<"ZdfPq.ResolveFn">>;

ZdfPqAPI void load(
  Zi::Path path, Zi::Path codecDir, ResolveFn resolve, LoadOptions options, LoadFn done);
ZdfPqAPI void save(
  Zi::Path path, Zi::Path codecDir, ZmRef<ZdfDB::Table> table, ConvModes modes,
  SaveFn done, Compression::T compression = Compression::Snappy);

#ifdef Zdf_TEST
namespace Test {
  enum { Normal, FailDataPage, PlainOnly };
  ZdfPqAPI void exportProbe(int);
  struct WriteCounts {
    unsigned	bindings = 0;
    unsigned	ranges = 0;
    unsigned	width8 = 0;
    unsigned	width9 = 0;
  };
  ZdfPqAPI WriteCounts exportCounts();
  using ResumeFn = ZmFn<void(), ZmFnHeapID<"ZdfPq.Test.Resume">>;
  using EditFn = ZmFn<void(ZdfDB::Table &, ResumeFn), ZmFnHeapID<"ZdfPq.Test.Edit">>;
  ZdfPqAPI void saveAcrossEdit(Zi::Path, Zi::Path, ZmRef<ZdfDB::Table>, EditFn, SaveFn);

  enum { Row, Direct, Bulk };
  using BindFn = ZmFn<void(const ZdfDB::Table &, ZuSpan<const Zdf::WriteColumn>),
    ZmFnHeapID<"ZdfPq.Test.Bind">>;
  struct Probe {
    enum { MaxSamples = 128 };
    int		mode;
    bool	follow;
    unsigned	positions = 0;
    unsigned	lookups = 0;
    unsigned	defaults = 0;
    unsigned	delivered = 0;
    unsigned	copies = 0;
    unsigned	samples = 0;
    unsigned	turnCount = 0;
    uint64_t	batches[MaxSamples]{};
    uint64_t	turns[MaxSamples]{};
    BindFn	bind;
  };
  ZdfPqAPI void measure(Zi::Path, Zi::Path, ResolveFn, LoadOptions, Probe &, LoadFn);
}
#endif

} // namespace ZdfPq

#endif /* ZdfPq_HH */
