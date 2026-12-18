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

#include <zof/ZuUnion.hh>
#include <zof/ZmFn.hh>
#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZePlatform.hh>
#include <zof/ZiFile.hh>
#include <zof/ZdfTypes.hh>

namespace Zdf { class Store; class DataFrame; }

namespace ZdfPq {

using ConstantNames =
  ZtArray<Zdf::FrameString, ZtArrayHeapID<"ZdfPq.ConstantNames">>;

ZtEnumNS(ZdfPqAPI, Compression, int8_t, Raw, Zstd, Snappy, Lz4);

struct LoadIssue {
  using Snapshot = ZuUnion<void, Zdf::DFWriteContext>;

  ZeException		event;
  Zdf::FrameKey		key;
  Zdf::FrameString	field;
  uint64_t		row = Zdf::MaxOffset;
  unsigned		group = unsigned(-1);
  Zi::Path		path;
  Snapshot		writer;
};

using DiagnosticFn = ZmFn<
  void(const LoadIssue &), ZmFnHeapID<"ZdfPq.DiagnosticFn">>;

struct LoadOptions {
  using Restart = ZuUnion<void, LoadIssue>;

  Zdf::FrameString	nameSpace;
  ZuSemVer		version;
  Zdf::FrameString	id;
  Zdf::FrameString	time;
  ConstantNames		constants;
  Zdf::OpenEpoch	epoch;
  DiagnosticFn		diagnostic;
  Restart		restart;
};

struct LoadReport {
  Zdf::DFIOContext	io;
  LoadIssue		issue;
  Zdf::Offset		rowsSubmitted = 0;
  Zdf::Offset		rowsCompleted = 0;
  Zdf::Offset		conversionErrors = 0;
};

using LoadFn = ZmFn<void(LoadReport), ZmFnHeapID<"ZdfPq.LoadFn">>;
using SaveFn = ZmFn<void(Zdf::DFIOContext), ZmFnHeapID<"ZdfPq.SaveFn">>;

ZdfPqAPI void load(
  Zi::Path path, Zdf::Store &store, LoadOptions options, LoadFn done);
ZdfPqAPI void save(
  Zi::Path path, Zdf::Store &store, Zdf::FrameKey key, Zdf::ExportMode::T mode,
  SaveFn done, Compression::T compression = Compression::Snappy);

#ifdef Zdf_TEST
namespace Test {
  enum { Normal, FailPublish, FailDataPage, PlainOnly };
  ZdfPqAPI void exportProbe(int);
  using ResumeFn = ZmFn<void(), ZmFnHeapID<"ZdfPq.Test.Resume">>;
  using EditFn = ZmFn<void(Zdf::DataFrame &, ResumeFn), ZmFnHeapID<"ZdfPq.Test.Edit">>;
  ZdfPqAPI void saveAcrossEdit(Zi::Path, Zdf::Store &, Zdf::FrameKey, EditFn, SaveFn);

  enum { Tuple, Direct, Bulk };
  struct Probe {
    enum { MaxSamples = 128 };
    int		mode;
    bool	follow;
    unsigned	delivered = 0;
    unsigned	copies = 0;
    unsigned	samples = 0;
    unsigned	turnCount = 0;
    uint64_t	batches[MaxSamples]{};
    uint64_t	turns[MaxSamples]{};
  };
  ZdfPqAPI void measure(Zi::Path, Zdf::Store &, LoadOptions, Probe &, LoadFn);
}
#endif

} // namespace ZdfPq

#endif /* ZdfPq_HH */
