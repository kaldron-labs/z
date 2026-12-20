//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Block-local decimal scaling. Metadata and public values stay at scale 18.

#ifndef ZdfDBScale_HH
#define ZdfDBScale_HH

#ifndef ZdfDBLib_HH
#include <zof/ZdfDBLib.hh>
#endif

#include <zof/ZuDecimal.hh>
#include <zof/ZuUnion.hh>
#include <zof/ZdfDBCompress.hh>
#ifdef Zdf_TEST
#include <zof/ZdfDBTest.hh>
#endif

namespace ZdfDB {

using namespace Zdf;

namespace Scale {
  // Fresh legacy encoders never emitted a reset as the first byte.
  enum { Raw = 0, Nano = 9, Price = 12, Tag = 0x80, Auto = 0xff };

  constexpr uint64_t inverseOdd(uint64_t value) {
    uint64_t inverse = value;
    for (unsigned i = 0; i < 6; ++i) inverse *= 2 - value*inverse;
    return inverse;
  }

  constexpr bool priceQuotient(int128_t value, int64_t &quotient) {
    // Remove 2^12, multiply by the inverse of the odd factor modulo 2^64,
    // then verify the candidate in full precision.
    constexpr auto Factor = 1000000000000LL;
    constexpr auto Inverse = inverseOdd(Factor>>12);
    quotient = int64_t(uint64_t(value>>12)*Inverse);
    return int128_t(quotient)*Factor == value;
  }

  template <int64_t Factor>
  constexpr int128_t pack(int128_t value) {
    constexpr int128_t stride = (ZuDecimal::maximum() + 1)/Factor;
    const auto q = value/Factor;
    return q + (value - q*Factor)*stride;
  }

  template <int64_t Factor>
  constexpr int128_t unpack(int128_t value) {
    constexpr int128_t stride = (ZuDecimal::maximum() + 1)/Factor;
    if (value == int64_t(value)) return int128_t(int64_t(value))*Factor;
    if (value > -stride && value < stride) return value*Factor;
    const auto r = value/stride;
    return (value - r*stride)*Factor + r;
  }

  // Swap the quotient and residual for values with extra fractional digits.
  // Exact multiples stay small and all valid decimal mantissas round-trip.
  constexpr int128_t pack(int128_t value, unsigned mode) {
    if (value == ZuDecimal::null()) return value;
    if (mode == Price) {
      int64_t quotient;
      if (priceQuotient(value, quotient)) return quotient;
      return pack<1000000000000LL>(value);
    }
    if (mode == Nano) return value/1000000000;
    return value;
  }

  constexpr int128_t unpack(int128_t value, unsigned mode) {
    if (value == ZuDecimal::null()) return value;
    if (mode == Price) return unpack<1000000000000LL>(value);
    if (mode == Nano) return value*1000000000;
    return value;
  }
}

struct CompactHistogram {
  // Preserve the narrow literal widths of the old codec, with a full-width escape.
  static constexpr unsigned bits[] = {5, 12, 19, 26, 33, 40, 128};
};

template <typename D> struct CompactCodec { using Type = IntDecoder_<CompactHistogram>; };
template <typename D> struct CompactCodec<DeltaDecoder<D>> {
  using Type = DeltaDecoder<typename CompactCodec<D>::Type>;
};

template <typename D> class ScaledEncoder;

template <typename D>
class ScaledDecoder {
friend ScaledEncoder<D>;

  using Compact = typename CompactCodec<D>::Type;

public:
  using Encoder = ScaledEncoder<D>;
  using Value = typename D::Value;

  ScaledDecoder() = default;
  ScaledDecoder(const uint8_t *start, const uint8_t *end) {
    if (start != end && *start == Scale::Tag) {
      if (end - start < 3) return;
      auto scale = start[1];
      if (scale != Scale::Nano && scale != Scale::Price) return;
      m_scale = scale;
      m_codec = Compact{start + 2, end};
    } else {
      m_codec = D{start, end};
    }
  }

  unsigned scale() const { return m_scale; }
  unsigned offset() const {
    return m_scale ? m_codec.template p<Compact>().offset() : m_codec.template p<D>().offset();
  }
  const uint8_t *pos() const {
    return m_scale ? m_codec.template p<Compact>().pos() : m_codec.template p<D>().pos();
  }
  void extend(const uint8_t *end) {
    if (m_scale) m_codec.template p<Compact>().extend(end);
    else m_codec.template p<D>().extend(end);
  }
  bool seek(unsigned n) {
    return m_scale ? m_codec.template p<Compact>().seek(n) : m_codec.template p<D>().seek(n);
  }
  template <typename L>
  auto segment(L &&loop) {
    if (!m_scale) return loop(m_codec.template p<D>(), ZuUnsigned<Scale::Raw>{});
    auto &codec = m_codec.template p<Compact>();
    if (m_scale == Scale::Nano) return loop(codec, ZuUnsigned<Scale::Nano>{});
    return loop(codec, ZuUnsigned<Scale::Price>{});
  }

  bool read(int128_t &value) {
    if (!m_scale) return m_codec.template p<D>().read(value);
    if (!m_codec.template p<Compact>().read(value)) return false;
    value = Scale::unpack(value, m_scale);
    return true;
  }

  template <typename L>
  bool search(L &&l) {
    if (!m_scale) return m_codec.template p<D>().search(l);
    return m_codec.template p<Compact>().search([this, &l](int128_t raw, unsigned count) {
      return l(Scale::unpack(raw, m_scale), count);
    });
  }

private:
  ZuUnion<D, Compact>	m_codec{D{}};
  unsigned		m_scale = Scale::Raw;
};

template <typename D>
class ScaledEncoder {
  using Raw = typename D::Encoder;
  using Compact = typename CompactCodec<D>::Type::Encoder;

public:
  ScaledEncoder() = default;

  ScaledEncoder(uint8_t *start, uint8_t *end, unsigned scale = Scale::Raw) :
    m_codec{Raw{start, end}}, m_scale{scale}
  {
    if (packed()) begin(scale);
  }

  ScaledEncoder(const ScaledDecoder<D> &decoder, uint8_t *end) :
    m_scale{decoder.scale()}
  {
    if (packed())
      m_codec = Compact{decoder.m_codec.template p<typename Compact::Decoder>(), end};
    else
      m_codec = Raw{decoder.m_codec.template p<D>(), end};
  }

  bool operator !() const {
    return packed() ? !m_codec.template p<Compact>() : !m_codec.template p<Raw>();
  }
  ZuOpBool

  uint8_t *pos() const {
    return packed() ? m_codec.template p<Compact>().pos() : m_codec.template p<Raw>().pos();
  }
  uint8_t *end() const {
    return packed() ? m_codec.template p<Compact>().end() : m_codec.template p<Raw>().end();
  }
  unsigned offset() const {
    return packed() ? m_codec.template p<Compact>().offset() : m_codec.template p<Raw>().offset();
  }
  void finish() {
    if (packed()) m_codec.template p<Compact>().finish();
    else m_codec.template p<Raw>().finish();
  }

  unsigned scale() const { return m_scale; }

  template <unsigned Mode>
  bool append(int128_t value, int64_t ns) {
    if constexpr (Mode == Scale::Raw) return m_codec.template p<Raw>().write(value);
    if constexpr (Mode == Scale::Price)
      return m_codec.template p<Compact>().write(Scale::pack(value, Scale::Price));
    if constexpr (Mode == Scale::Nano)
      return m_codec.template p<Compact>().write(value == ZuDecimal::null() ? value : ns);
    return write(value);
  }

  bool write(int128_t value) {
    if (m_scale == Scale::Auto) {
#ifdef Zdf_TEST
      if (auto test = testState()) ++test->counts.scaleChoices;
#endif
      int64_t quotient;
      if (value == ZuDecimal::null() || Scale::priceQuotient(value, quotient))
	begin(Scale::Price);
      else
	m_scale = Scale::Raw;
    }
    if (!packed()) return m_codec.template p<Raw>().write(value);
    if (m_scale == Scale::Nano && value != ZuDecimal::null() && value % 1000000000) return false;
    return m_codec.template p<Compact>().write(Scale::pack(value, m_scale));
  }

  bool writeTime(int64_t offset) {
    if (m_scale == Scale::Nano) return m_codec.template p<Compact>().write(offset);
    return write(int128_t(offset) * 1000000000);
  }

  int128_t last() const {
    return packed() ? Scale::unpack(m_codec.template p<Compact>().last(), m_scale) :
      m_codec.template p<Raw>().last();
  }

private:
  bool packed() const { return m_scale == Scale::Price || m_scale == Scale::Nano; }

  void begin(unsigned scale) {
    m_scale = scale;
    const auto &raw = m_codec.template p<Raw>();
    auto pos = raw.pos();
    auto end = raw.end();
    if (!pos || end - pos <= 2) {
      m_codec = Compact{};
      return;
    }
    pos[0] = Scale::Tag;
    pos[1] = uint8_t(scale);
    m_codec = Compact{pos + 2, end};
  }

  ZuUnion<Raw, Compact>	m_codec{Raw{}};
  unsigned		m_scale = Scale::Raw;
};

template <typename D> struct IsScaledDecoder : ZuFalse { };
template <typename D> struct IsScaledDecoder<ScaledDecoder<D>> : ZuTrue { };

} // namespace ZdfDB

#endif /* ZdfDBScale_HH */
