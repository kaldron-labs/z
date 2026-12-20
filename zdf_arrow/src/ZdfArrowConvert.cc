//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <math.h>

#include <zof/ZuIntrin.hh>

#include "ZdfArrowIPC.hh"

namespace ZdfArrow {

static bool variable(const Wire::Layout &layout)
{
  return layout.indexType < 0 &&
    (layout.type == ZfFieldTC::StringVec || layout.type == ZfFieldTC::BytesVec);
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

struct Validity {
  ZuBSpan	bitmap;
  uint64_t	nulls = 0;
#ifdef Zdf_TEST
  uint64_t	tests = 0;
#endif

  bool present(uint64_t row) {
    if (!bitmap) return true;
#ifdef Zdf_TEST
    ++tests;
#endif
    if (bit(bitmap, row)) return true;
    ++nulls;
    return false;
  }

  void count(uint64_t rows) {
    if (!bitmap) return;
    uint64_t n = 0, i = 0;
    for (; i + 8 <= rows>>3; i += 8)
      n += Zu_popcnt64(load<uint64_t>(bitmap.data() + i));
    for (; i < rows>>3; ++i) n += Zu_popcnt64(bitmap[i]);
    if (rows & 7) n += Zu_popcnt64(bitmap[i] & ((1U<<(rows & 7)) - 1));
    nulls = rows - n;
  }
};

template <typename T>
static T *install(ZfVArray &column, uint64_t rows, Allocation dst)
{
  auto data = reinterpret_cast<T *>(dst.bytes.data());
  column.owner = ZuMv(dst.owner);
  column.size = rows;
  column.data = ZuSpan<T>{data, rows};
  return data;
}

template <typename Offset, typename Span>
static Result<> text(
  const Wire::Layout &layout, Validity &valid, BodyReader &body,
  ZfVArray *native, ArrayView *view, unsigned heap)
{
  auto rows = body.rows();
  if (rows >= INT64_MAX/sizeof(Offset) || rows > INT64_MAX/sizeof(Span))
    return error(Error::Overflow, "IPC offsets", "row count");
  auto n = (rows + 1)*sizeof(Offset);
  auto offsets = body.buffer(rows ? n : 0, n, sizeof(Offset), native ? Heap::IPC : heap);
  if (offsets.is<ZeException>()) return offsets.p<ZeException>();
  auto payload = body.buffer(0, INT64_MAX, 1, native ? Heap::IPC : heap);
  if (payload.is<ZeException>()) return payload.p<ZeException>();
  auto &off = offsets.p<Buffer>(), &data = payload.p<Buffer>();
  auto bytes = off.bytes();
  if (bytes && bytes.length() != n)
    return error(Error::Invalid, "IPC offsets", "offset extent");
  auto get = [bytes](uint64_t i) {
    return bytes ? Zfb::read<Offset>(bytes.data() + i*sizeof(Offset)) : Offset(0);
  };
  auto start = get(0), prev = start;
  if (start < 0 || uint64_t(start) > data.bytes().length())
    return error(Error::Invalid, "IPC offsets", "initial offset", 0);

  Span *dst = nullptr;
  Allocation normalized, packed;
  int32_t *out = nullptr;
  if (native)
    dst = install<Span>(*native, rows, allocate(heap, rows ? rows*sizeof(Span) : 1));
  else if (sizeof(Offset) != 4 || !bytes || start || valid.bitmap) {
    normalized = allocate(heap, (rows + 1)<<2);
    out = reinterpret_cast<int32_t *>(normalized.bytes.data());
    out[0] = 0;
  }
  uint64_t length = 0;
  for (uint64_t i = 0; i < rows; ++i) {
    auto next = get(i + 1);
    if (next < prev || uint64_t(next) > data.bytes().length())
      return error(Error::Invalid, "IPC offsets", "offset range", i);
    auto present = valid.present(i);
    uint64_t size = present ? next - prev : 0;
    if (size > INT32_MAX - length)
      return error(Error::Overflow, "IPC offsets", "normalized payload", i);
    auto value = subspan(data.bytes(), prev, size);
    if constexpr (ZuIsSame<Span, ZuCSpan>{})
      if (size && !utf8(value)) return error(Error::Invalid, "IPC text", "UTF-8", i);
    if (native) {
      if (!size) new (dst + i) Span{};
      else if constexpr (ZuIsSame<Span, ZuCSpan>{})
	new (dst + i) Span{reinterpret_cast<const char *>(value.data()), size};
      else new (dst + i) Span{value};
    } else if (out) {
      // A null with nonempty physical storage leaves a hole in the payload.
      if (!present && next != prev && !packed.owner) {
	auto limit = data.bytes().length() - start;
	packed = allocate(heap, limit > INT32_MAX ? INT32_MAX : limit);
	if (length) memcpy(packed.bytes.data(), data.bytes().data() + start, length);
      }
      if (packed.owner && size) memcpy(packed.bytes.data() + length, value.data(), size);
      out[i + 1] = length + size;
    }
    length += size;
    prev = next;
  }
  if (native) body.hold(ZuMv(data));
  else *view = ArrayView{layout.type, rows, out ? normalized.view() : ZuMv(off),
    packed.owner ? packed.view().slice(0, length) : data.slice(start, length)};
  return {};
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

template <unsigned Bytes>
static ZuDecimal decimal(
  const uint8_t *p, int scale, Zdf::SeriesIOContext &counts)
{
  uint64_t limbs[4] = {};
  bool neg = p[Bytes - 1] & 0x80;
  unsigned n = (Bytes + 7)>>3;
  if constexpr (Bytes == 4) limbs[0] = uint64_t(int64_t(Zfb::read<int32_t>(p)));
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
  if (shift <= -78) {
    ++counts.zeroed;
    return ZuDecimal{ZuDecimal::Unscaled{0}};
  }
  if (shift >= 38) return {};
  bool discarded = false;
  while (shift < 0 && n) {
    uint128_t carry = 0;
    for (unsigned i = n; i--;) {
      carry = (carry<<64) | limbs[i];
      limbs[i] = carry/10;
      carry %= 10;
    }
    discarded |= carry != 0;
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
  if (discarded) {
    if (value) ++counts.rounded;
    else ++counts.zeroed;
  }
  return ZuDecimal{ZuDecimal::Unscaled{neg ? -int128_t(value) : int128_t(value)}};
}

static constexpr int64_t nanos[] = {1000000000, 1000000, 1000, 1};
static constexpr int64_t dayMillis = 86400000;

template <typename T, typename Fn>
static Result<> convert(
  ZuSpan<T> dst, Validity &valid, const Fn &fn)
{
  for (uint64_t i = 0; i < dst.length(); ++i) {
    auto p = dst.data() + i;
    if (!valid.present(i)) new (p) T{ZuCmp<T>::null()};
    else if (!fn(i, p)) return error(Error::Overflow, "IPC conversion", "numeric value", i);
  }
  return {};
}

template <typename T, typename Input>
static Result<> temporal(
  ZuSpan<T> dst, Validity &valid, ZuBSpan src, const Wire::Layout &layout)
{
  auto read = [src](uint64_t i) { return Zfb::read<Input>(src.data() + i*sizeof(Input)); };
  if (layout.tag == Wire::Type::Date) {
    return convert(dst, valid, [read](uint64_t i, T *out) {
      int64_t v = read(i);
      if constexpr (sizeof(Input) == 8) {
	if (v%dayMillis) return false;
	v /= 1000;
      } else v *= 86400;
      return **new (out) T{ZuTime{v, 0}};
    });
  }
  auto factor = nanos[layout.param];
  bool clock = layout.tag == Wire::Type::Time;
  return convert(dst, valid, [read, factor, clock](uint64_t i, T *out) {
    auto ns = int128_t(read(i))*factor;
    if (clock && (ns < 0 || ns >= int128_t(86400)*nanos[0])) return false;
    int64_t sec = ns/nanos[0], rem = ns%nanos[0];
    if (rem < 0) {
      --sec;
      rem += nanos[0];
    }
    return **new (out) T{ZuTime{sec, rem}};
  });
}

template <typename T, unsigned Width>
static Result<> values(
  ZuSpan<T> dst, Validity &valid, ZuBSpan src,
  const Wire::Layout &layout, Zdf::SeriesIOContext &counts)
{
  if constexpr (ZuIsSame<T, ZuTime>{} || ZuIsSame<T, ZuDateTime>{}) {
    if constexpr (Width == 4) return temporal<T, int32_t>(dst, valid, src, layout);
    return temporal<T, int64_t>(dst, valid, src, layout);
  } else if constexpr (ZuIsSame<T, ZuDecimal>{}) {
    return convert(dst, valid, [src, &layout, &counts](uint64_t i, T *out) {
      auto v = new (out) T{decimal<Width>(src.data() + i*Width, layout.param, counts)};
      if (!**v) ++counts.nulled;
      return true;
    });
  } else if constexpr (ZuIsSame<T, double>{}) {
    if constexpr (Width == 2)
      return convert(dst, valid, [src](uint64_t i, T *out) {
	*out = half(Zfb::read<uint16_t>(src.data() + (i<<1)));
	return true;
      });
    if constexpr (Width == 4)
      return convert(dst, valid, [src](uint64_t i, T *out) {
	*out = load<float>(src.data() + (i<<2));
	return true;
      });
    return convert(dst, valid, [src](uint64_t i, T *out) {
      *out = load<double>(src.data() + (i<<3));
      return true;
    });
  } else {
    if constexpr (ZuIsSame<T, uint8_t>{})
      if (layout.type == ZfFieldTC::BoolVec)
	return convert(dst, valid, [src](uint64_t i, T *out) {
	  *out = bit(src, i);
	  return true;
	});
    return convert(dst, valid, [src](uint64_t i, T *out) {
      *out = Zfb::read<T>(src.data() + i*sizeof(T));
      return true;
    });
  }
}

template <typename T>
static Result<> indices(
  Allocation &dst, unsigned heap,
  ZuBSpan src, uint64_t rows, Validity &valid,
  const ZfVArray &labels, Zdf::SeriesIOContext &counts)
{
  auto names = labels.data.p<ZuSpan<ZuCSpan>>();
  auto out = reinterpret_cast<T *>(dst.bytes.data());
  for (uint64_t i = 0; i < rows; ++i) {
    T code = ZuCmp<T>::null();
    if (valid.present(i)) {
      auto n = Zfb::read<T>(src.data() + i*sizeof(T));
      if (uint64_t(n) >= names.length())
	return error(Error::Invalid, "IPC dictionary", "index", i);
      if (ZuCmp<T>::null(n)) ++counts.nulled;
      else if (names[n]) code = n;
      if (!out && code == n) continue;
    }
    // A borrowed code buffer can stay in place until a null needs translation.
    if (!out) {
      dst = allocate(heap, rows*sizeof(T));
      out = reinterpret_cast<T *>(dst.bytes.data());
      if (i) memcpy(out, src.data(), i*sizeof(T));
    }
    out[i] = code;
  }
  return {};
}

struct Destination {
  ZfVArray		*native;
  ArrayView		*view;
  ZmRef<const ZfVArray>	labels;
  unsigned		heap;

  template <typename T, unsigned Width>
  Result<> fixed(
    BodyReader &body, const Wire::Layout &layout, Validity &valid, uint64_t nulls)
  {
    auto rows = body.rows();
    auto input = layout.indexType >= 0 ? sizeof(T) : unsigned(layout.width);
    if (rows > INT64_MAX/sizeof(T) || (input && rows > INT64_MAX/input))
      return error(Error::Overflow, "IPC array", "row count");
    auto size = rows*sizeof(T);
    auto bytes = input ? rows*input : (rows + 7)>>3;
    bool same = layout.indexType >= 0 || layout.tag == Wire::Type::Int ||
      (layout.tag == Wire::Type::Float && input == sizeof(double));
    auto wire = body.buffer(bytes, bytes, same ? alignof(T) : 1, same ? heap : Heap::IPC);
    if (wire.is<ZeException>()) return wire.p<ZeException>();
    auto &buffer = wire.p<Buffer>();
    bool raw = same && !nulls && layout.indexType < 0;
    if (raw) valid.count(rows);
    if (!raw || native) {
      Allocation dst;
      if (same && buffer.writable()) {
	dst = {buffer.owner(), buffer.writable()};
#ifdef Zdf_TEST
	if (native) probe().adopted = uintptr_t(dst.bytes.data());
#endif
      } else if (native || layout.indexType < 0)
	dst = allocate(heap, size ? size : 1);
      if (raw) {
	if (size && dst.bytes.data() != buffer.bytes().data()) {
	  memcpy(dst.bytes.data(), buffer.bytes().data(), size);
#ifdef Zdf_TEST
	  probe().copied += size;
#endif
	}
      } else {
	if constexpr (ZuTraits<T>::IsIntegral) {
	  if (layout.indexType >= 0) {
	    auto result = indices<T>(
	      dst, heap, buffer.bytes(), rows, valid, *labels, body.context());
	    if (result.template is<ZeException>()) return result;
	  }
	}
	if (layout.indexType < 0) {
	  auto result = values<T, Width>(
	    ZuSpan<T>{reinterpret_cast<T *>(dst.bytes.data()), rows}, valid,
	    buffer.bytes(), layout, body.context());
	  if (result.template is<ZeException>()) return result;
	}
      }
      if (native) {
	install<T>(*native, rows, ZuMv(dst));
	native->dictionary = ZuMv(labels);
	return {};
      }
      if (dst.owner) buffer = dst.view().slice(0, size);
    }
    *view = ArrayView{layout.type, rows, ZuMv(buffer), {}, ZuMv(labels), layout.indexType};
    return {};
  }
};

Result<> decode(
  BodyReader &body, const Wire::Layout &layout, uint64_t nulls,
  ZfVArray *native, ArrayView *view, ZmRef<const ZfVArray> labels, unsigned heap)
{
  auto rows = body.rows();
  auto bits = (rows + 7)>>3;
  auto validity = body.buffer(nulls ? bits : 0, bits, 1, Heap::IPC);
  if (validity.is<ZeException>()) return validity.p<ZeException>();
  Validity valid{validity.p<Buffer>().bytes()};
  if (valid.bitmap && valid.bitmap.length() != bits)
    return error(Error::Invalid, "IPC validity", "bitmap size");
  Destination dst{native, view, ZuMv(labels), heap};
  auto result = layout.decode(dst, body, layout, valid, nulls);
  if (result.is<ZeException>()) return result;
#ifdef Zdf_TEST
  probe().presence += valid.tests;
#endif
  if (valid.nulls != nulls)
    return error(Error::Invalid, "IPC validity", "bitmap null count");
  return {};
}

template <typename T, bool Bool = false>
static Result<> writeColumn(
  Wire::Body &body, Codecs &codecs, const ZfVArray &column,
  uint64_t first, uint64_t rows)
{
  constexpr bool Text = ZuIsSame<T, ZuCSpan>{};
  constexpr bool Variable = Text || ZuIsSame<T, ZuBSpan>{};
  constexpr bool Instant = ZuIsSame<T, ZuDateTime>{};
  constexpr bool Temporal = Instant || ZuIsSame<T, ZuTime>{};
  auto src = column.data.p<ZuSpan<T>>().data();
  if (first) src += first;
  if (rows > INT64_MAX/sizeof(T))
    return error(Error::Overflow, "IPC write", "row count");

  auto count = (rows + 7)>>3;
  Allocation validity, converted;
  if constexpr (Variable) {
    converted = allocate(Heap::IPC, (rows + 1)<<2);
    Zfb::write<int32_t>(converted.bytes.data(), 0);
  } else if constexpr (Temporal) {
    converted = allocate(Heap::IPC, rows<<3);
  } else if constexpr (Bool) {
    converted = allocate(Heap::IPC, count);
    if (count) memset(converted.bytes.data(), 0, count);
  }

  uint64_t nulls = 0, length = 0;
  for (uint64_t i = 0; i < rows; ++i) {
    const auto &v = src[i];
    bool missing;
    if constexpr (Variable) {
      missing = !v;
      if (v.length() > INT32_MAX - length)
	return error(Error::Overflow, "IPC offsets", "payload size", first + i);
      if constexpr (Text)
	if (!missing && !utf8({reinterpret_cast<const uint8_t *>(v.data()), v.length()}))
	  return error(Error::Invalid, "IPC text", "UTF-8", first + i);
      length += v.length();
      Zfb::write<int32_t>(converted.bytes.data() + ((i + 1)<<2), length);
    } else if constexpr (Temporal) {
      missing = !*v;
      int128_t ns = 0;
      if (!missing) {
	if constexpr (Instant) {
	  if (v.nsec() < 0 || v.nsec() >= nanos[0])
	    return error(Error::Invalid, "IPC timestamp", "fraction", first + i);
	  ns = v.as_time().nanosecs();
	} else ns = v.nanosecs();
	if (ns < INT64_MIN || ns > INT64_MAX)
	  return error(Error::Overflow, "IPC temporal", "nanosecond range", first + i);
      }
      Zfb::write<int64_t>(converted.bytes.data() + (i<<3), ns);
    } else if constexpr (ZuIsSame<T, ZuDecimal>{}) {
      missing = !*v;
      if (!missing && !ZuDecimal::valid(v.value))
	return error(Error::Overflow, "IPC decimal", "coefficient", first + i);
    } else {
      missing = ZuCmp<T>::null(v);
      if constexpr (Bool)
	if (!missing && v) setBit(converted.bytes, i);
    }
    if (!missing) continue;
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
  if constexpr (Variable) {
    ok = append(body, codecs, converted.bytes);
    if (ok.is<ZeException>()) return ok;
    auto payload = allocate(Heap::IPC, length);
    uint64_t at = 0;
    for (uint64_t i = 0; i < rows; ++i) {
      const auto &v = src[i];
      if (v) memcpy(payload.bytes.data() + at, v.data(), v.length());
      at += v.length();
    }
    return append(body, codecs, payload.bytes);
  } else if constexpr (Temporal || Bool)
    return append(body, codecs, converted.bytes);
  else return append(body, codecs, {reinterpret_cast<const uint8_t *>(src), rows*sizeof(T)});
}

Result<> encode(
  Wire::Body &body, Codecs &codecs,
  const Wire::Layout &layout, const ZfVArray &column,
  uint64_t first, uint64_t rows)
{
  return layout.encode(body, codecs, column, first, rows);
}

template <typename Offset, typename Span>
static Result<> readText(
  Destination &dst, BodyReader &body,
  const Wire::Layout &layout, Validity &valid, uint64_t)
{
  return text<Offset, Span>(layout, valid, body, dst.native, dst.view, dst.heap);
}

template <typename T>
static void bindText(Wire::Layout &layout)
{
  layout.valid = valid<T>;
  layout.encode = writeColumn<T>;
  layout.decode = layout.width == 8 ? readText<int64_t, T> : readText<int32_t, T>;
}

template <typename T, unsigned Width = sizeof(T)>
static Result<> readFixed(
  Destination &dst, BodyReader &body,
  const Wire::Layout &layout, Validity &valid, uint64_t nulls)
{
  return dst.fixed<T, Width>(body, layout, valid, nulls);
}

void bindConversion(Wire::Layout &layout)
{
  using namespace ZfFieldTC;
#ifdef Zdf_TEST
  ++probe().selections;
#endif
  auto type = layout.indexType >= 0 ? layout.indexType : layout.type;
  if (type == StringVec) return bindText<ZuCSpan>(layout);
  if (type == BytesVec) return bindText<ZuBSpan>(layout);
  fixedType(type, [&layout]<typename T>() {
    layout.valid = valid<T>;
    layout.encode = writeColumn<T>;
    layout.decode = readFixed<T>;
    if constexpr (ZuIsSame<T, ZuDecimal>{}) {
      switch (layout.width) {
	case 4: layout.decode = readFixed<T, 4>; break;
	case 8: layout.decode = readFixed<T, 8>; break;
	case 32: layout.decode = readFixed<T, 32>; break;
      }
    } else if constexpr (ZuIsSame<T, double>{}) {
      if (layout.width == 2) layout.decode = readFixed<T, 2>;
      if (layout.width == 4) layout.decode = readFixed<T, 4>;
    } else if constexpr (ZuIsSame<T, ZuDateTime>{}) {
      if (layout.width == 4) layout.decode = readFixed<T, 4>;
    }
    return true;
  });
  if (type == BoolVec) layout.encode = writeColumn<uint8_t, true>;
}

} // ZdfArrow
