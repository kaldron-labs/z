//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZdfArrowIPC_HH
#define ZdfArrowIPC_HH

#include <zof/Zcomp.hh>

#include "ZdfArrowWire.hh"

namespace ZdfArrow {

class Codecs {
public:
  explicit Codecs(Options options);
  Result<Zcomp::Codec *> get(int codec);
  uint64_t limit() const { return m_options.bufferLimit; }

private:
  Options	m_options;
};

class BodyReader {
public:
  BodyReader(Wire::Table record, ZuBSpan body, Codecs &codecs);
  Result<> verify(unsigned columns, unsigned buffers) const;
  uint64_t rows() const { return m_rows; }
  Result<uint64_t> nulls(unsigned column) const;
  Result<Buffer> buffer(uint64_t minimum, uint64_t maximum, unsigned align, unsigned heap);
  void hold(Buffer buffer) { m_payloads.push(ZuMv(buffer)); }
  Zdf::ColIOContext &context() { return m_context; }

private:
  Wire::List<Buffer>	m_payloads;
  Codecs		&m_codecs;
  ZuBSpan		m_body;
  Zfb::VectorView	m_nodes;
  Zfb::VectorView	m_ranges;
  Zdf::ColIOContext	m_context;
  int64_t		m_rows;
  unsigned		m_next = 0;
  int			m_codec = Compression::Plain;
  bool			m_unsupported = false;
};

inline bool bit(ZuBSpan span, uint64_t row)
{
  return span[row>>3] & (1U<<(row & 7));
}

struct Validity {
  ZuBSpan	bitmap;
  uint64_t	nulls = 0;
#ifdef Zdf_TEST
  uint64_t	tests = 0;
#endif

  bool present(uint64_t row) {
    if (!bitmap) return true;
#ifdef Zdf_TEST
    ++tests;
#endif
    if (bit(bitmap, row)) return true;
    ++nulls;
    return false;
  }

  void count(uint64_t rows);
  Result<> verify(uint64_t declared) const;
};

Result<Buffer> readValidity(BodyReader &body, uint64_t nulls);

template <typename Offset>
struct VarBuffers {
  Buffer	offsets;
  Buffer	payload;
  Offset	start = 0;

  Offset offset(uint64_t row) const {
    auto bytes = offsets.bytes();
    return bytes ? Zfb::read<Offset>(bytes.data() + row*sizeof(Offset)) : Offset(0);
  }

  Result<> read(BodyReader &body, unsigned heap) {
    auto rows = body.rows();
    if (rows >= INT64_MAX/sizeof(Offset))
      return error(Error::Overflow, "IPC offsets", "row count");
    auto n = (rows + 1)*sizeof(Offset);
    auto off = body.buffer(rows ? n : 0, n, sizeof(Offset), heap);
    if (off.is<ZeException>()) return off.p<ZeException>();
    auto data = body.buffer(0, INT64_MAX, 1, heap);
    if (data.is<ZeException>()) return data.p<ZeException>();
    offsets = ZuMv(off.p<Buffer>());
    payload = ZuMv(data.p<Buffer>());
    if (offsets.bytes() && offsets.bytes().length() != n)
      return error(Error::Invalid, "IPC offsets", "offset extent");
    start = offset(0);
    if (start < 0 || uint64_t(start) > payload.bytes().length())
      return error(Error::Invalid, "IPC offsets", "initial offset", 0);
    return {};
  }

  template <bool Text, typename Fn>
  Result<> scan(uint64_t rows, Validity &valid, uint64_t &length, Fn &&fn) const {
    auto bytes = payload.bytes();
    auto prev = start;
    for (uint64_t i = 0; i < rows; ++i) {
      auto next = offset(i + 1);
      if (next < prev || uint64_t(next) > bytes.length())
	return error(Error::Invalid, "IPC offsets", "offset range", i);
      auto extent = next - prev;
      auto present = valid.present(i);
      uint64_t size = present ? extent : 0;
      if (size > INT32_MAX - length)
	return error(Error::Overflow, "IPC offsets", "normalized payload", i);
      auto value = subspan(bytes, prev, size);
      if constexpr (Text)
	if (size && !utf8(value))
	  return error(Error::Invalid, "IPC text", "UTF-8", i);
      fn(i, length, value, !present && extent);
      length += size;
      prev = next;
    }
    return {};
  }
};

Result<> append(Wire::Body &body, Codecs &codecs, ZuBSpan bytes);
Result<> decode(
  BodyReader &body, const Wire::Layout &layout, uint64_t nulls,
  Zdf::VColumn *native, ArrayView *view, ZmRef<const Zdf::VColumn> labels = {});
Result<> encode(
  Wire::Body &body, Codecs &codecs, const Wire::Layout &layout,
  const Zdf::VColumn &column, uint64_t first, uint64_t rows);
unsigned buffers(const Wire::Layout &layout);
Result<> dictionary(
  const Wire::Binding &binding, Wire::Table header, ZuBSpan bytes, Codecs &codecs, bool file);
Result<> record(
  const Wire::Binding &binding, Wire::Table header, ZuBSpan bytes,
  Codecs &codecs, Zdf::TblIOContext &io, BatchFn batch, ViewFn view);

} // ZdfArrow

#endif /* ZdfArrowIPC_HH */
