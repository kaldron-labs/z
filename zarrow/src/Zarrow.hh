//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

// Native record batches and Arrow interchange.

#ifndef Zarrow_HH
#define Zarrow_HH

#ifndef ZarrowLib_HH
#include <zof/ZarrowLib.hh>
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

#include <zof/ZfStruct.hh>

#include <zof/ZiPlatform.hh>

class ZiMultiplex;
namespace Zcomp { struct Codec; }

namespace Zarrow {

template <typename T = void> using Result = ZuUnion<T, ZeException>;

namespace Heap {
  enum { Batch, Dictionary, IPC, N };
}

ZarrowAPI uint64_t ownedBytes(unsigned heap);

struct KeyValue {
  ZuCSpan	key;
  ZuCSpan	value;
};

struct Field {
  ZuCSpan			name;
  int				type = ZfFieldTC::String;
  bool				dictionary = false;
  bool				ordered = false;
  ZuSpan<const KeyValue>	metadata;
};

using BatchHeap = ZtArrayHeapID<"Zarrow.Batch">;

class ZarrowAPI Schema : public ZmHeap<Schema>, public ZmObject {
friend inline ZuStringT<"Zarrow.Batch"> ZmHeapID(Schema *);
friend ZmHeap<Schema>;

public:
  static Result<ZmRef<const Schema>> make(
    ZuSpan<const Field> fields, ZuSpan<const KeyValue> metadata = {});

  ZuSpan<const Field> fields() const { return m_fields; }
  ZuSpan<const KeyValue> metadata() const { return m_meta; }

private:
  Schema() = default;

  ZtArray<Field, BatchHeap>	m_fields;
  ZtArray<KeyValue, BatchHeap>	m_metadata;
  ZmRef<ZmPolymorph>		m_owner;
  ZuSpan<const KeyValue>	m_meta;
};

using SchemaRef = ZmRef<const Schema>;

class ZarrowAPI Buffer {
public:
  Buffer() = default;
  explicit Buffer(ZuBSpan bytes, ZmRef<ZmPolymorph> owner = {}) :
    m_bytes{bytes}, m_owner{ZuMv(owner)} { }

  static Buffer copy(ZuBSpan bytes);

  ZuBSpan bytes() const { return m_bytes; }
  bool borrowed() const { return !!m_bytes && !m_owner; }
  Buffer slice(uint64_t first, uint64_t count) const;

private:
  ZuBSpan		m_bytes;
  ZmRef<ZmPolymorph>	m_owner;
};

class Dictionary;
class RecordBatch;
using DictionaryRef = ZmRef<const Dictionary>;

class ZarrowAPI Array {
friend Dictionary;
friend RecordBatch;

public:
  Array() = default;

  static Result<Array> fixed(int type, uint64_t rows, Buffer values);
  static Result<Array> variable(int type, uint64_t rows, Buffer offsets, Buffer payload);
  static Result<Array> indices(uint64_t rows, Buffer codes, DictionaryRef labels);
  static Result<Array> copy(int type, ZuSpan<const ZuBSpan> values);
  static Result<Array> copy(ZuSpan<const ZuCSpan> values);

  int type() const { return m_type; }
  uint64_t rows() const { return m_rows; }
  bool dictionary() const { return m_dict; }
  DictionaryRef labels() const;
  bool borrowed() const;
  bool null(uint64_t row) const;
  ZuBSpan bytes(uint64_t row) const;
  ZuCSpan text(uint64_t row) const;

  // Fixed values, signed Int32 codes, or signed Int32 offsets.
  ZuBSpan values() const { return m_values.bytes(); }
  ZuBSpan payload() const { return m_payload.bytes(); }
  int32_t offsetBase() const { return m_offsetBase; }
  template <typename T> ZuSpan<const T> values() const {
    if (!valueType<T>()) return {};
    auto data = values();
    return {reinterpret_cast<const T *>(data.data()), data.length()/sizeof(T)};
  }

  Result<Array> slice(uint64_t first, uint64_t count) const;
  void own();

private:
  template <typename T> bool valueType() const {
    using namespace ZfFieldTC;
    if constexpr (ZuIsSame<T, int32_t>{})
      return m_dict || m_type == Int32 || m_type == String || m_type == Bytes;
    else if constexpr (ZuIsSame<T, uint8_t>{}) return m_type == UInt8 || m_type == Bool;
    else if constexpr (ZuIsSame<T, int8_t>{}) return m_type == Int8;
    else if constexpr (ZuIsSame<T, uint16_t>{}) return m_type == UInt16;
    else if constexpr (ZuIsSame<T, int16_t>{}) return m_type == Int16;
    else if constexpr (ZuIsSame<T, uint32_t>{}) return m_type == UInt32;
    else if constexpr (ZuIsSame<T, uint64_t>{}) return m_type == UInt64;
    else if constexpr (ZuIsSame<T, int64_t>{}) return m_type == Int64;
    else if constexpr (ZuIsSame<T, double>{}) return m_type == Float;
    else if constexpr (ZuIsSame<T, ZuTime>{}) return m_type == Time;
    else if constexpr (ZuIsSame<T, ZuDecimal>{}) return m_type == Decimal;
    else return false;
  }

  template <typename Fn> void borrowedRanges(Fn fn) {
    if (m_values.borrowed()) fn(m_values);
    if (m_payload.borrowed()) fn(m_payload);
  }

  Array(int type, uint64_t rows, Buffer values, Buffer payload = {}) :
    m_type{type}, m_rows{rows}, m_values{ZuMv(values)}, m_payload{ZuMv(payload)} { }

  void own(unsigned heap);

  int			m_type = -1;
  int32_t		m_offsetBase = 0;
  uint64_t		m_rows = 0;
  Buffer		m_values;
  Buffer		m_payload;
  ZmRef<const ZmPolymorph>	m_labels;
  bool			m_dict = false;
};

class ZarrowAPI Dictionary : public ZmHeap<Dictionary>, public ZmPolymorph {
friend inline ZuStringT<"Zarrow.Dictionary"> ZmHeapID(Dictionary *);
friend ZmHeap<Dictionary>;

public:
  static Result<DictionaryRef> make(Array labels, bool ordered);
  const Array &labels() const { return m_labels; }
  bool ordered() const { return m_ordered; }

private:
  Dictionary(Array labels, bool ordered) : m_labels{ZuMv(labels)}, m_ordered{ordered} { }

  Array	m_labels;
  bool	m_ordered;
};

using Columns = ZtArray<Array, BatchHeap>;

class ZarrowAPI RecordBatch {
public:
  RecordBatch() = default;

  static Result<RecordBatch> make(SchemaRef schema, uint64_t rows, Columns columns);
  SchemaRef schema() const { return m_schema; }
  uint64_t rows() const { return m_rows; }
  ZuSpan<const Array> columns() const { return m_columns; }

  Result<RecordBatch> slice(uint64_t first, uint64_t count) const;
  bool borrowed() const;
  void own();

private:
  RecordBatch(SchemaRef schema, uint64_t rows, Columns columns) :
    m_schema{ZuMv(schema)}, m_rows{rows}, m_columns{ZuMv(columns)} { }

  SchemaRef	m_schema;
  uint64_t	m_rows = 0;
  Columns	m_columns;
};

using BatchFn = ZmFn<void(RecordBatch), ZmFnHeapID<"Zarrow.BatchFn">>;

using SchemaFn = ZmFn<void(SchemaRef), ZmFnHeapID<"Zarrow.SchemaFn">>;
using DoneFn = ZmFn<void(Result<>), ZmFnHeapID<"Zarrow.DoneFn">>;
using OutputFn = ZmFn<void(Buffer, DoneFn), ZmFnHeapID<"Zarrow.OutputFn">>;

// The Tx sink completes asynchronously on Tx, after releasing or retiring its output.
// The returned sink posts completion back to the submitting worker.
ZarrowAPI OutputFn txOutput(ZiMultiplex &mx, unsigned worker, OutputFn tx);

namespace Compression {
  enum { Plain = -1, Lz4, Zstd };
}

class Codecs;

class ZarrowAPI CodecWorker : public ZmHeap<CodecWorker>, public ZmObject {
friend inline ZuStringT<"Zarrow.IPC"> ZmHeapID(CodecWorker *);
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

class ZarrowAPI StreamReader {
public:
  StreamReader(SchemaFn schema, BatchFn batch, DoneFn done, Options options = {});
  ~StreamReader();
  StreamReader(const StreamReader &) = delete;
  StreamReader &operator =(const StreamReader &) = delete;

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

class ZarrowAPI StreamWriter {
public:
  StreamWriter(OutputFn output, Options options = {});
  ~StreamWriter();
  StreamWriter(const StreamWriter &) = delete;
  StreamWriter &operator =(const StreamWriter &) = delete;

  // One operation at a time. The transport settles each output exactly once.
  Result<> open(SchemaRef schema, int compression, DoneFn done);
  Result<> write(RecordBatch batch, DoneFn done);
  Result<> finish(DoneFn done);
  void cancel();

private:
  ZmRef<Detail::Writer>	m_impl;
};

class ZarrowAPI FileReader {
public:
  explicit FileReader(Options options = {});
  ~FileReader();
  FileReader(const FileReader &) = delete;
  FileReader &operator =(const FileReader &) = delete;

  Result<> open(Buffer file);
  Result<> open(const Zi::Path &path, uint64_t length);
  SchemaRef schema() const;
  uint64_t batches() const;
  Result<> read(uint64_t index, BatchFn batch);
  void close();

private:
  class Impl;
  ZmRef<Impl>	m_impl;
};

class ZarrowAPI FileWriter {
public:
  FileWriter(OutputFn output, Options options = {});
  ~FileWriter();
  FileWriter(const FileWriter &) = delete;
  FileWriter &operator =(const FileWriter &) = delete;

  Result<> open(SchemaRef schema, int compression, DoneFn done);
  Result<> write(RecordBatch batch, DoneFn done);
  Result<> finish(DoneFn done);
  void cancel();

private:
  ZmRef<Detail::Writer>	m_impl;
};

ZarrowAPI uint64_t mappedBytes();

} // Zarrow

#endif /* Zarrow_HH */
