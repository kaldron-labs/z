//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZarrowIPC_HH
#define ZarrowIPC_HH

#include <zof/Zcomp.hh>

#include "ZarrowWire.hh"

namespace Zarrow {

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

private:
  Codecs		&m_codecs;
  ZuBSpan		m_body;
  Zfb::VectorView	m_nodes;
  Zfb::VectorView	m_ranges;
  int64_t		m_rows;
  unsigned		m_next = 0;
  int			m_codec = Compression::Plain;
  bool			m_unsupported = false;
};

Result<> append(Wire::Body &body, Codecs &codecs, ZuBSpan bytes);
Result<Array> decode(BodyReader &body, const Wire::Layout &layout,
  uint64_t nulls, DictionaryRef labels = {}, unsigned heap = Heap::Batch);
Result<> encode(Wire::Body &body, Codecs &codecs, const Array &column);
unsigned buffers(const Wire::Layout &layout);

struct DictEntry {
  int64_t	id;
  DictionaryRef	labels;
};

using Dicts = Wire::List<DictEntry>;
DictionaryRef find(const Dicts &dicts, int64_t id);
Result<> dictionary(const Wire::Binding &binding, Dicts &dicts, Wire::Table header,
  ZuBSpan bytes, Codecs &codecs, bool file);
Result<RecordBatch> record(const Wire::Binding &binding, const Dicts &dicts,
  Wire::Table header, ZuBSpan bytes, Codecs &codecs);
Result<DictionaryRef> appendLabels(DictionaryRef base, DictionaryRef delta);

} // Zarrow

#endif /* ZarrowIPC_HH */
