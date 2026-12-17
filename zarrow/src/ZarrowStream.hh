//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZarrowStream_HH
#define ZarrowStream_HH

#include "ZarrowIPC.hh"

namespace Zarrow::Detail {

class Writer : public ZmHeap<Writer>, public ZmPolymorph {
friend inline ZuStringT<"Zarrow.IPC"> ZmHeapID(Writer *);

public:
  Writer(OutputFn output, Options options, bool file) :
    m_output{ZuMv(output)}, m_codecs{ZuMv(options)}, m_file{file} { }

  Result<> open(SchemaRef schema, int codec, DoneFn done);
  Result<> write(RecordBatch batch, DoneFn done);
  Result<> finish(DoneFn done);
  void cancel();

private:
  using Frames = Wire::List<Buffer>;
  Result<> block(Frames &frames, Wire::Blocks &blocks, uint64_t &offset, Buffer frame);
  Result<> submit(Frames frames, RecordBatch batch, DoneFn done);
  void pump();
  void completed(Result<> result);

  OutputFn		m_output;
  Codecs		m_codecs;
  const bool		m_file;
  SchemaRef		m_schema;
  Dicts			m_dicts;
  Wire::Blocks		m_dictBlocks;
  Wire::Blocks		m_recBlocks;
  uint64_t		m_offset = 0;
  int			m_codec = Compression::Plain;

  Frames		m_frames;
  RecordBatch		m_batch;
  DoneFn		m_done;
  Result<>		m_result;
  uint64_t		m_next = 0;
  bool			m_active = false;
  bool			m_pumping = false;
  bool			m_waiting = false;
  bool			m_closed = false;
  bool			m_cancelled = false;
};

} // Zarrow::Detail

#endif /* ZarrowStream_HH */
