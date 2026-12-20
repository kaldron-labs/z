//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

// Native record batches and Arrow interchange.

#ifndef ZdfArrow_HH
#define ZdfArrow_HH

#ifndef ZdfArrowLib_HH
#include <zof/ZdfArrowLib.hh>
#endif

#include <zof/ZuDecimal.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuTime.hh>
#include <zof/ZuUnion.hh>

#include <zof/ZmFn.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>

#include <zof/ZePlatform.hh>

#include <zof/ZdfTable.hh>
#include <zof/ZfStruct.hh>

#include <zof/ZiPlatform.hh>

#include <zof/ZdfTypes.hh>

class ZiMultiplex;
namespace Zcomp { struct Codec; }

namespace ZdfArrow {

template <typename T = void> using Result = ZuUnion<T, ZeException>;

namespace Heap {
  enum { Batch, Dictionary, IPC, N };
}

ZdfArrowAPI uint64_t ownedBytes(unsigned heap);

struct KeyValue {
  ZuCSpan	key;
  ZuCSpan	value;
};

struct FieldMeta {
  ZuCSpan			name;
  int				type = ZfFieldTC::StringVec;
  ZuSpan<const KeyValue>	keys;
  bool				ordered = false;
  int				indexType = -1;
};

struct Metadata {
  ZuSpan<const FieldMeta>	fields;
  ZuSpan<const KeyValue>	keys;
};

struct Probe {
  uint64_t	selections = 0;
  uint64_t	presence = 0;
  uint64_t	copied = 0;
  uint64_t	adopted = 0;
  uint64_t	dictLookups = 0;
  uint64_t	labelBytes = 0;
  uint64_t	descriptors = 0;
};

ZdfArrowAPI Probe &probe();

using BatchHeap = ZtArrayHeapID<"ZdfArrow.Batch">;

class ZdfArrowAPI Buffer {
public:
  Buffer() = default;
  explicit Buffer(ZuBSpan bytes, ZmRef<ZmPolymorph> owner = {}) :
    m_bytes{bytes}, m_owner{ZuMv(owner)} { }

  explicit Buffer(ZuSpan<uint8_t> bytes, ZmRef<ZmPolymorph> owner) :
    m_bytes{bytes}, m_owner{ZuMv(owner)}, m_writable{bytes} { }

  ZuSpan<uint8_t> writable() { return m_writable; }
  ZmRef<ZmPolymorph> owner() const { return m_owner; }
  static Buffer copy(ZuBSpan bytes);

  ZuBSpan bytes() const { return m_bytes; }
  bool borrowed() const { return !!m_bytes && !m_owner; }
  Buffer slice(uint64_t first, uint64_t count) const;

private:
  ZuBSpan		m_bytes;
  ZmRef<ZmPolymorph>	m_owner;
  ZuSpan<uint8_t>	m_writable;
};

class ZdfArrowAPI ArrayView {
friend class BatchView;

public:
  ArrayView() = default;
  ArrayView(
    int type, uint64_t rows, Buffer values, Buffer payload = {},
    ZmRef<const Zdf::VColumn> labels = {}, int indexType = -1)
  :
    m_type{type}, m_rows{rows}, m_values{ZuMv(values)}, m_payload{ZuMv(payload)},
    m_labels{ZuMv(labels)}, m_indexType{indexType} { }

  int type() const { return m_type; }
  uint64_t rows() const { return m_rows; }
  bool dictionary() const { return m_indexType >= 0; }
  ZmRef<const Zdf::VColumn> labels() const { return m_labels; }
  bool borrowed() const;
  bool null(uint64_t row) const;
  ZuBSpan bytes(uint64_t row) const;
  ZuCSpan text(uint64_t row) const;

  // Fixed values, typed codes, or signed Int32 offsets.
  ZuBSpan values() const { return m_values.bytes(); }
  ZuBSpan payload() const { return m_payload.bytes(); }
  int32_t offsetBase() const { return m_offsetBase; }
  template <typename T> ZuSpan<const T> values() const {
    if (!valueType<T>()) return {};
    auto data = values();
    return {reinterpret_cast<const T *>(data.data()), data.length()/sizeof(T)};
  }

  Result<ArrayView> slice(uint64_t first, uint64_t count) const;

private:
  template <typename T> bool valueType() const {
    using namespace ZfFieldTC;
    int type = dictionary() ? m_indexType : m_type;
    if constexpr (ZuIsSame<T, int32_t>{})
      return type == Int32Vec || type == StringVec || type == BytesVec;
    else if constexpr (ZuIsSame<T, uint8_t>{}) return type == UInt8Vec || type == BoolVec;
    else if constexpr (ZuIsSame<T, int8_t>{}) return type == Int8Vec;
    else if constexpr (ZuIsSame<T, uint16_t>{}) return type == UInt16Vec;
    else if constexpr (ZuIsSame<T, int16_t>{}) return type == Int16Vec;
    else if constexpr (ZuIsSame<T, uint32_t>{}) return type == UInt32Vec;
    else if constexpr (ZuIsSame<T, uint64_t>{}) return type == UInt64Vec;
    else if constexpr (ZuIsSame<T, int64_t>{}) return type == Int64Vec;
    else if constexpr (ZuIsSame<T, double>{}) return type == FloatVec;
    else if constexpr (ZuIsSame<T, ZuTime>{}) return type == TimeVec;
    else if constexpr (ZuIsSame<T, ZuDecimal>{}) return type == DecimalVec;
    else if constexpr (ZuIsSame<T, ZuDateTime>{}) return type == DateTimeVec;
    else return false;
  }

  template <typename Fn> void borrowedRanges(Fn fn) {
    if (m_values.borrowed()) fn(m_values);
    if (m_payload.borrowed()) fn(m_payload);
  }

  int				m_type = -1;
  int32_t			m_offsetBase = 0;
  uint64_t			m_rows = 0;
  Buffer			m_values;
  Buffer			m_payload;
  ZmRef<const Zdf::VColumn>		m_labels;
  int				m_indexType = -1;
};

using Views = ZtArray<ArrayView, BatchHeap>;

class ZdfArrowAPI BatchView {
public:
  BatchView() = default;
  BatchView(Metadata meta, ZmRef<ZmPolymorph> owner, uint64_t rows, Views columns) :
    m_meta{meta}, m_owner{ZuMv(owner)}, m_rows{rows}, m_columns{ZuMv(columns)} { }

  Metadata metadata() const { return m_meta; }
  uint64_t rows() const { return m_rows; }
  ZuSpan<const ArrayView> columns() const { return m_columns; }
  Result<BatchView> slice(uint64_t first, uint64_t count) const;
  bool borrowed() const;
  Result<BatchView> own() const;

private:
  Metadata		m_meta;
  ZmRef<ZmPolymorph>	m_owner;
  uint64_t		m_rows = 0;
  Views			m_columns;
};

using BatchFn = ZmFn<void(ZmRef<Zdf::Table>), ZmFnHeapID<"ZdfArrow.BatchFn">>;
using ViewFn = ZmFn<void(const BatchView &), ZmFnHeapID<"ZdfArrow.ViewFn">>;
using SchemaFn = ZmFn<void(Metadata), ZmFnHeapID<"ZdfArrow.SchemaFn">>;
using DoneFn = ZmFn<void(Result<>), ZmFnHeapID<"ZdfArrow.DoneFn">>;
using OutputFn = ZmFn<void(Buffer, DoneFn), ZmFnHeapID<"ZdfArrow.OutputFn">>;

// The Tx sink completes asynchronously on Tx, after releasing or retiring its output.
// The returned sink posts completion back to the submitting worker.
ZdfArrowAPI OutputFn txOutput(ZiMultiplex &mx, unsigned worker, OutputFn tx);

namespace Compression {
  enum { Plain = -1, Lz4, Zstd };
}

class Codecs;

class ZdfArrowAPI CodecWorker : public ZmHeap<CodecWorker>, public ZmObject {
friend inline ZuStringT<"ZdfArrow.IPC"> ZmHeapID(CodecWorker *);
friend Codecs;

public:
  CodecWorker(Zi::Path lz4, Zi::Path zstd);
  ~CodecWorker();

private:
  Result<Zcomp::Codec *> get(int codec);

  Zi::Path		m_lz4;
  Zi::Path		m_zstd;
  ZmRef<ZmPolymorph>	m_instances[2];
};

struct Options {
  Zi::Path		lz4;
  Zi::Path		zstd;
  ZmRef<CodecWorker>	worker; // Share on the same worker shard.
  uint64_t		bufferLimit = INT32_MAX;
};

class ZdfArrowAPI StreamReader {
public:
  StreamReader(SchemaFn schema, BatchFn batch, DoneFn done, Options options = {});
  StreamReader(SchemaFn schema, ViewFn view, DoneFn done, Options options = {});
  ~StreamReader();
  StreamReader(const StreamReader &) = delete;
  StreamReader &operator =(const StreamReader &) = delete;
  const Zdf::TblIOContext &context() const;

  // A supplied owner keeps the input alive until its last callback or discard.
  // A borrowed incomplete range is copied before returning.
  Result<> feed(Buffer bytes);
  // Call on Rx. Retirement runs on Rx after the worker drops the input.
  void feed(ZiMultiplex &mx, unsigned worker, Buffer bytes, DoneFn retire);
  Result<> finish();
  void cancel();
  // Call on Rx after stopping ingress. Completion runs on Rx after worker retirement.
  void cancel(ZiMultiplex &mx, unsigned worker, DoneFn stopped);

private:
  class Impl;
  ZmRef<Impl>	m_impl;
};

namespace Detail { class Writer; }

class ZdfArrowAPI StreamWriter {
public:
  StreamWriter(OutputFn output, Options options = {});
  ~StreamWriter();
  StreamWriter(const StreamWriter &) = delete;
  StreamWriter &operator =(const StreamWriter &) = delete;
  const Zdf::TblIOContext &context() const;

  // One operation at a time. The transport settles each output exactly once.
  Result<> open(const Zdf::Table &layout, Metadata metadata, int compression, DoneFn done);
  Result<> write(ZmRef<const Zdf::Table> batch, DoneFn done,
    ZuSpan<const unsigned> resetDictionaries = {});
  Result<> finish(DoneFn done);
  void cancel();

private:
  ZmRef<Detail::Writer>	m_impl;
};

class ZdfArrowAPI FileReader {
public:
  explicit FileReader(Options options = {});
  ~FileReader();
  FileReader(const FileReader &) = delete;
  FileReader &operator =(const FileReader &) = delete;

  Result<> open(Buffer file);
  Result<> open(const Zi::Path &path, uint64_t length);
  Metadata metadata() const;
  uint64_t batches() const;
  const Zdf::TblIOContext &context() const;
  Result<> read(uint64_t index, BatchFn batch);
  Result<> read(uint64_t index, ViewFn view);
  void close();

private:
  class Impl;
  ZmRef<Impl>	m_impl;
};

class ZdfArrowAPI FileWriter {
public:
  FileWriter(OutputFn output, Options options = {});
  ~FileWriter();
  FileWriter(const FileWriter &) = delete;
  FileWriter &operator =(const FileWriter &) = delete;
  const Zdf::TblIOContext &context() const;

  Result<> open(const Zdf::Table &layout, Metadata metadata, int compression, DoneFn done);
  Result<> write(ZmRef<const Zdf::Table> batch, DoneFn done,
    ZuSpan<const unsigned> resetDictionaries = {});
  Result<> finish(DoneFn done);
  void cancel();

private:
  ZmRef<Detail::Writer>	m_impl;
};

ZdfArrowAPI uint64_t mappedBytes();

} // ZdfArrow

#endif /* ZdfArrow_HH */
