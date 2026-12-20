//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include "ZdfArrowIPC.hh"

namespace ZdfArrow {

CodecWorker::CodecWorker(Zi::Path lz4, Zi::Path zstd) :
  m_lz4{ZuMv(lz4)}, m_zstd{ZuMv(zstd)} { }

CodecWorker::~CodecWorker()
{
  for (auto &instance : m_instances)
    if (instance) static_cast<Zcomp::Codec *>(instance.ptr())->final();
}

Result<Zcomp::Codec *> CodecWorker::get(int codec)
{
  if (codec != Compression::Lz4 && codec != Compression::Zstd)
    return error(Error::Unsupported, "IPC codec", "codec ID");
  auto &instance = m_instances[codec];
  if (!instance) {
    const auto &path = codec == Compression::Lz4 ? m_lz4 : m_zstd;
    if (!path) return error(Error::Codec, "IPC codec", "no plugin path", codec);
    auto result = Zcomp::Codec::load(path);
    if (result.is<ZeException>()) return result.p<ZeException>();
    auto loaded = ZuMv(result.p<ZmRef<Zcomp::Codec>>());
    auto kind = codec == Compression::Lz4 ? Zcomp::Kind::Lz4 : Zcomp::Kind::Zstd;
    if (loaded->kind() != kind) {
      loaded->final();
      return error(Error::Codec, "IPC codec", "wrong plugin kind", codec);
    }
    instance = ZuMv(loaded);
  }
  return static_cast<Zcomp::Codec *>(instance.ptr());
}

Codecs::Codecs(Options options) : m_options{ZuMv(options)} { }

Result<Zcomp::Codec *> Codecs::get(int codec)
{
  if (!m_options.worker)
    m_options.worker = new CodecWorker{ZuMv(m_options.lz4), ZuMv(m_options.zstd)};
  return m_options.worker->get(codec);
}

BodyReader::BodyReader(Wire::Table rec, ZuBSpan body, Codecs &codecs) :
  m_codecs{codecs}, m_body{body}, m_nodes{rec.vector(1)}, m_ranges{rec.vector(2)},
  m_rows{rec.scalar<int64_t>(0, 0)}
{
  auto comp = rec.table(3);
  m_unsupported = rec.vector(4).length();
  if (comp) {
    m_codec = comp.scalar<int8_t>(0, 0);
    m_unsupported |= comp.scalar<int8_t>(1, 0) != 0 ||
      (m_codec != Compression::Lz4 && m_codec != Compression::Zstd);
  }
}

Result<> BodyReader::verify(unsigned columns, unsigned buffers) const
{
  if (m_unsupported)
    return error(Error::Unsupported, "IPC record", "compression or variadic layout");
  if (m_rows < 0 || m_nodes.length() != columns || m_ranges.length() != buffers)
    return error(Error::Invalid, "IPC record", "row, node or buffer count");
  uint64_t end = 0;
  for (unsigned i = 0; i < buffers; ++i) {
    auto p = m_ranges.data() + (uint64_t(i)<<4);
    auto offset = Zfb::read<int64_t>(p);
    auto length = Zfb::read<int64_t>(p + 8);
    if (offset < 0 || (offset & 7) || length < 0 || uint64_t(offset) < end ||
	!range(m_body.length(), offset, length))
      return error(Error::Invalid, "IPC record", "buffer range", i);
    end = uint64_t(offset) + length;
  }
  return {};
}

Result<uint64_t> BodyReader::nulls(unsigned column) const
{
  auto p = m_nodes.data() + (uint64_t(column)<<4);
  int64_t nulls = Zfb::read<int64_t>(p + 8);
  if (Zfb::read<int64_t>(p) != m_rows || nulls < 0 || nulls > m_rows)
    return error(Error::Invalid, "IPC record", "field node", column);
  return uint64_t(nulls);
}

Result<Buffer> BodyReader::buffer(
  uint64_t minimum, uint64_t maximum, unsigned align, unsigned heap)
{
  auto i = m_next++;
  auto p = m_ranges.data() + (uint64_t(i)<<4);
  auto bytes = subspan(m_body, Zfb::read<int64_t>(p), Zfb::read<int64_t>(p + 8));
  if (m_codec >= 0 && bytes) {
    if (bytes.length() <= 8)
      return error(Error::Invalid, "IPC buffer", "compression prefix", i);
    auto len = Zfb::read<int64_t>(bytes.data());
    bytes = subspan(bytes, 8, bytes.length() - 8);
    if (len != -1) {
      if (len < 0 || uint64_t(len) < minimum || uint64_t(len) > maximum ||
	  uint64_t(len) > UINT32_MAX || bytes.length() > UINT32_MAX ||
	  uint64_t(len) > m_codecs.limit() || bytes.length() > m_codecs.limit())
	return error(Error::Invalid, "IPC buffer", "decoded size", i);
      auto found = m_codecs.get(m_codec);
      if (found.is<ZeException>()) return found.p<ZeException>();
      auto codec = found.p<Zcomp::Codec *>();
      auto bound = codec->decompressLen(bytes);
      if (bound < len)
	return error(Error::Codec, "IPC decompress", "invalid frame or bound", i);
      auto dst = allocate(heap, len);
      if (codec->decompress(dst.bytes, bytes) != len)
	return error(Error::Codec, "IPC decompress", "frame length mismatch", i);
      return dst.view();
    }
  }
  // Plain IPC descriptors may include alignment padding up to 64 bytes.
  if (m_codec < 0 && bytes.length() > maximum && !(bytes.length() & 7) &&
      bytes.length() <= ((maximum + 63) & ~uint64_t(63)))
    bytes = subspan(bytes, 0, maximum);
  if (bytes.length() < minimum || bytes.length() > maximum)
    return error(Error::Invalid, "IPC buffer", "buffer size", i);
  if (bytes && uintptr_t(bytes.data())%align) return copy(heap, bytes);
  return Buffer{bytes};
}

Result<> append(Wire::Body &body, Codecs &codecs, ZuBSpan bytes)
{
  uint64_t offset = body.bytes.length();
  uint64_t size = bytes.length();
  if (!size) {
    body.ranges.push(Wire::Range{int64_t(offset), 0});
    return {};
  }
  if (offset > INT64_MAX - 15 || size > INT64_MAX - offset - 15)
    return error(Error::Overflow, "IPC write", "body extent");
  if (body.codec >= 0) {
    if (size > codecs.limit())
      return error(Error::Overflow, "IPC compress", "input size", body.ranges.length());
    auto found = codecs.get(body.codec);
    if (found.is<ZeException>()) return found.p<ZeException>();
    auto codec = found.p<Zcomp::Codec *>();
    auto bound = codec->compressLen(size);
    if (bound <= 0 || uint64_t(bound) > codecs.limit() || bound > INT64_MAX - offset - 15)
      return error(Error::Overflow, "IPC compress", "output bound", body.ranges.length());
    body.bytes.length(offset + 8 + bound);
    auto data = body.bytes.data() + offset;
    auto actual = codec->compress({data + 8, uint64_t(bound)}, bytes);
    if (actual < 0 || actual > bound)
      return error(Error::Codec, "IPC compress", "frame encoding", body.ranges.length());
    if (uint64_t(actual) < size) {
      Zfb::write<int64_t>(data, size);
      size = actual;
    } else {
      body.bytes.length(offset + 8 + size);
      data = body.bytes.data() + offset;
      Zfb::write<int64_t>(data, -1);
      memcpy(data + 8, bytes.data(), size);
    }
    size += 8;
  } else {
    body.bytes.append(bytes.data(), size);
  }
  auto padded = Wire::padded(size);
  body.bytes.length(offset + padded);
  memset(body.bytes.data() + offset + size, 0, padded - size);
  body.ranges.push(Wire::Range{int64_t(offset), int64_t(size)});
  return {};
}

} // ZdfArrow
