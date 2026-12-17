//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <math.h>

#include "ZarrowIPC.hh"

namespace Zarrow {

static bool variable(const Wire::Layout &layout)
{
  return !layout.index && (layout.type == ZfFieldTC::String || layout.type == ZfFieldTC::Bytes);
}

unsigned buffers(const Wire::Layout &layout)
{
  return variable(layout) ? 3 : 2;
}

static bool bit(ZuBSpan span, uint64_t row)
{
  return span[row>>3] & (1U<<(row & 7));
}

static void setBit(ZuSpan<uint8_t> span, uint64_t row)
{
  span[row>>3] |= 1U<<(row & 7);
}

static int64_t signedInt(const uint8_t *p, unsigned size)
{
  switch (size) {
    case 1: return int8_t(*p);
    case 2: return Zfb::read<int16_t>(p);
    case 4: return Zfb::read<int32_t>(p);
    default: return Zfb::read<int64_t>(p);
  }
}

static uint64_t unsignedInt(const uint8_t *p, unsigned size)
{
  switch (size) {
    case 1: return *p;
    case 2: return Zfb::read<uint16_t>(p);
    case 4: return Zfb::read<uint32_t>(p);
    default: return Zfb::read<uint64_t>(p);
  }
}

static Result<Array> text(
  const Wire::Layout &layout, uint64_t rows, ZuBSpan valid, BodyReader &body, unsigned heap)
{
  const auto size = unsigned(layout.width);
  if (rows >= SIZE_MAX/size || rows >= SIZE_MAX/sizeof(int32_t))
    return error(Error::Overflow, "IPC offsets", "row count");
  auto n = (rows + 1)*size;
  auto offsets = body.buffer(rows ? n : 0, n, size, heap);
  if (offsets.is<ZeException>()) return offsets.p<ZeException>();
  auto payload = body.buffer(0, INT64_MAX, 1, heap);
  if (payload.is<ZeException>()) return payload.p<ZeException>();
  auto &off = offsets.p<Buffer>(), &data = payload.p<Buffer>();
  auto bytes = off.bytes();
  if (bytes && bytes.length() != n)
    return error(Error::Invalid, "IPC offsets", "offset extent");
  auto get = [bytes, size](uint64_t i) {
    return bytes ? signedInt(bytes.data() + i*size, size) : int64_t(0);
  };
  int64_t start = get(0), prev = start;
  if (start < 0 || uint64_t(start) > data.bytes().length())
    return error(Error::Invalid, "IPC offsets", "initial offset", 0);

  uint64_t length = 0;
  bool compact = false;
  for (uint64_t i = 0; i < rows; ++i) {
    auto next = get(i + 1);
    if (next < prev || uint64_t(next) > data.bytes().length())
      return error(Error::Invalid, "IPC offsets", "offset range", i);
    if (valid && !bit(valid, i)) compact |= next != prev;
    else {
      uint64_t width = next - prev;
      if (width > INT32_MAX - length)
	return error(Error::Overflow, "IPC offsets", "normalized payload", i);
      length += width;
    }
    prev = next;
  }

  auto value = data.slice(start, prev - start);
  if (!compact && size == sizeof(int32_t) && bytes && !start)
    return Array::variable(layout.type, rows, ZuMv(off), ZuMv(value));

  auto normalized = allocate(heap, (rows + 1)<<2);
  auto dst = reinterpret_cast<int32_t *>(normalized.bytes.data());
  auto pack = compact ? allocate(heap, length) : Allocation{};
  uint64_t at = 0;
  prev = start;
  dst[0] = 0;
  for (uint64_t i = 0; i < rows; ++i) {
    auto next = get(i + 1);
    uint64_t len = next - prev;
    if (len && (!valid || bit(valid, i))) {
      if (compact) memcpy(pack.bytes.data() + at, data.bytes().data() + prev, len);
      at += len;
    }
    dst[i + 1] = at;
    prev = next;
  }
  return Array::variable(layout.type, rows, normalized.view(), compact ? pack.view() : value);
}

static double half(uint16_t bits)
{
  unsigned shift = (bits>>10) & 31;
  unsigned fraction = bits & 1023;
  double v;
  if (shift == 31) v = fraction ? ZuCmp<double>::null() : HUGE_VAL;
  else if (!shift) v = ldexp(double(fraction), -24);
  else v = ldexp(double(fraction + 1024), int(shift) - 25);
  return bits & 0x8000 ? -v : v;
}

static ZuDecimal decimal(const uint8_t *p, unsigned bytes, int scale)
{
  uint64_t limbs[4] = {};
  bool neg = p[bytes - 1] & 0x80;
  unsigned n = (bytes + 7)>>3;
  if (bytes == 4) limbs[0] = uint64_t(int64_t(Zfb::read<int32_t>(p)));
  else for (unsigned i = 0; i < n; ++i) limbs[i] = Zfb::read<uint64_t>(p + (i<<3));
  if (neg) {
    uint64_t carry = 1;
    for (unsigned i = 0; i < n; ++i) {
      limbs[i] = ~limbs[i] + carry;
      carry = carry && !limbs[i];
    }
  }
  while (n && !limbs[n - 1]) --n;
  if (!n) return ZuDecimal{ZuDecimal::Unscaled{0}};

  auto shift = int64_t(18) - scale;
  if (shift <= -78) return ZuDecimal{ZuDecimal::Unscaled{0}};
  if (shift >= 38) return {};
  while (shift < 0 && n) {
    uint128_t carry = 0;
    for (unsigned i = n; i--;) {
      carry = (carry<<64) | limbs[i];
      limbs[i] = carry/10;
      carry %= 10;
    }
    while (n && !limbs[n - 1]) --n;
    ++shift;
  }
  if (n > 2) return {};
  auto value = (uint128_t(limbs[1])<<64) | limbs[0];
  auto limit = uint128_t(ZuDecimal::maximum());
  if (value > limit) return {};
  for (; shift > 0; --shift) {
    if (value > limit/10) return {};
    value *= 10;
  }
  return ZuDecimal{ZuDecimal::Unscaled{neg ? -int128_t(value) : int128_t(value)}};
}

static constexpr int64_t nanos[] = {1000000000, 1000000, 1000, 1};
static constexpr int64_t dayMillis = 86400000;

static bool asTime(const Wire::Layout &layout, int64_t v, ZuTime &time)
{
  if (layout.tag == Wire::Type::Date) {
    if (layout.param) {
      if (v%dayMillis) return false;
      v /= 1000;
    } else v *= 86400;
    time = ZuTime{v, 0};
    return true;
  }
  auto ns = int128_t(v)*nanos[layout.param];
  if (layout.tag == Wire::Type::Time && (ns < 0 || ns >= int128_t(86400)*nanos[0]))
    return false;
  int128_t sec = ns/nanos[0];
  int64_t rem = ns%nanos[0];
  if (rem < 0) {
    --sec;
    rem += nanos[0];
  }
  if (sec == INT64_MIN && !rem) { time.null(); return true; }
  if (sec <= INT64_MIN || sec > INT64_MAX) return false;
  time = ZuTime{int64_t(sec), rem};
  return true;
}

template <typename T> static T wireInt(const uint8_t *p, bool valid)
{
  return valid ? Zfb::read<T>(p) : ZuCmp<T>::null();
}

static bool scalar(const Wire::Layout &layout, const uint8_t *p, bool valid, uint8_t *out)
{
  using namespace ZfFieldTC;
  switch (layout.type) {
    case Int8: *reinterpret_cast<int8_t *>(out) = wireInt<int8_t>(p, valid); break;
    case UInt8: *out = wireInt<uint8_t>(p, valid); break;
    case Int16: *reinterpret_cast<int16_t *>(out) = wireInt<int16_t>(p, valid); break;
    case UInt16: *reinterpret_cast<uint16_t *>(out) = wireInt<uint16_t>(p, valid); break;
    case Int32: *reinterpret_cast<int32_t *>(out) = wireInt<int32_t>(p, valid); break;
    case UInt32: *reinterpret_cast<uint32_t *>(out) = wireInt<uint32_t>(p, valid); break;
    case Int64: {
      int64_t value = wireInt<int64_t>(p, valid);
      if (valid && layout.tag == Wire::Type::Duration) {
	auto scaled = int128_t(value)*nanos[layout.param];
	if (scaled < INT64_MIN || scaled > INT64_MAX) return false;
	value = scaled;
      }
      *reinterpret_cast<int64_t *>(out) = value;
    } break;
    case UInt64: *reinterpret_cast<uint64_t *>(out) = wireInt<uint64_t>(p, valid); break;
    case Float: {
      double value = ZuCmp<double>::null();
      if (valid) {
	switch (layout.width) {
	  case 2: value = half(Zfb::read<uint16_t>(p)); break;
	  case 4: value = load<float>(p); break;
	  case 8: value = load<double>(p); break;
	}
      }
      *reinterpret_cast<double *>(out) = value;
    } break;
    case Decimal:
      new (out) ZuDecimal{valid ? decimal(p, layout.width, layout.param) : ZuDecimal{}};
      break;
    case Time: {
      auto v = new (out) ZuTime;
      if (valid && !asTime(layout, signedInt(p, layout.width), *v)) return false;
    } break;
    default: return false;
  }
  return true;
}

Result<Array> decode(
  BodyReader &body, const Wire::Layout &layout,
  uint64_t nulls, DictionaryRef labels, unsigned heap)
{
  auto rows = body.rows();
  auto bits = (rows + 7)>>3;
  auto validity = body.buffer(nulls ? bits : 0, bits, 1, Heap::IPC);
  if (validity.is<ZeException>()) return validity.p<ZeException>();
  auto valid = validity.p<Buffer>().bytes();
  if (valid) {
    if (valid.length() != bits) return error(Error::Invalid, "IPC validity", "bitmap size");
    uint64_t present = 0;
    for (uint64_t i = 0; i < rows; ++i) present += bit(valid, i);
    if (rows - present != nulls)
      return error(Error::Invalid, "IPC validity", "bitmap null count");
    if (!nulls) valid = {};
  }
  if (variable(layout)) return text(layout, rows, valid, body, heap);
  bool dict = layout.index;
  auto input = unsigned(dict ? layout.index : layout.width);
  auto output = dict ? unsigned(sizeof(int32_t)) : width(layout.type);
  if (rows > SIZE_MAX/output || (input && rows > SIZE_MAX/input))
    return error(Error::Overflow, "IPC array", "row count");
  bool compatible = !valid && (
    (!dict && (layout.tag == Wire::Type::Int ||
	(layout.tag == Wire::Type::Float && input == sizeof(double)))) ||
    (dict && input == sizeof(int32_t) && layout.indexSigned));
  auto bytes = input ? rows*input : bits;
  auto wire = body.buffer(bytes, bytes, compatible ? output : 1, compatible ? heap : Heap::IPC);
  if (wire.is<ZeException>()) return wire.p<ZeException>();
  auto &buffer = wire.p<Buffer>();
  auto src = buffer.bytes();
  if (compatible && !dict) return Array::fixed(layout.type, rows, ZuMv(buffer));

  Allocation dst;
  if (!compatible) dst = allocate(heap, rows*output);
  if (dict) {
    auto labelsArray = labels ? &labels->labels() : nullptr;
    if (compatible) {
      for (uint64_t i = 0; i < rows; ++i) {
	auto code = Zfb::read<int32_t>(src.data() + (i<<2));
	if (code < 0 || !labelsArray || uint64_t(code) >= labelsArray->rows())
	  return error(Error::Invalid, "IPC dictionary", "index", i);
	if (labelsArray->null(code)) { compatible = false; break; }
      }
      if (compatible) return Array::indices(rows, ZuMv(buffer), ZuMv(labels));
      dst = allocate(heap, rows*output);
    }
    auto codes = reinterpret_cast<int32_t *>(dst.bytes.data());
    for (uint64_t i = 0; i < rows; ++i) {
      int32_t code = ZuCmp<int32_t>::null();
      if (!valid || bit(valid, i)) {
	auto p = src.data() + i*input;
	uint64_t n = layout.indexSigned ? uint64_t(signedInt(p, input)) : unsignedInt(p, input);
	if (n > INT32_MAX || !labelsArray || n >= labelsArray->rows())
	  return error(Error::Invalid, "IPC dictionary", "index", i);
	if (!labelsArray->null(n)) code = n;
      }
      codes[i] = code;
    }
    return Array::indices(rows, dst.view(), ZuMv(labels));
  }
  if (!input) {
    for (uint64_t i = 0; i < rows; ++i)
      dst.bytes[i] = !valid || bit(valid, i) ? bit(src, i) : ZuCmp<uint8_t>::null();
  } else {
    for (uint64_t i = 0; i < rows; ++i)
      if (!scalar(layout, src.data() + i*input, !valid || bit(valid, i),
	  dst.bytes.data() + i*output))
	return error(Error::Overflow, "IPC conversion", "numeric value", i);
  }
  return Array::fixed(layout.type, rows, dst.view());
}

Result<> encode(Wire::Body &body, Codecs &codecs, const Array &col)
{
  auto rows = col.rows();
  auto count = (rows + 7)>>3;
  Allocation validity;
  uint64_t nulls = 0;
  for (uint64_t i = 0; i < rows; ++i) {
    if (!col.null(i)) continue;
    if (!nulls) {
      validity = allocate(Heap::IPC, count);
      memset(validity.bytes.data(), 0xff, count);
      if (rows & 7) validity.bytes[count - 1] = (1U<<(rows & 7)) - 1;
    }
    validity.bytes[i>>3] &= ~(1U<<(i & 7));
    ++nulls;
  }
  body.nodes.push(Wire::Node{int64_t(rows), int64_t(nulls)});
  auto ok = append(body, codecs, validity.bytes);
  if (ok.is<ZeException>()) return ok;
  auto type = col.type();
  auto values = col.values();
  if (col.dictionary()) return append(body, codecs, values);
  switch (type) {
    case ZfFieldTC::String: case ZfFieldTC::Bytes: {
      if (col.offsetBase()) {
	auto rebased = allocate(Heap::IPC, values.length());
	auto offsets = col.values<int32_t>();
	for (uint64_t i = 0; i <= rows; ++i)
	  Zfb::write<int32_t>(rebased.bytes.data() + (i<<2), offsets[i] - col.offsetBase());
	ok = append(body, codecs, rebased.bytes);
      } else ok = append(body, codecs, values);
      if (ok.is<ZeException>()) return ok;
      return append(body, codecs, col.payload());
    }
    case ZfFieldTC::Bool: {
      auto packed = allocate(Heap::IPC, count);
      if (count) memset(packed.bytes.data(), 0, count);
      for (uint64_t i = 0; i < rows; ++i)
	if (values[i] == 1) setBit(packed.bytes, i);
      return append(body, codecs, packed.bytes);
    }
    case ZfFieldTC::Time: {
      auto out = allocate(Heap::IPC, rows<<3);
      auto times = col.values<ZuTime>();
      for (uint64_t i = 0; i < rows; ++i) {
	const auto &time = times[i];
	int128_t ns = *time ? int128_t(time.sec())*nanos[0] + time.nsec() : 0;
	if (ns < INT64_MIN || ns > INT64_MAX)
	  return error(Error::Overflow, "IPC timestamp", "nanosecond range", i);
	Zfb::write<int64_t>(out.bytes.data() + (i<<3), ns);
      }
      return append(body, codecs, out.bytes);
    }
    default: return append(body, codecs, values);
  }
}

} // Zarrow
