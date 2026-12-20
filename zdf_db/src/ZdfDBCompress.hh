//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Compile this header with -fwrapv for signed predictor arithmetic.
// Zdf exports the flag through CMake and pkg-config.

// series compression for int128_t
// - byte-aligned
// - signed data
// - Huffman-coded length prefix, with separate histograms for raw integers
//   and scale-18 decimal mantissas
// - single-byte RLE
// - efficient random-access (seeking) and interpolation searching
// - little-endian (to align with common architectures)
// - composable Encoders and Decoders providing:
//   - absolute, delta (first derivative), delta-of-delta (second derivative)

// series compression for double (64bit IEEE floating point)
// - Chimp algorithm (https://vldb.org/pvldb/vol15/p3058-liakos.pdf)
// - improved from Gorilla (https://www.vldb.org/pvldb/vol8/p1816-teller.pdf)
// - Gorilla originated at Facebook and is used in TimescaleDB, InfluxDB, ...

#ifndef ZdfDBCompress_HH
#define ZdfDBCompress_HH

#ifndef ZdfDBLib_HH
#include <zof/ZdfDBLib.hh>
#endif

#include <string.h>

#include <zof/ZuInt.hh>
#include <zof/ZuByteSwap.hh>
#include <zof/ZuIntrin.hh>
#include <zof/ZuBitStream.hh>

#include <zof/ZmAssert.hh>

namespace ZdfDB {


// IntHistogram is optimized to compress typical integer frequency distributions,
// assuming an S curve where most values are small, with the frequency dropping
// between 32 and 80 bits, and very few values above that magnitude
struct IntHistogram {
  static constexpr unsigned bits[] = { 5, 12, 19, 34, 57, 88, 128 };
};

// DecimalHistogram is optimized to compress typical decimal fractional
// frequency distributions with a fixed 10^18 multiplier, assuming a
// left-skewed normal distribution where most values lie between
// roughy 0.0001 and 10^6 (2^51 to 2^88 mantissa magnitude)
struct DecimalHistogram {
  static constexpr unsigned bits[] = { 5, 36, 51, 58, 65, 88, 128 };
};

template <typename Histogram> class IntEncoder_;

template <typename Histogram>
class IntDecoder_ {
public:
  using Encoder = IntEncoder_<Histogram>;
  using Value = int128_t;

  IntDecoder_() = default;
  IntDecoder_(const IntDecoder_ &) = default;
  IntDecoder_ &operator =(const IntDecoder_ &) = default;
  IntDecoder_(IntDecoder_ &&) = default;
  IntDecoder_ &operator =(IntDecoder_ &&) = default;

  IntDecoder_(const uint8_t *start, const uint8_t *end) :
    m_pos{start}, m_end{end} { }

  bool operator !() const { return !m_pos; }
  ZuOpBool

  const uint8_t *pos() const { return m_pos; }
  const uint8_t *end() const { return m_end; }
  unsigned offset() const { return m_offset; }

  // seek forward
  bool seek(unsigned offset) {
    while (offset) {
      if (m_rle) {
	if (m_rle >= offset) {
	  m_offset += offset;
	  m_rle -= offset;
	  return true;
	}
	m_offset += m_rle;
	offset -= m_rle;
	m_rle = 0;
      } else {
	if (!read_(nullptr)) return false;
	++m_offset;
	--offset;
      }
    }
    return true;
  }

  // seek forward, informing upper layer of skipped values
  // l(int128_t value, unsigned offset)
  template <typename L>
  bool seek(unsigned offset, L &&l) {
    while (offset) {
      int128_t value;
      if (m_rle) {
	value = m_prev;
      } else {
	if (!read_(&value)) return false;
	++m_rle;
      }
      if (m_rle >= offset) {
	l(value, offset);
	m_offset += offset;
	m_rle -= offset;
	return true;
      }
      l(value, m_rle);
      m_offset += m_rle;
      offset -= m_rle;
      m_rle = 0;
    }
    return true;
  }

  // search forward for a value
  // l(int128_t value, unsigned runlength) -> unsigned skip
  // search ends when skip < runlength
  template <typename L>
  bool search(L &&l) {
    unsigned skip;
    if (m_rle) {
      skip = l(m_prev, m_rle);
      m_offset += skip;
      if (m_rle -= skip) return true;
    }
    int128_t value;
    for (;;) {
      auto prev = *this;
      if (!read_(&value)) return false;
      skip = l(value, m_rle + 1);
      if (!skip) {
	*this = prev;
	return true;
      }
      ++m_offset;
      --skip;
      if (m_rle) {
	if (!skip) return true;
	m_offset += skip;
	if (m_rle -= skip) return true;
      }
    }
  }

  bool read(int128_t &value) {
    if (m_rle) {
      ++m_offset;
      --m_rle;
      value = m_prev;
      return true;
    }
    if (read_(&value)) {
      ++m_offset;
      return true;
    }
    return false;
  }

  // same as read(), but discards value
  bool skip() {
    if (m_rle) {
      ++m_offset;
      --m_rle;
      return true;
    }
    if (read_(nullptr)) {
      ++m_offset;
      return true;
    }
    return false;
  }

  void extend(const uint8_t *end) {
    m_end = end;
    if (m_run) {
      unsigned count = *m_run;
      m_rle += count - m_runCount;
      m_runCount = count;
    }
  }

private:
  bool read_(int128_t *out) {
  again:
    if (ZuUnlikely(!m_pos || m_pos >= m_end)) return false;
    unsigned byte = *m_pos;
    if (byte & 0x80) {
      ++m_pos;
      if (byte == 0x80) {				// reset
	m_prev = 0;
	m_run = nullptr;
	goto again;
      } else {
	m_run = m_pos - 1;
	m_runCount = byte;
	m_rle = (byte & 0x7f) - 1;
	if (out) *out = m_prev;
	return true;
      }
    }
    uint128_t value;
    bool ok;
    if (!(byte & 0x20))
      ok = readPayload<0>(byte, value);
    else if ((byte & 0x30) == 0x20)
      ok = readPayload<1>(byte, value);
    else if ((byte & 0x38) == 0x30)
      ok = readPayload<2>(byte, value);
    else if ((byte & 0x3c) == 0x38)
      ok = readPayload<3>(byte, value);
    else if ((byte & 0x3e) == 0x3c)
      ok = readPayload<4>(byte, value);
    else if ((byte & 0x3f) == 0x3e)
      ok = readPayload<5>(byte, value);
    else
      ok = readPayload<6>(byte, value);
    if (ZuUnlikely(!ok)) return false;
    if (byte & 0x40) value = ~value;
    m_run = nullptr;
    m_prev = value;
    if (out) *out = value;
    return true;
  }

  template <unsigned Code>
  bool readPayload(unsigned byte, uint128_t &value) {
    enum { Bytes = Histogram::bits[Code]>>3, HeadBits = Histogram::bits[Code] & 7 };
    if constexpr (Bytes)
      if (m_end - m_pos <= Bytes) return false;
    value = byte & ((1u<<HeadBits) - 1);
    if constexpr (Bytes) {
      ZuLittleEndian<uint128_t> payload{};
      memcpy(&payload, m_pos + 1, Bytes);
      value |= uint128_t(payload)<<HeadBits;
    }
    m_pos += 1 + Bytes;
    return true;
  }

private:
  const uint8_t	*m_pos = nullptr;
  const uint8_t	*m_end = nullptr;
  int128_t	m_prev = 0;
  const uint8_t	*m_run = nullptr;
  unsigned	m_runCount = 0;
  unsigned	m_rle = 0;
  unsigned	m_offset = 0;
};

template <typename Histogram>
class IntEncoder_ {
  IntEncoder_(const IntEncoder_ &) = delete;
  IntEncoder_ &operator =(const IntEncoder_ &) = delete;

public:
  using Decoder = IntDecoder_<Histogram>;

  IntEncoder_(uint8_t *start, uint8_t *end) : m_pos{start}, m_end{end} { }

  IntEncoder_() { }
  IntEncoder_(IntEncoder_ &&w) :
    m_pos{w.m_pos}, m_end{w.m_end},
    m_prev{w.m_prev}, m_rle{w.m_rle}, m_offset{w.m_offset}
  {
    w.m_pos = nullptr;
    w.m_end = nullptr;
    w.m_rle = nullptr;
    w.m_prev = 0;
    w.m_offset = 0;
  }
  IntEncoder_ &operator =(IntEncoder_ &&w) {
    if (ZuLikely(this != &w)) {
      this->~IntEncoder_(); // nop
      new (this) IntEncoder_{ZuMv(w)};
    }
    return *this;
  }
  ~IntEncoder_() = default;

  // An encoder can be constructed from a completed decoder in order
  // to append to an existing buffer; a reset sentinel code (0x80) is
  // written so that decoders reset their "previous value" to zero,
  // ensuring that any initial RLE of zero is processed correctly
  IntEncoder_(const Decoder &decoder, uint8_t *end) :
    m_pos{const_cast<uint8_t *>(decoder.pos())}, m_end{end},
    m_offset{decoder.offset()}
  {
    if (m_pos && m_pos < m_end)
      *m_pos++ = 0x80; // reset
    else
      m_pos = nullptr;
  }

  uint8_t *pos() const { return m_pos; }
  uint8_t *end() const { return m_end; }
  unsigned offset() const { return m_offset; }

  bool operator !() const { return !m_pos; }
  ZuOpBool

  bool write(int128_t value_) {
    if (ZuUnlikely(!m_pos)) return false;
    if (ZuLikely(value_ == m_prev)) {
      if (m_rle) {
	if (++*m_rle == 0xff) m_rle = nullptr; // prevent run-length overrun
	++m_offset;
	return true;
      }
      if (m_pos >= m_end) return false;
      *(m_rle = m_pos++) = 0x81;
      ++m_offset;
      return true;
    }
    unsigned negative = value_ < 0 ? 0x40 : 0;
    uint128_t magnitude = negative ? ~value_ : value_;
    static constexpr Codes codes{};
    // Zero fits the shortest form and clz requires a nonzero operand.
    bool ok;
    switch (codes.byCLZ[ZuIntrin::clz(magnitude | 1)]) {
      case 0: ok = writePayload<0>(negative, magnitude); break;
      case 1: ok = writePayload<1>(negative | 0x20, magnitude); break;
      case 2: ok = writePayload<2>(negative | 0x30, magnitude); break;
      case 3: ok = writePayload<3>(negative | 0x38, magnitude); break;
      case 4: ok = writePayload<4>(negative | 0x3c, magnitude); break;
      case 5: ok = writePayload<5>(negative | 0x3e, magnitude); break;
      case 6: ok = writePayload<6>(negative | 0x3f, magnitude); break;
      default: ZuUnreachable();
    }
    if (ZuUnlikely(!ok)) return false;
    m_rle = nullptr;
    m_prev = value_;
    ++m_offset;
    return true;
  }

  int128_t last() const { return m_prev; }

  void finish() { }

private:
  struct Codes {
    uint8_t	byCLZ[128];

    constexpr Codes() {
      for (unsigned bits = 1, code = 0; bits <= 128; ++bits) {
	if (bits > Histogram::bits[code]) ++code;
	byCLZ[128 - bits] = code;
      }
    }
  };

  template <unsigned Code>
  bool writePayload(unsigned byte, uint128_t value) {
    enum { Bytes = Histogram::bits[Code]>>3, HeadBits = Histogram::bits[Code] & 7 };
    if (m_end - m_pos <= Bytes) return false;
    *m_pos++ = byte | (unsigned(value) & ((1u<<HeadBits) - 1));
    if constexpr (Bytes) {
      ZuLittleEndian<uint128_t> payload = value>>HeadBits;
      memcpy(m_pos, &payload, Bytes);
      m_pos += Bytes;
    }
    return true;
  }

private:
  uint8_t	*m_pos =nullptr;
  uint8_t	*m_end =nullptr;
  int128_t	m_prev = 0;
  uint8_t	*m_rle = nullptr;
  unsigned	m_offset = 0;
};

using IntDecoder = IntDecoder_<IntHistogram>;
using IntEncoder = IntDecoder::Encoder;
using DecimalDecoder = IntDecoder_<DecimalHistogram>;
using DecimalEncoder = DecimalDecoder::Encoder;

template <typename Base = IntEncoder> class DeltaEncoder;

// Base::seek and Base::search must consume each visitor before returning.
template <typename Base = IntDecoder>
class DeltaDecoder : public Base {
  ZuAssert((ZuIsSame<typename Base::Value, int128_t>{}));

public:
  using Encoder = DeltaEncoder<typename Base::Encoder>;

  DeltaDecoder() : Base{} { }
  DeltaDecoder(const DeltaDecoder &) = default;
  DeltaDecoder &operator =(const DeltaDecoder &) = default;
  DeltaDecoder(DeltaDecoder &&) = default;
  DeltaDecoder &operator =(DeltaDecoder &&) = default;

  DeltaDecoder(const uint8_t *start, const uint8_t *end) :
    Base{start, end} { }

  // seek forward
  bool seek(unsigned offset) {
    return Base::seek(offset,
      [this](int128_t skip, unsigned rle) {
	m_base += skip * rle;
      });
  }

  // seek forward
  template <typename L>
  bool seek(unsigned offset, L &&l) {
    return Base::seek(offset,
      [this, &l](int128_t skip, unsigned rle) {
	for (unsigned i = 0; i < rle; i++)
	  l(m_base += skip, 1);
      });
  }

  // search forward
  template <typename L>
  bool search(L &&l) {
    return Base::search(
      [this, &l](int128_t skip, unsigned rle) {
	int128_t value;
	for (unsigned i = 0; i < rle; i++) {
	  value = m_base + skip;
	  if (!l(value, 1)) return i;
	  m_base = value;
	}
	return rle;
      });
  }

  bool read(int128_t &value_) {
    int128_t value;
    if (ZuUnlikely(!Base::read(value))) return false;
    value_ = (m_base += value);
    return true;
  }

  // Discard one value while advancing every predictor.
  bool skip() { return seek(1); }

  int128_t base() const { return m_base; }

private:
  int128_t		m_base = 0;
};

template <typename Base>
class DeltaEncoder : public Base {
  DeltaEncoder(const DeltaEncoder &) = delete;
  DeltaEncoder &operator =(const DeltaEncoder &) = delete;

public:
  using Decoder = DeltaDecoder<typename Base::Decoder>;

  DeltaEncoder(uint8_t *start, uint8_t *end) : Base{start, end} { }

  DeltaEncoder() { }
  DeltaEncoder(DeltaEncoder &&w) : Base{static_cast<Base &&>(w)}, m_base{w.m_base} {
    w.m_base = 0;
  }
  DeltaEncoder &operator =(DeltaEncoder &&w) {
    if (ZuLikely(this != &w)) {
      this->~DeltaEncoder(); // nop
      new (this) DeltaEncoder{ZuMv(w)};
    }
    return *this;
  }

  DeltaEncoder(const Decoder &decoder, uint8_t *end) :
    Base{decoder, end}, m_base{decoder.base()} { }

  bool write(int128_t value) {
    int128_t delta = value - m_base;
    if (ZuUnlikely(!Base::write(delta))) return false;
    m_base = value;
    return true;
  }

  int128_t last() const { return m_base; }

private:
  int128_t	m_base = 0;
};

using BitReader = ZuBitStream::LE::Reader;

class FloatEncoder;

class FloatDecoder : public BitReader {
public:
  using Encoder = FloatEncoder;
  using Value = double;

  ZuAssert(sizeof(Value) == 8); // sanity check

  FloatDecoder() = default;
  FloatDecoder(const FloatDecoder &) = default;
  FloatDecoder &operator =(const FloatDecoder &) = default;
  FloatDecoder(FloatDecoder &&) = default;
  FloatDecoder &operator =(FloatDecoder &&) = default;

  FloatDecoder(const uint8_t *start, const uint8_t *end) :
    BitReader{start, end} { }

  unsigned offset() const { return m_offset; }
  bool resetRead() const { return m_reset; }

  // seek forward
  bool seek(unsigned offset) {
    while (offset) {
      auto context = save();
      if (!read_(nullptr)) {
	load(context);
	return false;
      }
      ++m_offset;
      --offset;
    }
    return true;
  }

  // seek forward, informing upper layer of skipped values
  // l(int64_t value, unsigned offset)
  template <typename L>
  bool seek(unsigned offset, L &&l) {
    while (offset) {
      double value;
      auto context = save();
      if (!read_(&value)) {
	load(context);
	return false;
      }
      ZuFwd<L>(l)(value, 1);
      ++m_offset;
      --offset;
    }
    return true;
  }

  // search forward for a value
  // - l(double value, unsigned offset) -> unsigned skipped
  // - search ends when skipped < offset
  template <typename L>
  bool search(L &&l) {
    double value;
    for (;;) {
      auto context = save();
      auto xcontext = ZuTuple<uint64_t, unsigned>{m_prev, m_prevLZ};
      if (!read_(&value)) {
	load(context);
	return false;
      }
      if (!ZuFwd<L>(l)(value, 1)) {
	load(context);
	m_prev = xcontext.p<0>();
	m_prevLZ = xcontext.p<1>();
	return true;
      }
      ++m_offset;
    }
  }

  bool read(double &value) {
    auto context = save();
    if (!read_(&value)) {
      load(context);
      return false;
    }
    ++m_offset;
    return true;
  }

  // same as read(), but discards value
  bool skip() {
    auto context = save();
    if (!read_(nullptr)) {
      load(context);
      return false;
    }
    ++m_offset;
    return true;
  }

private:
  // Note: read_() does not mutate m_prev or m_prevLZ on failure
  // - care is taken to prevent buffer overrun
  // - attempts to read beyond the end of the buffer will fail
  // - rewinding a failed read_() only requires the caller to restore
  //   the underlying BitReader state
  // - rewinding a *successful* read_() requires the caller to restore
  //   both the BitReader state, m_prev and m_prevLZ
  bool read_(double *out) {
    static uint8_t lzmap[] = { 0, 8, 12, 16, 18, 20, 22, 24 };

    auto prev = m_prev;
    auto prevLZ = m_prevLZ;
    bool reset = false;
  again:
    if (ZuUnlikely(!avail<2>())) return false;
    uint64_t value;
    switch (in<2>()) {
      case 0:
	value = 0;
	break;
      case 1: {
	if (ZuUnlikely(!avail<9>())) return false;
	unsigned lz = lzmap[in<3>()];
	unsigned sb = in<6>();
	if (!sb) {
	  prev = 0;
	  prevLZ = 0;
	  reset = true;
	  goto again;
	}
	if (ZuUnlikely(!avail(sb))) return false;
	value = in(sb)<<(64 - sb - lz);
	prevLZ = lz;
      } break;
      case 2: {
	unsigned sb = 64 - prevLZ;
	if (ZuUnlikely(!avail(sb))) return false;
	value = in(sb);
      } break;
      case 3: {
	if (ZuUnlikely(!avail<3>())) return false;
	unsigned lz = lzmap[in<3>()];
	unsigned sb = 64 - lz;
	if (ZuUnlikely(!avail(sb))) return false;
	value = in(sb);
	prevLZ = lz;
      } break;
    }
    value ^= prev;
    m_prev = value;
    m_prevLZ = prevLZ;
    m_reset = reset;
    if (out) *out = ZuPun<uint64_t, double>(value).out;
    return true;
  }

private:
  uint64_t	m_prev = 0;
  unsigned	m_prevLZ = 0;	// previous LZ
  unsigned	m_offset = 0;
  bool		m_reset = false;
};

using BitWriter = ZuBitStream::LE::Writer;

class FloatEncoder : public BitWriter {
  FloatEncoder(const FloatEncoder &) = delete;
  FloatEncoder &operator =(const FloatEncoder &) = delete;

public:
  using Decoder = FloatDecoder;

  FloatEncoder(uint8_t *start, uint8_t *end) : BitWriter{start, end} { }

  FloatEncoder() { }
  FloatEncoder(FloatEncoder &&w) :
    BitWriter{ZuMv(w)},
    m_prev{w.m_prev}, m_prevLZ{w.m_prevLZ}, m_offset{w.m_offset}
  {
    w.m_prev = 0;
    w.m_prevLZ = 0;
    w.m_offset = 0;
  }
  FloatEncoder &operator =(FloatEncoder &&w) {
    if (ZuLikely(this != &w)) {
      this->~FloatEncoder(); // nop
      new (this) FloatEncoder{ZuMv(w)};
    }
    return *this;
  }

  FloatEncoder(const Decoder &decoder, uint8_t *end) :
    BitWriter{decoder, end},
    m_offset{decoder.offset()}
  {
    ZmAssert(pos() + 2 < end);
    out(1, 11); // reset
  }

  unsigned offset() const { return m_offset; }

public:
  bool reset() {
    if (!avail<11>()) return false;
    out(1, 11);
    m_prev = 0;
    m_prevLZ = 0;
    return true;
  }

  bool write(double in) {
    static uint8_t lzround[] = {
      0, 0, 0, 0, 0, 0, 0, 0,
      8, 8, 8, 8, 12, 12, 12, 12,
      16, 16, 18, 18, 20, 20, 22, 22,
      24, 24, 24, 24, 24, 24, 24, 24,
      24, 24, 24, 24, 24, 24, 24, 24,
      24, 24, 24, 24, 24, 24, 24, 24,
      24, 24, 24, 24, 24, 24, 24, 24,
      24, 24, 24, 24, 24, 24, 24, 24
    };
    static uint8_t lzmap[] = {
      0, 0, 0, 0, 0, 0, 0, 0,
      1, 1, 1, 1, 2, 2, 2, 2,
      3, 3, 4, 4, 5, 5, 6, 6,
      7
    };

    auto value = ZuPun<double, uint64_t>(in).out;
    value ^= m_prev;
    if (ZuUnlikely(!value)) {
      if (ZuUnlikely(!this->avail<2>())) return false;
      out<2>(0);
      ++m_offset;
      return true;
    }
    unsigned lz = lzround[ZuIntrin::clz(value)];
    unsigned tz = ZuIntrin::ctz(value);
    if (tz > 6) {
      unsigned sb = 64 - lz - tz;
      if (ZuUnlikely(!this->avail(sb + 11))) return false;
      out((uint64_t(sb)<<5) | (lzmap[lz]<<2) | 1, 11);
      out(value>>tz, sb);
      m_prevLZ = lz;
    } else if (lz == m_prevLZ) {
      unsigned sb = 64 - lz;
      if (ZuUnlikely(!this->avail(sb + 2))) return false;
      out<2>(2);
      out(value, sb);
    } else {
      unsigned sb = 64 - lz;
      if (ZuUnlikely(!this->avail(sb + 5))) return false;
      out<5>((lzmap[lz]<<2) | 3);
      out(value, sb);
      m_prevLZ = lz;
    }
    m_prev ^= value;
    ++m_offset;
    return true;
  }

  double last() const {
    return ZuPun<uint64_t, double>(m_prev).out;
  }

  void finish() {
    if (avail<2>()) out<2>(1); // ensure decoder terminates
    BitWriter::finish();
  }

private:
  uint64_t	m_prev = 0;
  unsigned	m_prevLZ = 0;	// previous LZ
  unsigned	m_offset = 0;
};

} // namespace ZdfDB

#endif /* ZdfDBCompress_HH */
