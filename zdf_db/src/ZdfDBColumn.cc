//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZmAlloc.hh>

#include <zof/Zcomp.hh>
#include <zof/ZfbReflect.hh>

#include <zof/ZdfDBTable.hh>
#include <zof/ZdfDBBytes.hh>
#include <zof/ZdfDBStore.hh>

namespace ZdfDB {

using namespace Zdf;

ZtEnumImplNS(RdrState);

static ZmAtomic<uint64_t> lastSaveID = 0;

template <typename Header> struct SaveType;
#define ZdfSaveType(T, ID) \
  template <> struct SaveType<DB::T> { \
    static constexpr char Table[] = ID; \
    static constexpr char Insert[] = ID ".insert"; \
    static constexpr char Update[] = ID ".update"; \
  }
ZdfSaveType(BlkInt, "zdf.blk_int");
ZdfSaveType(BlkDecimal, "zdf.blk_decimal");
ZdfSaveType(BlkFloat, "zdf.blk_float");
ZdfSaveType(BlkBytes, "zdf.blk_bytes");
#undef ZdfSaveType

// Only the prior header is durable. A zero deadline prevents forward
// replay so the payload and the series lock exist only on live submissions.
template <typename Header, bool Insert>
class BlockSave : public ZmHeap<BlockSave<Header, Insert>>, public ZdbAnySaga {
friend inline ZuStringT<"ZdfDB.BlockSave"> ZmHeapID(BlockSave *);

  using Type = SaveType<Header>;
  using CompleteFn = Zdb_::SagaCompleteFn;
  using Row = ZdbRow<Header>;

public:
  BlockSave(
    Header before, Header after = {}, ZmRef<BlkData> data = {},
    ZmPLock *lock = nullptr
  ) : m_before{before}, m_after{after}, m_data{ZuMv(data)}, m_lock{lock} { }

  int save(Zdb_::SagaPayload &bytes) const override {
    bytes.length(0);
    return Zfb::save(bytes, m_before);
  }

  static ZmRef<ZdbAnySaga> load(ZuBSpan bytes) {
    if (!Zfb::verify<Header>(bytes))
      throw ZeEXCEPT(Fatal, "Zdf", "invalid block save intent");
    return new BlockSave{Zfb::handler<Header>(bytes).ctor()};
  }

  template <bool Forward>
  static void header(ZdbAnySaga *base, CompleteFn done) {
    auto self = static_cast<BlockSave *>(base);
    if constexpr (!Forward) lastSaveID.maximum(uint64_t(self->id()));
    auto table = static_cast<ZdbTable<Header> *>(self->phaseTable(&phases[0]));
    table->invoke(self->shard(), [self, table, done = ZuMv(done)]() mutable {
      auto commit = [self](Row *row, CompleteFn complete) {
	if constexpr (Insert && !Forward)
	  (void)self;
	else if constexpr (Insert && Forward)
	  new (row->ptr()) Header{self->m_after};
	else if constexpr (!Insert)
	  row->data() = Forward ? self->m_after : self->m_before;
	complete(bool(row->commit()));
      };
      auto shard = self->shard();
      const auto &key = self->m_before;
      if constexpr (!Insert)
	self->template findUpd<0>(table, shard,
	  ZuFwdTuple(key.seriesID, key.blkOffset), ZuMv(done), ZuMv(commit));
      else if constexpr (Forward)
	self->insert(table, new Row{table, shard}, ZuMv(done), ZuMv(commit));
      else
	self->template findDel<0>(table, shard,
	  ZuFwdTuple(key.seriesID, key.blkOffset), ZuMv(done), ZuMv(commit));
    });
  }

  static void payload(ZdbAnySaga *base, CompleteFn done) {
    auto self = static_cast<BlockSave *>(base);
    auto table = static_cast<DB::BlkDataTable *>(self->phaseTable(&phases[1]));
    table->invoke(self->shard(), [self, table, done = ZuMv(done)]() mutable {
      auto commit = [](BlkData *row, CompleteFn complete) {
	complete(bool(row->commit()));
      };
      if constexpr (Insert)
	self->insert(table, self->m_data, ZuMv(done), commit);
      else if (!self->m_lock)
	self->update(table, self->m_data, ZuMv(done), commit);
      else {
	const auto &key = self->m_before;
	self->template findUpd<0>(table, self->shard(),
	  ZuFwdTuple(key.seriesID, key.blkOffset), ZuMv(done),
	  [self](BlkData *row, CompleteFn complete) {
	    {
	      ZmGuard<ZmPLock> guard{*self->m_lock};
	      row->data().buf = self->m_data->data().buf;
	    }
	    complete(bool(row->commit()));
	  });
      }
    });
  }

  static constexpr auto Op = Insert ? ZdbSagaOp::Insert : ZdbSagaOp::Update;
  static constexpr ZdbSagaPhase phases[] = {
    {Type::Table, Op, nullptr, header<true>, header<false>},
    {"zdf.blk_data", Op, nullptr, payload}
  };
  static const Zdb_::SagaDef &def() {
    static constexpr Zdb_::SagaDef value{
      Insert ? ZuCSpan{Type::Insert} : ZuCSpan{Type::Update}, phases, load};
    ZuAssert(value.valid());
    return value;
  }
  const Zdb_::SagaDef &definition() const override { return def(); }

private:
  Header		m_before;
  Header		m_after;
  ZmRef<BlkData>	m_data;
  ZmPLock		*m_lock;
};

void Store::addSagas(Zdb_::SagaDefs &defs)
{
  auto add = [&defs]<typename Header>() {
    defs.push(BlockSave<Header, true>::def());
    defs.push(BlockSave<Header, false>::def());
  };
  add.operator ()<DB::BlkInt>();
  add.operator ()<DB::BlkDecimal>();
  add.operator ()<DB::BlkFloat>();
  add.operator ()<DB::BlkBytes>();
}

template <typename Header>
void submitBlock(
  ZdbSagaDB *db, Header before, Header after, ZmRef<BlkData> row,
  ZmPLock *lock, BlockDone done)
{
  auto shard = row->shard();
  ZmRef<ZdbAnySaga> saga;
  if (!before.count)
    saga = new BlockSave<Header, true>{before, after, ZuMv(row)};
  else
    saga = new BlockSave<Header, false>{before, after, ZuMv(row), lock};
  db->saga(shard, ZdbSagaID{++lastSaveID}, ZuMv(saga),
    [](bool) { }, ZuMv(done), ZuTime{0});
}

#define ZdfSubmitBlock(T) \
  template ZdfDBAPI void submitBlock<DB::T>( \
    ZdbSagaDB *, DB::T, DB::T, ZmRef<BlkData>, ZmPLock *, BlockDone)
ZdfSubmitBlock(BlkInt);
ZdfSubmitBlock(BlkDecimal);
ZdfSubmitBlock(BlkFloat);
ZdfSubmitBlock(BlkBytes);
#undef ZdfSubmitBlock

ColOwner::ColOwner(Table *frame) : m_table{frame} { }

ColOwner::~ColOwner() = default;

unsigned directBound(Zcomp::Codec &codec, ZuBSpan input)
{
  auto bound = codec.compressLen(input.length());
  return bound > 0 && uint64_t(bound) <= UINT32_MAX ? unsigned(bound) : 0;
}

bool compressDirect(
  Zcomp::Codec &codec, DirectEntry &entry, uint8_t tag, ZuSpan<uint8_t> scratch)
{
#ifdef Zdf_TEST
  if (auto test = testState()) ++test->counts.compressions;
#endif
  auto written = codec.compress(scratch, entry.payload);
  if (written <= 0 || uint64_t(written) > scratch.length()) return false;
  if (uint64_t(written) < entry.payload.length())
    entry = {tag, {scratch.data(), uint64_t(written)}};
  return true;
}

unsigned encodeDirect(
  uint8_t tag, Zcomp::Codec *codec,
  ZuBSpan input, ZuSpan<uint8_t> output)
{
  if (tag > DirectMaxTag || input.length() > DirectMaxLength) return 0;
  DirectEntry entry{0, input};
  if (!tag || !input) return frameDirect(entry, output);
  if (!codec) return 0;
  auto bound = directBound(*codec, input);
  if (!bound) return 0;
  auto scratch = ZmAlloc(uint8_t, bound, BArray::VHeap);
  return compressDirect(*codec, entry, tag, {scratch.data, bound})
    ? frameDirect(entry, output) : 0;
}

int decodeDirect(Zcomp::Codec *codec, DirectEntry entry, ZuSpan<uint8_t> output)
{
  auto payload = entry.payload;
  if (payload.length() > DirectMaxLength || entry.tag > DirectMaxTag) return -1;
  if (!entry.tag) {
    if (output.length() < payload.length()) return -1;
    if (payload) memcpy(output.data(), payload.data(), payload.length());
    return payload.length();
  }
  if (!codec || !payload) return -1;
  auto estimate = codec->decompressLen(payload);
  if (estimate <= 0) return -1;
  auto capacity = uint64_t(estimate < DirectMaxLength ? estimate : DirectMaxLength);
  if (capacity > output.length()) capacity = output.length();
  if (capacity <= payload.length()) return -1;
  auto written = codec->decompress({output.data(), capacity}, payload);
  if (written <= 0 || uint64_t(written) > capacity ||
      uint64_t(written) <= payload.length()) return -1;
  return written;
}

DeliveryPins &DeliveryPins::operator =(DeliveryPins &&src)
{
  clear();
  m_pins = ZuMv(src.m_pins);
  m_offsets = ZuMv(src.m_offsets);
  m_bytes = ZuMv(src.m_bytes);
  m_store = src.m_store;
  m_charge = src.m_charge;
  m_shard = src.m_shard;
  m_fill = src.m_fill;
  src.m_pins.null();
  src.m_offsets.null();
  src.m_bytes.null();
  src.m_store = nullptr;
  return *this;
}

void DeliveryPins::clear()
{
  m_pins.null();
  m_offsets.null();
  m_bytes.null();
  if (m_store) m_store->releaseRead(m_shard, m_charge, m_fill);
  m_store = nullptr;
}

void DeliveryPins::filled()
{
  if (m_store && m_fill) {
    m_store->releaseRead(m_shard, 0, 1);
    m_fill = false;
  }
}

bool DeliveryPins::prepare(Store *store, unsigned shard, Offset rows, bool fill)
{
  clear();
  if (rows > INT64_MAX/DirectMaxLength) return false;
  auto charge = rows * (sizeof(Offset) + sizeof(DeliveryPin));
  if (!store->reserveRead(shard, charge, fill)) return false;
  m_store = store;
  m_shard = shard;
  m_charge = charge;
  m_fill = fill;
  m_offsets.size(rows);
  m_pins.size(rows);
  return true;
}

bool DeliveryPins::reserve(unsigned size)
{
  if (size > DirectMaxLength || m_offsets.length() >= m_offsets.size()) return false;
  auto needed = m_bytes.length() + size;
  auto capacity = m_bytes.size();
  if (needed <= capacity) return true;
  auto limit = m_offsets.size() * DirectMaxLength;
  auto target = capacity<<1;
  if (target < needed) target = needed;
  if (target > limit) target = limit;
  if (!m_store->reserveRead(m_shard, target - capacity, 0)) {
    if (target == needed || !m_store->reserveRead(m_shard, needed - capacity, 0))
      return false;
    target = needed;
  }
  m_charge += target - capacity;
  m_bytes.size(target);
  return true;
}

} // namespace ZdfDB
