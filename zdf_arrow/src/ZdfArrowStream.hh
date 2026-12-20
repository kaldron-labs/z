//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZdfArrowStream_HH
#define ZdfArrowStream_HH

#include "ZdfArrowIPC.hh"

namespace ZdfArrow::Detail {

class Writer : public ZmHeap<Writer>, public ZmPolymorph {
friend inline ZuStringT<"ZdfArrow.IPC"> ZmHeapID(Writer *);

public:
  Writer(OutputFn output, Options options, bool file) :
    m_output{ZuMv(output)}, m_codecs{ZuMv(options)}, m_file{file} { }

  const Zdf::TblIOContext &context() const { return m_context; }
  Result<> open(const Zdf::Table &layout, Metadata metadata, int codec, DoneFn done);
  Result<> write(ZmRef<const Zdf::Table> batch, DoneFn done, ZuSpan<const unsigned> resets);
  Result<> finish(DoneFn done);
  void cancel();

private:
  using Frames = Wire::List<Buffer>;
  Result<> block(Frames &frames, Wire::Blocks &blocks, uint64_t &offset, Buffer frame);
  Result<> submit(Frames frames, ZmRef<const Zdf::Table> batch, DoneFn done);
  void pump();
  void completed(Result<> result);

  OutputFn		m_output;
  Codecs		m_codecs;
  const bool		m_file;
  Wire::Binding		m_binding;
  Wire::List<uint64_t>	m_counts;
  Wire::Blocks		m_dictBlocks;
  Wire::Blocks		m_recBlocks;
  uint64_t		m_offset = 0;
  int			m_codec = Compression::Plain;

  Frames		m_frames;
  ZmRef<const Zdf::Table>	m_batch;
  DoneFn		m_done;
  Zdf::TblIOContext	m_context;
  uint64_t		m_next = 0;
  bool			m_active = false;
  bool			m_pumping = false;
  bool			m_waiting = false;
  bool			m_closed = false;
  bool			m_cancelled = false;
};

} // ZdfArrow::Detail

#endif /* ZdfArrowStream_HH */
