//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZmAssert.hh>
#include <zof/ZmVHeap.hh>

#include <zof/ZtScratch.hh>

#include <zof/ZiMultiplex.hh>

#include "ZdfArrowStream.hh"

namespace ZdfArrow {

class StreamReader::Impl : public ZmHeap<Impl>, public ZmObject {
friend inline ZuStringT<"ZdfArrow.IPC"> ZmHeapID(Impl *);

public:
  Impl(SchemaFn schema, BatchFn batch, ViewFn view, DoneFn done, Options options) :
    m_schema{ZuMv(schema)}, m_batch{ZuMv(batch)}, m_view{ZuMv(view)}, m_done{ZuMv(done)},
    m_codecs{ZuMv(options)} { }

  Result<> feed(Buffer input);
  const Zdf::TblIOContext &context() const { return m_context; }
  Result<> finish();
  void cancel();

private:
  Result<> consume(ZuBSpan input);
  Result<> message(Wire::Table header, ZuBSpan bytes);
  Result<> settle();

  SchemaFn		m_schema;
  BatchFn		m_batch;
  ViewFn		m_view;
  DoneFn		m_done;
  Codecs		m_codecs;
  Wire::Binding		m_binding;
  Zdf::TblIOContext	m_context;
  Allocation		m_stage;
  uint64_t		m_staged = 0;
  uint64_t		m_need = 8;
  uint64_t		m_meta = 0;
  uint64_t		m_header = 0;
  int			m_kind = 0;
  bool			m_busy = false;
  bool			m_closed = false;
};

StreamReader::StreamReader(SchemaFn schema, BatchFn batch, DoneFn done, Options options) :
  m_impl{new Impl{ZuMv(schema), ZuMv(batch), {}, ZuMv(done), ZuMv(options)}} { }

StreamReader::StreamReader(SchemaFn schema, ViewFn view, DoneFn done, Options options) :
  m_impl{new Impl{ZuMv(schema), {}, ZuMv(view), ZuMv(done), ZuMv(options)}} { }

StreamReader::~StreamReader() { m_impl->cancel(); }

const Zdf::TblIOContext &StreamReader::context() const { return m_impl->context(); }

Result<> StreamReader::feed(Buffer bytes)
{
  auto impl = m_impl;
  return impl->feed(ZuMv(bytes));
}

void StreamReader::feed(ZiMultiplex &mx, unsigned worker, Buffer bytes, DoneFn retire)
{
  ZmAssert_(mx.invoked(mx.rxThread()));
  if (bytes.borrowed()) {
    // Retirement may synchronously submit the next input.
    mx.run([impl = m_impl, input = copy(Heap::IPC, bytes.bytes())]() mutable {
      impl->feed(ZuMv(input));
    }, worker);
    if (retire) retire(Result<>{});
    return;
  }
  mx.run([impl = m_impl, &mx, bytes = ZuMv(bytes), retire = ZuMv(retire)]() mutable {
    auto result = impl->feed(bytes);
    mx.rxRun([bytes = ZuMv(bytes), retire = ZuMv(retire), result = ZuMv(result)]() mutable {
      bytes = {};
      if (retire) retire(ZuMv(result));
    });
  }, worker);
}

OutputFn txOutput(ZiMultiplex &mx, unsigned worker, OutputFn tx)
{
  return OutputFn{[&mx, worker, tx = ZuMv(tx)](Buffer bytes, DoneFn done) {
    ZmAssert_(mx.invoked(worker));
    mx.txRun([&mx, worker, tx, bytes = ZuMv(bytes), done = ZuMv(done)]() mutable {
      tx(ZuMv(bytes), DoneFn{[&mx, worker, done = ZuMv(done)](Result<> result) mutable {
	mx.run([done = ZuMv(done), result = ZuMv(result)]() mutable {
	  done(ZuMv(result));
	}, worker);
      }});
    });
  }};
}

Result<> StreamReader::finish()
{
  auto impl = m_impl;
  return impl->finish();
}

void StreamReader::cancel()
{
  auto impl = m_impl;
  impl->cancel();
}

void StreamReader::cancel(ZiMultiplex &mx, unsigned worker, DoneFn stopped)
{
  ZmAssert_(mx.invoked(mx.rxThread()));
  mx.run([impl = m_impl, &mx, stopped = ZuMv(stopped)]() mutable {
    impl->cancel();
    mx.rxRun([stopped = ZuMv(stopped)]() mutable { if (stopped) stopped(Result<>{}); });
  }, worker);
}

Result<> StreamReader::Impl::settle()
{
  m_closed = true;
  m_stage = {};
  m_binding = {};
  auto done = ZuMv(m_done);
  auto result = m_context.error;
  if (done) done(result);
  return result;
}

void StreamReader::Impl::cancel()
{
  if (m_closed) return;
  m_closed = true;
  m_context.error = error(Error::Cancelled, "IPC stream", "reader cancelled");
  if (!m_busy) settle();
}

Result<> StreamReader::Impl::finish()
{
  if (m_busy) return error(Error::Invalid, "IPC stream", "reentrant EOF");
  if (m_closed) return m_context.error;
  if (!m_binding.schema || m_need != 8 || m_staged)
    m_context.error = error(Error::Invalid,
      "IPC stream", "EOF before schema or inside a message");
  return settle();
}

Result<> StreamReader::Impl::feed(Buffer input)
{
  if (m_busy || m_closed) return error(Error::Invalid, "IPC stream", "reader busy or closed");
  m_busy = true;
  auto result = consume(input.bytes());
  m_busy = false;
  if (result.is<ZeException>()) {
    m_closed = true;
    m_context.error = ZuMv(result);
  }
  if (!m_closed) return {};
  return settle();
}

Result<> StreamReader::Impl::consume(ZuBSpan input)
{
  while (!m_closed) {
    if (m_staged || input.length() < m_need) {
      uint64_t take = m_need - m_staged;
      if (take > input.length()) take = input.length();
      if (take) {
	auto length = m_staged + take;
	if (length > m_stage.bytes.length()) {
	  auto next = allocate(Heap::IPC, length > SIZE_MAX - 0xffffU ?
	    length : ZmGrow(m_stage.bytes.length(), length));
	  if (m_staged) memcpy(next.bytes.data(), m_stage.bytes.data(), m_staged);
	  m_stage = ZuMv(next);
	}
	memcpy(m_stage.bytes.data() + m_staged, input.data(), take);
	m_staged = length;
      }
      input = subspan(input, take, input.length() - take);
      if (m_staged < m_need) return {};
    }
    ZuBSpan bytes = m_staged ? ZuBSpan{m_stage.bytes.data(), m_staged} : input;
    if (m_need == 8 && !m_meta) {
      auto length = Wire::prefix(bytes);
      if (length.is<ZeException>()) return length.p<ZeException>();
      m_meta = length.p<uint64_t>();
      if (!m_meta) {
	if (!m_binding.schema) return error(Error::Invalid, "IPC stream", "end before schema");
	m_closed = true;
	return {};
      }
      m_need = 8 + m_meta;
      continue;
    }
    if (!m_kind) {
      auto result = Wire::frame(subspan(bytes, 8, m_meta));
      if (result.is<ZeException>()) return result.p<ZeException>();
      const auto &frame = result.p<Wire::Frame>();
      if (frame.body > SIZE_MAX - m_need)
	return error(Error::Overflow, "IPC stream", "message size");
      m_header = frame.header.data() - bytes.data();
      m_kind = frame.kind;
      m_need += frame.body;
      continue;
    }
    auto body = subspan(bytes, 8 + m_meta, m_need - 8 - m_meta);
    auto result = message(Wire::Table{bytes.data() + m_header}, body);
    if (result.is<ZeException>()) return result;
    if (m_staged) {
      m_staged = 0;
      if (m_stage.bytes.length() > ZmVHeap_DefltMax) m_stage = {};
    } else input = subspan(input, m_need, input.length() - m_need);
    m_need = 8;
    m_meta = 0;
    m_kind = 0;
  }
  return {};
}

Result<> StreamReader::Impl::message(Wire::Table header, ZuBSpan bytes)
{
  if (m_kind == Wire::Kind::Schema) {
    if (m_binding.schema) return error(Error::Invalid, "IPC stream", "second schema");
    auto bound = Wire::bind(header);
    if (bound.is<ZeException>()) return bound.p<ZeException>();
    m_binding = ZuMv(bound.p<Wire::Binding>());
    if (m_schema) m_schema(m_binding.schema->view());
    return {};
  }
  if (!m_binding.schema) return error(Error::Invalid, "IPC stream", "message before schema");
  if (m_kind == Wire::Kind::Dictionary)
    return dictionary(m_binding, header, bytes, m_codecs, false);
  return record(m_binding, header, bytes, m_codecs, m_context, m_batch, m_view);
}

namespace Detail {

static constexpr uint8_t magic[8] = {'A', 'R', 'R', 'O', 'W', '1', 0, 0};
static constexpr uint8_t eos[8] = {255, 255, 255, 255, 0, 0, 0, 0};

Result<> Writer::open(const Zdf::Table &layout, Metadata metadata, int codec, DoneFn done)
{
  if (!m_output || m_binding.schema || m_closed)
    return error(Error::Invalid, "IPC writer", "opening state or schema");
  if (codec != Compression::Plain) {
    auto plugin = m_codecs.get(codec);
    if (plugin.is<ZeException>()) return plugin.p<ZeException>();
  }
  auto bound = Wire::bind(layout, metadata);
  if (bound.is<ZeException>()) return bound.p<ZeException>();
  auto frame = Wire::schemaFrame(bound.p<Wire::Binding>(), codec, m_file);
  if (frame.is<ZeException>()) return frame.p<ZeException>();
  Frames frames;
  m_binding = ZuMv(bound.p<Wire::Binding>());
  if (m_binding.labels.length()) m_counts.length(m_binding.fields.length());
  for (auto &count : m_counts) count = UINT64_MAX;
  m_codec = codec;
  if (m_file) {
    frames.push(copy(Heap::IPC, magic));
    m_offset += sizeof(magic);
  }
  m_offset += frame.p<Buffer>().bytes().length();
  frames.push(ZuMv(frame.p<Buffer>()));
  return submit(ZuMv(frames), {}, ZuMv(done));
}

Result<> Writer::block(
  Frames &frames, Wire::Blocks &blocks, uint64_t &offset, Buffer frame)
{
  auto data = frame.bytes();
  if (data.length() > INT64_MAX - offset)
    return error(Error::Overflow, "IPC writer", "file offset");
  if (m_file) {
    auto meta = Zfb::read<uint32_t>(data.data() + 4) + 8;
    if (meta > INT32_MAX) return error(Error::Overflow, "IPC writer", "metadata size");
    blocks.push(Wire::Block{int64_t(offset), int32_t(meta), int64_t(data.length() - meta)});
  }
  offset += data.length();
  frames.push(ZuMv(frame));
  return {};
}

Result<> Writer::write(
  ZmRef<const Zdf::Table> batch, DoneFn done, ZuSpan<const unsigned> resets)
{
  if (m_active || m_closed || !m_binding.schema || !batch || !Wire::matches(m_binding, *batch))
    return error(Error::Invalid, "IPC writer", "batch ownership, schema or writer state");
  auto counts = ZtScratch(Wire::List<uint64_t>, m_counts.length());
  if (m_counts.length()) counts.append(m_counts.data(), m_counts.length());
  for (auto i : resets) {
    if (m_file || i >= counts.length() || !m_binding.fields[i].index)
      return error(Error::Invalid, "IPC writer", "dictionary reset", i);
    counts[i] = UINT64_MAX;
  }
  Frames frames;
  Wire::Blocks dictBlocks, recBlocks;
  uint64_t offset = m_offset;
  Wire::Body body;
  body.codec = m_codec;
  for (unsigned i = 0; i < m_binding.fields.length(); ++i) {
    const auto &col = *batch->columns[i];
    const auto &spec = m_binding.fields[i];
    if (spec.index) {
      auto n = col.dictionary->data.p<ZuSpan<ZuCSpan>>().length();
      bool delta = counts[i] != UINT64_MAX;
      auto first = delta ? counts[i] : 0;
      if (n < first || n > INT32_MAX)
	return error(Error::Invalid, "IPC writer", "dictionary extent", i);
      if (!delta || first != n) {
	Wire::Body dict;
	dict.codec = m_codec;
	const auto &label = m_binding.labels[spec.slot];
	auto ok = encode(dict, m_codecs, label, *col.dictionary, first, n - first);
	if (ok.is<ZeException>()) return ok;
	auto frame = Wire::batchFrame(dict, n - first, true, i, delta);
	if (frame.is<ZeException>()) return frame.p<ZeException>();
	ok = block(frames, dictBlocks, offset, ZuMv(frame.p<Buffer>()));
	if (ok.is<ZeException>()) return ok;
	counts[i] = n;
      }
    }
    auto ok = encode(body, m_codecs, spec, col, 0, batch->rows);
    if (ok.is<ZeException>()) return ok;
  }
  auto frame = Wire::batchFrame(body, batch->rows, false, 0, false);
  if (frame.is<ZeException>()) return frame.p<ZeException>();
  auto ok = block(frames, recBlocks, offset, ZuMv(frame.p<Buffer>()));
  if (ok.is<ZeException>()) return ok;
  if (counts.length()) memcpy(m_counts.data(), counts.data(), counts.length()<<3);
  if (dictBlocks.length()) m_dictBlocks.append(dictBlocks.data(), dictBlocks.length());
  if (recBlocks.length()) m_recBlocks.append(recBlocks.data(), recBlocks.length());
  m_offset = offset;
  return submit(ZuMv(frames), ZuMv(batch), ZuMv(done));
}

Result<> Writer::finish(DoneFn done)
{
  if (!m_binding.schema || m_active || m_closed)
    return error(Error::Invalid, "IPC writer", "finishing state");
  Frames frames;
  frames.push(copy(Heap::IPC, eos));
  if (m_file) {
    auto footer = Wire::footer(m_binding, m_dictBlocks, m_recBlocks, m_codec);
    if (footer.is<ZeException>()) return footer.p<ZeException>();
    auto buffer = ZuMv(footer.p<Buffer>());
    auto trailer = allocate(Heap::IPC, 10);
    Zfb::write<int32_t>(trailer.bytes.data(), buffer.bytes().length());
    memcpy(trailer.bytes.data() + 4, magic, 6);
    frames.push(ZuMv(buffer));
    frames.push(trailer.view());
  }
  m_closed = true;
  return submit(ZuMv(frames), {}, ZuMv(done));
}

Result<> Writer::submit(Frames frames, ZmRef<const Zdf::Table> batch, DoneFn done)
{
  if (batch) m_context.inRows += batch->rows;
  m_frames = ZuMv(frames);
  m_batch = ZuMv(batch);
  m_done = ZuMv(done);
  m_next = 0;
  m_active = true;
  m_context.error = {};
  pump();
  return {};
}

void Writer::pump()
{
  if (m_pumping || m_waiting || !m_active) return;
  ZmRef<Writer> self{this};
  m_pumping = true;
  while (!m_waiting && !m_cancelled && !m_context.error.is<ZeException>() &&
      m_next < m_frames.length()) {
    m_waiting = true;
    m_output(m_frames[m_next++], DoneFn{self, [](Writer *writer, Result<> result) {
      writer->completed(ZuMv(result));
    }});
  }
  m_pumping = false;
  if (m_waiting) return;
  if (m_cancelled) m_context.error = error(Error::Cancelled, "IPC writer", "write cancelled");
  if (m_context.error.is<ZeException>()) m_closed = true;
  else if (m_batch) m_context.outRows += m_batch->rows;
  m_frames = {};
  m_batch = {};
  m_active = false;
  if (m_closed) {
    m_counts = {};
    m_binding = {};
    m_dictBlocks = {};
    m_recBlocks = {};
  }
  auto done = ZuMv(m_done);
  if (done) done(m_context.error);
}

void Writer::completed(Result<> result)
{
  m_waiting = false;
  m_context.error = ZuMv(result);
  pump();
}

void Writer::cancel()
{
  m_closed = true;
  m_cancelled = true;
  if (m_active) pump();
}

} // Detail

StreamWriter::StreamWriter(OutputFn output, Options options) :
  m_impl{new Detail::Writer{ZuMv(output), ZuMv(options), false}} { }

StreamWriter::~StreamWriter() { m_impl->cancel(); }

const Zdf::TblIOContext &StreamWriter::context() const { return m_impl->context(); }

Result<> StreamWriter::open(
  const Zdf::Table &layout, Metadata metadata, int compression, DoneFn done)
{
  auto impl = m_impl;
  return impl->open(layout, metadata, compression, ZuMv(done));
}

Result<> StreamWriter::write(
  ZmRef<const Zdf::Table> batch, DoneFn done, ZuSpan<const unsigned> resets)
{
  auto impl = m_impl;
  return impl->write(ZuMv(batch), ZuMv(done), resets);
}

Result<> StreamWriter::finish(DoneFn done)
{
  auto impl = m_impl;
  return impl->finish(ZuMv(done));
}

void StreamWriter::cancel()
{
  auto impl = m_impl;
  impl->cancel();
}

} // ZdfArrow
