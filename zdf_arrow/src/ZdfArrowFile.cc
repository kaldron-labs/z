//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZmAtomic.hh>

#include <zof/ZiFile.hh>

#include "ZdfArrowStream.hh"

namespace ZdfArrow {

static constexpr char magic[] = "ARROW1";
static ZmAtomic<uint64_t> mappingBytes;

uint64_t mappedBytes()
{
  return mappingBytes.load_();
}

class Mapping : public ZmHeap<Mapping>, public ZmPolymorph {
friend inline ZuStringT<"ZdfArrow.IPC"> ZmHeapID(Mapping *);

public:
  ~Mapping() {
    if (m_file.addr()) {
      mappingBytes -= m_file.mmapLength();
      m_file.close();
    }
  }

  Result<ZuBSpan> open(const Zi::Path &path, uint64_t length) {
    if (!length || length > INT64_MAX || length > SIZE_MAX)
      return error(Error::Invalid, "IPC mmap", "published extent");
    if (m_file.mmap(path, ZiFile::ReadOnly, length) != Zi::OK)
      return ZeEXCEPT(Error, "ZdfArrow mmap", m_file.error());
    mappingBytes += length;
    auto stat = m_file.fstat();
    auto size = stat.size();
    if (size < 0) return ZeEXCEPT(Error, "ZdfArrow mmap stat", stat.error());
    if (uint64_t(size) < length)
      return error(Error::Invalid, "IPC mmap", "published extent exceeds file");
    return m_file.cspan();
  }

private:
  ZiMMapFile	m_file;
};

struct FileBlock {
  Wire::Frame	frame;
  ZuBSpan	body;
};

static Result<FileBlock> fileBlock(ZuBSpan file, const Wire::Block &block, int kind)
{
  auto extent = uint64_t(block.metadata) + block.body;
  auto region = subspan(file, block.offset, extent);
  auto length = Wire::prefix(region);
  if (length.is<ZeException>()) return length.p<ZeException>();
  if (!length.p<uint64_t>() || length.p<uint64_t>() + 8 != uint64_t(block.metadata))
    return error(Error::Invalid, "IPC file block", "metadata extent", block.offset);
  auto msg = Wire::frame(subspan(region, 8, block.metadata - 8));
  if (msg.is<ZeException>()) return msg.p<ZeException>();
  auto frame = msg.p<Wire::Frame>();
  if (frame.kind != kind || frame.body != uint64_t(block.body))
    return error(Error::Invalid, "IPC file block", "message type or body extent", block.offset);
  return FileBlock{frame, subspan(region, block.metadata, block.body)};
}

static Result<Wire::Blocks> blocks(Zfb::VectorView vector, uint64_t start, uint64_t end)
{
  Wire::Blocks out;
  out.size(vector.length());
  for (unsigned i = 0; i < vector.length(); ++i) {
    auto p = vector.data() + uint64_t(i)*24;
    Wire::Block b{Zfb::read<int64_t>(p), Zfb::read<int32_t>(p + 8), Zfb::read<int64_t>(p + 16)};
    if (b.offset < 0 || uint64_t(b.offset) < start || (b.offset & 7) ||
	b.metadata <= 8 || (b.metadata & 7) || b.body < 0 || (b.body & 7) ||
	!range(end, b.offset, uint64_t(b.metadata) + b.body))
      return error(Error::Invalid, "IPC footer", "block extent", i);
    out.push(b);
  }
  return ZuMv(out);
}

static bool sameWireFields(Wire::Table a, Wire::Table b, const Wire::Binding &binding)
{
  auto left = a.vector(1), right = b.vector(1);
  for (unsigned i = 0; i < left.length(); ++i) {
    Wire::Table x{left.object(i)}, y{right.object(i)};
    if (x.scalar<uint8_t>(1, 0) != y.scalar<uint8_t>(1, 0)) return false;
    auto tag = binding.fields[i].tag;
    if (tag == Wire::Type::Timestamp &&
	x.table(3).vector(1).string() != y.table(3).vector(1).string()) return false;
    if (tag == Wire::Type::Decimal &&
	x.table(3).scalar<int32_t>(0, 0) != y.table(3).scalar<int32_t>(0, 0)) return false;
  }
  return true;
}

class FileReader::Impl : public ZmHeap<Impl>, public ZmObject {
friend inline ZuStringT<"ZdfArrow.IPC"> ZmHeapID(Impl *);

public:
  explicit Impl(Options options) : m_codecs{ZuMv(options)} { }
  Result<> open(Buffer owner);
  Metadata metadata() const {
    return m_binding.schema ? m_binding.schema->view() : Metadata{};
  }
  uint64_t batches() const { return m_records.length(); }
  const Zdf::TblIOContext &context() const { return m_context; }
  Result<> read(uint64_t index, BatchFn batch, ViewFn view);
  void close();

private:
  Codecs		m_codecs;
  Buffer		m_file;
  Wire::Binding		m_binding;
  Wire::Blocks		m_records;
  Zdf::TblIOContext	m_context;
};

Result<> FileReader::Impl::open(Buffer owner)
{
  if (m_binding.schema) return error(Error::Invalid, "IPC file", "already open");
  if (owner.borrowed()) return error(Error::Invalid, "IPC file", "no backing owner");
  auto file = owner.bytes();
  auto n = file.length();
  if (n < 26 || memcmp(file.data(), magic, 6) || memcmp(file.data() + n - 6, magic, 6))
    return error(Error::Invalid, "IPC file", "magic or extent");
  auto size = Zfb::read<int32_t>(file.data() + n - 10);
  if (size <= 0 || uint64_t(size) > n - 26)
    return error(Error::Invalid, "IPC file", "footer extent");
  auto footerAt = n - 10 - size;
  auto footer = subspan(file, footerAt, size);
  if (!Zfb::verify<Wire::Footer>(footer))
    return error(Error::Invalid, "IPC file", "footer metadata");
  auto root = Zfb::root(footer);
  if (root.scalar<int16_t>(0, 0) != 4)
    return error(Error::Unsupported, "IPC file", "metadata version");
  auto footerSchema = root.table(1);
  auto bound = Wire::bind(footerSchema);
  if (bound.is<ZeException>()) return bound.p<ZeException>();
  auto binding = ZuMv(bound.p<Wire::Binding>());

  auto prefix = Wire::prefix(subspan(file, 8, footerAt - 8));
  if (prefix.is<ZeException>()) return prefix.p<ZeException>();
  uint64_t meta = prefix.p<uint64_t>();
  if (!meta || meta > footerAt - 16)
    return error(Error::Invalid, "IPC file", "leading schema extent");
  auto frame = Wire::frame(subspan(file, 16, meta));
  if (frame.is<ZeException>()) return frame.p<ZeException>();
  if (frame.p<Wire::Frame>().kind != Wire::Kind::Schema)
    return error(Error::Invalid, "IPC file", "missing leading schema");
  auto leadingSchema = frame.p<Wire::Frame>().header;
  auto leading = Wire::bind(leadingSchema);
  if (leading.is<ZeException>()) return leading.p<ZeException>();
  if (!Wire::sameSchema(binding, leading.p<Wire::Binding>()) ||
      !sameWireFields(footerSchema, leadingSchema, binding))
    return error(Error::Invalid, "IPC file", "footer schema mismatch");

  auto dictBlocks = blocks(root.vector(2), 16 + meta, footerAt);
  if (dictBlocks.is<ZeException>()) return dictBlocks.p<ZeException>();
  auto recBlocks = blocks(root.vector(3), 16 + meta, footerAt);
  if (recBlocks.is<ZeException>()) return recBlocks.p<ZeException>();
  for (const auto &block : dictBlocks.p<Wire::Blocks>()) {
    auto entry = fileBlock(file, block, Wire::Kind::Dictionary);
    if (entry.is<ZeException>()) return entry.p<ZeException>();
    const auto &decoded = entry.p<FileBlock>();
    auto ok = dictionary(binding, decoded.frame.header, decoded.body, m_codecs, true);
    if (ok.is<ZeException>()) return ok;
  }
  m_file = ZuMv(owner);
  m_binding = ZuMv(binding);
  m_records = ZuMv(recBlocks.p<Wire::Blocks>());
  m_context = {};
  return {};
}

Result<> FileReader::Impl::read(uint64_t index, BatchFn batch, ViewFn view)
{
  if (index >= m_records.length())
    return error(Error::Invalid, "IPC file read", "batch index", index);
  auto file = m_file; // A callback may close the reader.
  auto block = fileBlock(file.bytes(), m_records[index], Wire::Kind::Record);
  if (block.is<ZeException>()) {
    if (!m_context.error.type()) m_context.error = block.p<ZeException>();
    return block.p<ZeException>();
  }
  const auto &entry = block.p<FileBlock>();
  auto metadata = m_binding.schema; // Pin through inline close during native delivery.
  auto decoded = record(m_binding, entry.frame.header,
    entry.body, m_codecs, m_context, ZuMv(batch), ZuMv(view));
  if (decoded.is<ZeException>()) {
    if (!m_context.error.type()) m_context.error = decoded.p<ZeException>();
    return decoded.p<ZeException>();
  }
  return {};
}

void FileReader::Impl::close()
{
  m_binding = {};
  m_records = {};
  m_file = {};
}

FileReader::FileReader(Options options) : m_impl{new Impl{ZuMv(options)}} { }
FileReader::~FileReader() = default;

Result<> FileReader::open(Buffer file) { return m_impl->open(ZuMv(file)); }

Result<> FileReader::open(const Zi::Path &path, uint64_t length)
{
  ZmRef<Mapping> owner = new Mapping;
  auto mapped = owner->open(path, length);
  if (mapped.is<ZeException>()) return mapped.p<ZeException>();
  return m_impl->open(Buffer{mapped.p<ZuBSpan>(), ZuMv(owner)});
}

Metadata FileReader::metadata() const { return m_impl->metadata(); }
uint64_t FileReader::batches() const { return m_impl->batches(); }
const Zdf::TblIOContext &FileReader::context() const { return m_impl->context(); }

Result<> FileReader::read(uint64_t index, BatchFn batch)
{
  auto impl = m_impl;
  return impl->read(index, ZuMv(batch), {});
}

Result<> FileReader::read(uint64_t index, ViewFn view)
{
  auto impl = m_impl;
  return impl->read(index, {}, ZuMv(view));
}

void FileReader::close() { m_impl->close(); }

FileWriter::FileWriter(OutputFn output, Options options) :
  m_impl{new Detail::Writer{ZuMv(output), ZuMv(options), true}} { }

FileWriter::~FileWriter() { m_impl->cancel(); }

const Zdf::TblIOContext &FileWriter::context() const { return m_impl->context(); }

Result<> FileWriter::open(
  const Zdf::Table &layout, Metadata metadata, int compression, DoneFn done)
{
  auto impl = m_impl;
  return impl->open(layout, metadata, compression, ZuMv(done));
}

Result<> FileWriter::write(
  ZmRef<const Zdf::Table> batch, DoneFn done, ZuSpan<const unsigned> resets)
{
  auto impl = m_impl;
  return impl->write(ZuMv(batch), ZuMv(done), resets);
}

Result<> FileWriter::finish(DoneFn done)
{
  auto impl = m_impl;
  return impl->finish(ZuMv(done));
}

void FileWriter::cancel()
{
  auto impl = m_impl;
  impl->cancel();
}

} // ZdfArrow
