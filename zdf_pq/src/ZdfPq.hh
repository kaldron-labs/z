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

namespace Zdf { class Store; }

namespace ZdfPq {

struct LoadIssue {
  ZeException		event;
  Zdf::FrameKey		key;
  Zdf::FrameString	field;
  uint64_t		row = Zdf::MaxOffset;
  unsigned		group = unsigned(-1);
};

using DiagnosticFn = ZmFn<void(const LoadIssue &)>;
using ConstantNames =
  ZtArray<Zdf::FrameString, ZtArrayHeapID<"ZdfPq.ConstantNames">>;

struct LoadOptions {
  Zdf::FrameString	nameSpace;
  ZuSemVer		version;
  Zdf::FrameString	id;
  Zdf::FrameString	time;
  ConstantNames		constants;
  Zdf::OpenEpoch	epoch;
  DiagnosticFn		diagnostic;
};

struct LoadReport {
  LoadIssue		issue;
  Zdf::Offset		rowsSubmitted = 0;
  Zdf::Offset		rowsCompleted = 0;
  Zdf::Offset		conversionErrors = 0;
};

using LoadFn = ZmFn<void(LoadReport)>;

ZtEnumNS(ZdfPqAPI, Compression, int8_t, Raw, Zstd, Snappy, Lz4);

using SaveResult = ZuUnion<Zdf::Offset, ZeException>;
using SaveFn = ZmFn<void(SaveResult)>;

// Row diagnostics and completion may run on a frame shard. Completion
// reports local save acceptance after outstanding writers have drained.
ZdfPqAPI void load(Zi::Path path, Zdf::Store &store, LoadOptions options, LoadFn done);

// One codec applies to every column and row group, defaulting to Snappy.
// Completion runs once with the published row count or an error. An invalid
// codec posts a SaveResult error to the frame shard without opening the file.
ZdfPqAPI void save(
  Zi::Path path, Zdf::Store &store, Zdf::FrameKey key,
  SaveFn done, Compression::T compression = Compression::Snappy);

} // namespace ZdfPq

#endif /* ZdfPq_HH */
