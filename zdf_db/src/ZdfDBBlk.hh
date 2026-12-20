//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Data Series Block

#ifndef ZdfDBBlk_HH
#define ZdfDBBlk_HH

#ifndef ZdfDBLib_HH
#include <zof/ZdfDBLib.hh>
#endif

#include <string.h>

#include <zof/ZmAlloc.hh>
#include <zof/ZtArray.hh>

#include <zof/ZdfDBTypes.hh>
#include <zof/ZdfDBCompress.hh>
#include <zof/ZdfDBBytes.hh>
#include <zof/ZdfDBScale.hh>
#include <zof/ZdfDBSchema.hh>

namespace ZdfDB {

using namespace Zdf;

using BlkData = ZdbRow<DB::BlkData>;

// Shard-owned delivery pin. Aborted rows invalidate their pins in Zdb.
class DeliveryPin {
public:
  DeliveryPin() = default;
  explicit DeliveryPin(BlkData *row) : m_row{row} {
    if (m_row && m_row->state() != ZdbRowState::Aborted) {
      m_row->pin();
#ifdef Zdf_TEST
      if (auto test = testState()) ++test->counts.pins;
#endif
    }
  }
  DeliveryPin(const DeliveryPin &) = delete;
  DeliveryPin(DeliveryPin &&) = default;
  DeliveryPin &operator =(DeliveryPin &&pin) {
    release();
    m_row = ZuMv(pin.m_row);
    return *this;
  }
  ~DeliveryPin() { release(); }

  BlkData *row() const { return m_row; }

private:
  void release() {
    if (!m_row) return;
    auto aborted = m_row->state() == ZdbRowState::Aborted;
#ifdef Zdf_TEST
    if (auto test = testState()) {
      if (aborted) ++test->counts.abortedReleases;
      else ++test->counts.unpins;
    }
#endif
    if (!aborted) m_row->unpin();
  }

  ZmRef<BlkData>	m_row;
};

// One pin per direct field for the lifetime of a writer notification.
struct DirectSlot {
  DeliveryPin	pin;
  bool		first = false;	// first payload published from this block
};

class Store;

// Retain independent bytes for each asynchronous delivery. Pins preserve
// abort diagnostics but never supply the application's spans.
class ZdfDBAPI DeliveryPins {
public:
  DeliveryPins() = default;
  DeliveryPins(const DeliveryPins &) = delete;
  DeliveryPins(DeliveryPins &&pins) { *this = ZuMv(pins); }
  DeliveryPins &operator =(DeliveryPins &&);
  ~DeliveryPins() { clear(); }

  bool prepare(Store *, unsigned shard, Offset rows, bool fill = false);
  void clear();
  void filled();
  bool reserve(unsigned size);
  ZuSpan<uint8_t> buffer() {
    if (!m_bytes.size()) return {};
    return {m_bytes.data() + m_bytes.length(), m_bytes.size() - m_bytes.length()};
  }
  void commit(unsigned size) {
    m_bytes.length(m_bytes.length() + size, false);
    m_offsets.push(m_bytes.length());
  }
  bool append(ZuBSpan bytes) {
    if (!reserve(bytes.length())) return false;
    if (bytes) memcpy(buffer().data(), bytes.data(), bytes.length());
    commit(bytes.length());
    return true;
  }
  template <typename T>
  void publish(ZuSpan<T> slots) const {
    Offset first = 0;
    for (Offset i = 0; i < m_offsets.length(); ++i) {
      auto end = m_offsets[i];
      slots[i] = end == first ? T{} : T{ZuBSpan{m_bytes.data() + first, end - first}};
      first = end;
    }
  }
  bool valid() const {
    for (const auto &pin : m_pins)
      if (pin.row()->state() == ZdbRowState::Aborted) return false;
    return true;
  }
  bool operator !() const { return !m_pins; }
  void pin(BlkData *row) { new (m_pins.push()) DeliveryPin{row}; }

private:
  using Pins = ZtArray<DeliveryPin, ZtArrayHeapID<"ZdfDB.DeliveryPins">>;
  using Offsets = ZtArray<Offset, ZtArrayHeapID<"ZdfDB.Read.Offsets">>;

  Pins		m_pins;
  Offsets	m_offsets;
  BArray	m_bytes;
  Store		*m_store = nullptr;
  uint64_t	m_charge = 0;
  Shard		m_shard = 0;
  bool		m_fill = false;
};

// A 47-bit offset can address about 140 trillion values per series.

struct Last {
  uint64_t	lo = 0;
  uint64_t	hi = 0;

  void set(int128_t value) {
    lo = uint64_t(value);
    hi = uint64_t(uint128_t(value)>>64);
  }
  int128_t integer() const { return int128_t((uint128_t(hi)<<64) | lo); }
};

struct BlkCache {
  ZmRef<BlkData>	blkData;
  uint64_t		oc = 0;			// offset/count, high five bits unused

  BlkCache() = default;
  BlkCache(const BlkCache &src) : oc{src.oc} { }
  ~BlkCache() { cache(nullptr); }

  void cache(ZmRef<BlkData> row) {
    if (blkData && blkData->data().blk == this) blkData->data().blk = nullptr;
    if (row) {
      auto &prior = row->data().blk;
      if (prior && prior != this) prior->blkData = nullptr;
      prior = this;
    }
    blkData = ZuMv(row);
  }
};

// Keep the eviction link independent of the codec-specific endpoint.
template <typename Endpoint>
struct BlkT : public BlkCache {
  [[no_unique_address]]
  Endpoint		endpoint{};

  static constexpr uint64_t OffsetMask = (uint64_t(1)<<47) - 1;
  enum { CountShift = 47 };
  static constexpr uint64_t CountMask = 0xfff;

  ZuAssert(CountMask + 1 >= MaxBlkCount);

  void init(uint64_t offset_, uint64_t count_) {
    ZmAssert(offset_ <= OffsetMask);
    ZmAssert(count_ > 0 && count_ <= MaxBlkCount);
    oc = offset_ | ((count_ - 1)<<CountShift);
  }

  template <typename Value>
  void init(uint64_t offset_, uint64_t count_, Value last_) {
    init(offset_, count_);
    if constexpr (ZuIsSame<Endpoint, int64_t>{}) {
      int128_t raw;
      if constexpr (ZuIsSame<Value, ZuDecimal>{}) raw = last_.value;
      else raw = last_;
      endpoint = raw == ZuDecimal::null() ? INT64_MIN : int64_t(Scale::pack(raw, Scale::Nano));
    } else if constexpr (ZuIsSame<Endpoint, double>{})
      endpoint = last_;
    else if constexpr (ZuIsSame<Value, ZuDecimal>{})
      endpoint.set(last_.value);
    else if constexpr (ZuIsSame<Value, int128_t>{})
      endpoint.set(last_);
    else
      endpoint.lo = ZuPun<double, uint64_t>(last_).out;
  }

  template <typename PValue>
  PValue last() const {
    if constexpr (ZuIsSame<Endpoint, int64_t>{})
      return endpoint == INT64_MIN ? ZuDecimal::null() : Scale::unpack(endpoint, Scale::Nano);
    else if constexpr (ZuIsSame<Endpoint, double>{})
      return endpoint;
    else if constexpr (ZuIsSame<PValue, int128_t>{})
      return endpoint.integer();
    else
      return ZuPun<uint64_t, double>(endpoint.lo).out;
  }

  ZuInline uint64_t offset() const { return oc & OffsetMask; }
  ZuInline BlkCount count() const {
    return ((oc>>CountShift) & CountMask) + 1;
  }

  ZuInline void offset(uint64_t offset_) {
    ZmAssert(offset_ <= OffsetMask);
    oc = (oc & ~OffsetMask) | offset_;
  }

  template <typename Decoder>
  static Decoder decoder(const BlkData &data) {
    const auto &buf = data.data().buf;
    auto start = buf.data();
    return Decoder{start, start + buf.length()};
  }

  template <typename Decoder>
  static typename Decoder::Encoder encoder(BlkData &data, unsigned scale = Scale::Raw) {
    auto &buf = data.data().buf;
    auto start = buf.data();
    if constexpr (IsScaledDecoder<Decoder>{}) return {start, start + BlkSize, scale};
    else return {start, start + BlkSize};
  }

  template <typename Encoder>
  void sync(const Encoder &encoder, BlkData &data) {
    if constexpr (ZuIsSame<Encoder, DirectEncoder>{})
      init(offset(), encoder.offset());
    else
      init(offset(), encoder.offset(), encoder.last());
    auto &buf = data.data().buf;
    buf.length(encoder.pos() - buf.data());
  }

  // Repack a logical insertion, retaining restart markers for Chimp.
  template <typename Decoder>
  static unsigned splice(
    ZuBSpan bytes, unsigned count, unsigned rank, typename Decoder::Value value,
    BlkT &left, DB::BlkDataBuf &leftBuf, BlkT &right, DB::BlkDataBuf &rightBuf)
  {
    if (!count || count > MaxBlkCount || rank > count ||
	!bytes.length() || bytes.length() > BlkSize) return 0;
    using Value = typename Decoder::Value;
    using Encoder = typename Decoder::Encoder;
    constexpr bool Float = ZuIsSame<Decoder, FloatDecoder>{};
    auto values = ZmAlloc(Value, count);
    auto resets = ZmAlloc(bool, Float ? count : 0U);
    Decoder decoder{bytes.data(), bytes.data() + bytes.length()};
    if (!decoder.pos()) return 0;
    unsigned mid = 0;
    for (unsigned i = 0; i < count; ++i) {
      if (decoder.pos() - bytes.data() < bytes.length() / 2) mid = i + 1;
      if (!decoder.read(values[i])) return 0;
      if constexpr (Float) resets[i] = decoder.resetRead();
    }
    unsigned scale = Scale::Raw;
    if constexpr (IsScaledDecoder<Decoder>{}) scale = decoder.scale();
    auto pack = [
      &values, &resets, rank, value, scale
    ](unsigned first, unsigned end, BlkT &out, DB::BlkDataBuf &buf) {
      static_cast<void>(resets);
      if (end - first > MaxBlkCount) return false;
      Encoder encoder = [&buf, scale] {
	static_cast<void>(scale);
	if constexpr (IsScaledDecoder<Decoder>{})
	  return Encoder{buf.data(), buf.data() + BlkSize, scale};
	else
	  return Encoder{buf.data(), buf.data() + BlkSize};
      }();
      for (unsigned i = first; i < end; ++i) {
	if (i == rank) {
	  if (!encoder.write(value)) return false;
	} else {
	  auto index = i - (i > rank);
	  if constexpr (Float)
	    if (i != first && resets[index] && !encoder.reset()) return false;
	  if (!encoder.write(values[index])) return false;
	}
      }
      encoder.finish();
      buf.length(encoder.pos() - buf.data());
      out.init(out.offset(), encoder.offset(), encoder.last());
      return true;
    };
    const unsigned end = count + 1;
    if (count < MaxBlkCount && bytes.length() < BlkSize &&
	pack(0, end, left, leftBuf)) return 1;
    // An interior cut restarts the predictor. A byte-balanced cut leaves
    // room for the inserted code, the changed neighbors and the restart.
    mid += rank < mid;
    auto cut = !mid ? 1 : mid >= end ? end - 1 : mid;
    right.offset(left.offset() + cut);
    return pack(0, cut, left, leftBuf) && pack(cut, end, right, rightBuf) ? 2 : 0;
  }
};

using Blk = BlkT<Last>;
ZuAssert(sizeof(Blk) == 32);
ZuAssert(sizeof(BlkT<int64_t>) == 24);
ZuAssert(sizeof(BlkT<double>) == 24);
ZuAssert(sizeof(BlkT<ZuVoid>) == 16);

inline void DB::BlkDataEvict::evict(BlkDataTable_Row *row)
{
  if (auto blk = row->data().blk; blk && blk->blkData.ptr() == row)
    blk->cache(nullptr);
}

} // namespace ZdfDB

#endif /* ZdfDBBlk_HH */
