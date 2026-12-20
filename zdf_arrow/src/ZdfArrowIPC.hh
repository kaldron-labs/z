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
  Zdf::SeriesIOContext &context() { return m_context; }

private:
  Wire::List<Buffer>	m_payloads;
  Codecs		&m_codecs;
  ZuBSpan		m_body;
  Zfb::VectorView	m_nodes;
  Zfb::VectorView	m_ranges;
  Zdf::SeriesIOContext	m_context;
  int64_t		m_rows;
  unsigned		m_next = 0;
  int			m_codec = Compression::Plain;
  bool			m_unsupported = false;
};

Result<> append(Wire::Body &body, Codecs &codecs, ZuBSpan bytes);
Result<> decode(
  BodyReader &body, const Wire::Layout &layout, uint64_t nulls,
  ZfVArray *native, ArrayView *view, ZmRef<const ZfVArray> labels = {},
  unsigned heap = Heap::Batch);
Result<> encode(
  Wire::Body &body, Codecs &codecs, const Wire::Layout &layout,
  const ZfVArray &column, uint64_t first, uint64_t rows);
unsigned buffers(const Wire::Layout &layout);
Result<> dictionary(
  const Wire::Binding &binding, Wire::Table header, ZuBSpan bytes, Codecs &codecs, bool file);
Result<> record(
  const Wire::Binding &binding, Wire::Table header, ZuBSpan bytes,
  Codecs &codecs, Zdf::DFIOContext &io, BatchFn batch, ViewFn view);

} // ZdfArrow

#endif /* ZdfArrowIPC_HH */
