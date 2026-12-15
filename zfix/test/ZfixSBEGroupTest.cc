//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZtcHeap.hh>
#include <zof/ZtArray.hh>
#include <zof/ZfixFmt.hh>
#include <zof/ZfixSBE.hh>

using namespace ZuTestUtil;
using namespace ZuFieldProp;
using namespace ZfixSBE;

struct Quote {
  uint32_t	instrument = 0;
  uint16_t	size = UINT16_MAX;
  ZuBSpan	text;
};
ZfStruct(, (Quote, SBE),
  (instrument,,				UInt32),
  (size,	(SBE::Opt),		UInt16),
  (text,	(SBE::VarData<uint8_t>),	Bytes));
using QuoteMessage = MT<Quote, 7, 42>;

struct Leaf {
  using Props = ZfProps<SBE::FixedExtensions>;
  friend Props ZfStruct_Props(Leaf *);

  uint16_t	price = 0;
  ZuBSpan	data;
};
ZfStruct(, (Leaf, SBE),
  (price,,				UInt16),
  (data,	(SBE::VarData<uint8_t>),	Bytes));

struct Parent {
  uint8_t		kind = 0;
  ZtArray<Leaf>		children;
  ZuCSpan		name;
};
ZfStruct(, (Parent, SBE),
  (kind,,					UInt8),
  (children,	(SBE::Group<Leaf>),		UDTVec),
  (name,	(SBE::VarData<uint8_t>),		String));

struct Sibling {
  uint16_t	id = 0;
};
ZfStruct(, (Sibling, SBE), (id,, UInt16));

struct Branches {
  uint32_t		serial = 0;
  ZtArray<Parent>	parents;
  ZtArray<Sibling>	siblings;
  ZtArray<uint8_t>	payload;
};
ZfStruct(, (Branches, SBE),
  (serial,,							UInt32),
  (parents,	((SBE::Group<Parent, Dimensions4>)),		UDTVec),
  (siblings,	(SBE::Group<Sibling>),				UDTVec),
  (payload,	(SBE::VarData<uint16_t>, Mutable),		Bytes));
using BranchMessage = MT<Branches, 7, 43, Schema<0, ByteOrder::Little, Header6>>;

static constexpr uint8_t QuoteWire[] = {
  0x06, 0x00, 0x2a, 0x00, 0x07, 0x00, 0x00, 0x00,
  0x04, 0x03, 0x02, 0x01, 0xff, 0xff, 0x03, 'X', 'Y', 'Z'
};
static constexpr uint8_t BranchWire[] = {
  4, 0, 43, 0, 7, 0, 0, 0, 2, 0, 1, 0,
  1, 0, 0, 0,
  1, 0, 1, 0, 1, 0, 1, 0,
  2,
  2, 0, 1, 0,
  0x34, 0x12, 2, 0, 0xff,
  1, 'Q',
  2, 0, 1, 0, 0x78, 0x56,
  2, 0, 0, 0xa5
};

static void quoteAndConcat()
{
  ZuTestScope(quoteAndConcat);
  uint8_t output[2*sizeof(QuoteWire)];
  Quote quote{0x01020304, UINT16_MAX, {QuoteWire+15, 3}};
  auto first = save<QuoteMessage>(output, quote);
  ZuCheck(first && first.extent == sizeof(QuoteWire) &&
    ZuBSpan(output, first.extent) == ZuBSpan(QuoteWire));
  quote.text = {};
  auto second = save<QuoteMessage>({output+first.extent, sizeof(QuoteWire)}, quote);
  ZuCheck(second && second.extent == sizeof(QuoteWire)-3);
  ZuBSpan combined{output, first.extent + second.extent};
  auto checked = verify<QuoteMessage>(combined);
  ZuCheck(checked && checked.extent == first.extent);
  auto rest = ZuBSpan(output+checked.extent, combined.length()-checked.extent);
  checked = verify<QuoteMessage>(rest);
  auto text = view<QuoteMessage>(rest).get<ZfField(Quote, text)>();
  ZuCheck(checked && checked.extent == second.extent && text &&
    text.value.length() == 0 && text.value.data() == rest.end());
  output[14] = 4;
  ZuCheck(verify<QuoteMessage>({output, first.extent}).status == Status::Truncated);
  output[14] = 0xff;
  auto invalidLength = verify<QuoteMessage>({output, first.extent});
  ZuCheck(invalidLength.status == Status::Range && invalidLength.offset == 14);
  const uint8_t reserved[255]{};
  quote.text = reserved;
  auto rejected = save<QuoteMessage>(output, quote);
  ZuCheck(rejected.status == Status::Range && rejected.offset == 14);
}

static void depthFirst()
{
  ZuTestScope(depthFirst);
  auto checked = verify<BranchMessage>(BranchWire);
  ZuCheck(checked && checked.extent == sizeof(BranchWire));
  auto root = view<BranchMessage>(BranchWire);
  auto parents = root.get<ZfField(Branches, parents)>();
  auto siblings = root.get<ZfField(Branches, siblings)>();
  auto body = root.get<ZfField(Branches, payload)>();
  ZuCheck(parents && parents.value.count() == 1 && siblings && siblings.value.count() == 1);
  ZuCheck(body && body.value.data() == BranchWire+44 && body.value.length() == 2);
  unsigned total = 0;
  for (auto parent : parents.value) {
    auto kids = parent.get<ZfField(Parent, children)>();
    auto name = parent.get<ZfField(Parent, name)>();
    ZuCheck(kids && kids.value.count() == 1 && name && name.value.data() == BranchWire+35);
    for (auto kid : kids.value) {
      auto raw = kid.get<ZfField(Leaf, data)>();
      ZuCheck(raw && raw.value.data() == BranchWire+32 && raw.value[1] == 0xff);
      total += kid.get<ZfField(Leaf, price)>().value;
    }
  }
  for (auto sibling : siblings.value) total += sibling.get<ZfField(Sibling, id)>().value;
  ZuCheck(total == 0x1234 + 0x5678);
  for (uint64_t n = 0; n < sizeof(BranchWire); ++n) {
    auto shortInput = verify<BranchMessage>({BranchWire, n});
    ZuCheck(shortInput.status == Status::Truncated && shortInput.offset <= n);
  }
  auto budget = verify<BranchMessage>(BranchWire, Limits{.entries = 2});
  ZuCheck(!budget && budget.offset == 40);
  auto depth = verify<BranchMessage>(BranchWire, Limits{.depth = 1});
  ZuCheck(!depth && depth.offset == 29);

  Branches loaded;
  ZuCheck(bool(load<BranchMessage>(BranchWire, loaded)));
  ZuCheck(loaded.parents.length() == 1 && loaded.parents[0].children.length() == 1 &&
    loaded.parents[0].name == "Q" && loaded.parents[0].children[0].data.data() == BranchWire+32);
  ZuCheck(loaded.payload.data() != BranchWire+44 && loaded.payload[0] == 0);
  uint8_t encoded[sizeof(BranchWire)];
  auto saved = save<BranchMessage>(encoded, loaded);
  ZuCheck(saved && ZuBSpan(encoded) == ZuBSpan(BranchWire));
  loaded.payload[1] = 0;
  ZuCheck(encoded[45] == 0xa5);

  Branches filtered{.serial = 99};
  filtered.parents.push(Parent{.kind = 8});
  ZuCheck(update<BranchMessage>(BranchWire, filtered) && filtered.serial == 99 &&
    filtered.parents.length() == 1 && filtered.parents[0].kind == 8 &&
    filtered.siblings.length() == 0 && filtered.payload[1] == 0xa5);

  Branches empty;
  auto emptyWire = save<BranchMessage>(encoded, empty);
  auto emptyMessage = view<BranchMessage>({encoded, emptyWire.extent});
  auto emptyParents = emptyMessage.get<ZfField(Branches, parents)>();
  auto emptyBody = emptyMessage.get<ZfField(Branches, payload)>();
  ZuCheck(emptyWire && emptyWire.extent == 30 && emptyParents && !emptyParents.value.count() &&
    emptyBody && !emptyBody.value.length());
}

struct Older {
  using Props = ZfProps<SBE::BlockLength<4>, SBE::FixedExtensions>;
  friend Props ZfStruct_Props(Older *);

  uint16_t	key = 0;
  ZuBSpan	value;
};
ZfStruct(, (Older, SBE), (key,, UInt16), (value, (SBE::VarData<uint8_t>), Bytes));
using OlderMessage = MT<Older, 7, 44>;

struct Newer {
  uint16_t	key = 0;
  uint16_t	inPadding = 7;
  uint16_t	appended = UINT16_MAX;
  ZuBSpan	value;
};
ZfStruct(, (Newer, SBE),
  (key,,							UInt16),
  (inPadding,	(SBE::SinceVersion<1>, Mutable, Deflt<7>),	UInt16),
  (appended,	(SBE::SinceVersion<1>, SBE::Opt, Mutable),	UInt16),
  (value,	(SBE::VarData<uint8_t>),				Bytes));
using NewerMessage = MT<Newer, 7, 44, Schema<1>>;

static void versionPairs()
{
  ZuTestScope(versionPairs);
  constexpr uint8_t oldWire[] = {4, 0, 44, 0, 7, 0, 0, 0, 3, 0, 0xde, 0xad, 1, 'x'};
  constexpr uint8_t newWire[] = {6, 0, 44, 0, 7, 0, 1, 0, 3, 0, 9, 0, 0xff, 0xff, 1, 'x'};
  Newer updateNew{.key = 5, .inPadding = 33, .appended = 11};
  auto oldNew = update<NewerMessage>(oldWire, updateNew);
  ZuCheck(oldNew && oldNew.extent == sizeof(oldWire) && updateNew.key == 5 &&
    updateNew.inPadding == 7);
  auto old = view<NewerMessage>(oldWire);
  ZuCheck(old.get<ZfField(Newer, inPadding)>().state == Presence::Absent);
  ZuCheck(update<NewerMessage>(newWire, updateNew) && updateNew.inPadding == 9 &&
    updateNew.appended == UINT16_MAX);
  Older loadOld;
  auto newOld = load<OlderMessage>(newWire, loadOld);
  ZuCheck(newOld && newOld.extent == sizeof(newWire) && loadOld.key == 3 &&
    loadOld.value.data() == newWire+15 && loadOld.value[0] == 'x');

  constexpr unsigned UnknownOffset = 36;
  constexpr unsigned BoundedExtent = sizeof(BranchWire) + 2;
  uint8_t joined[BoundedExtent + sizeof(BranchWire)];
  memcpy(joined, BranchWire, UnknownOffset);
  joined[6] = 1;
  joined[22] = 2;
  joined[UnknownOffset] = 1;
  joined[UnknownOffset+1] = 'Z';
  memcpy(joined+UnknownOffset+2, BranchWire+UnknownOffset, sizeof(BranchWire)-UnknownOffset);
  memcpy(joined+BoundedExtent, BranchWire, sizeof(BranchWire));
  auto unresolved = verify<BranchMessage>({joined, BoundedExtent});
  ZuCheck(unresolved.status == Status::UnsupportedLayout && unresolved.offset == UnknownOffset);
  auto following = verify<BranchMessage>({joined+BoundedExtent, sizeof(BranchWire)});
  ZuCheck(following && following.extent == sizeof(BranchWire));
}

template <typename Entry> struct VersionedGroup {
  ZtArray<Entry>	entries;
  ZtArray<Sibling>	siblings;
  ZuBSpan		payload;
};
using OlderGroup = VersionedGroup<Older>;
using NewerGroup = VersionedGroup<Newer>;
ZfStruct(, (OlderGroup, SBE),
  (entries,	((SBE::Group<Older, Dimensions4>)),	UDTVec),
  (siblings,	((SBE::Group<Sibling, Dimensions4>)),	UDTVec),
  (payload,	(SBE::VarData<uint16_t>),		Bytes));
ZfStruct(, (NewerGroup, SBE),
  (entries,	((SBE::Group<Newer, Dimensions4>)),	UDTVec),
  (siblings,	((SBE::Group<Sibling, Dimensions4>)),	UDTVec),
  (payload,	(SBE::VarData<uint16_t>),		Bytes));
using OlderGroupMessage = MT<OlderGroup, 7, 46, Schema<0, ByteOrder::Little, Header6>>;
using NewerGroupMessage = MT<NewerGroup, 7, 46, Schema<1, ByteOrder::Little, Header6>>;

static void groupVersionPairs()
{
  ZuTestScope(groupVersionPairs);
  constexpr uint8_t oldWire[] = {
    0, 0, 46, 0, 7, 0, 0, 0, 2, 0, 1, 0,
    4, 0, 2, 0, 0, 0, 1, 0,
    3, 0, 0xde, 0xad, 2, 'A', 0,
    5, 0, 0xbe, 0xef, 0,
    2, 0, 1, 0, 0, 0, 0, 0, 0x78, 0x56,
    2, 0, 'X', 'Y'
  };
  constexpr uint8_t newWire[] = {
    0, 0, 46, 0, 7, 0, 1, 0, 2, 0, 1, 0,
    6, 0, 2, 0, 0, 0, 1, 0,
    3, 0, 9, 0, 0xff, 0xff, 2, 'A', 0,
    5, 0, 0x42, 0, 0x67, 0x45, 0,
    2, 0, 1, 0, 0, 0, 0, 0, 0x78, 0x56,
    2, 0, 'X', 'Y'
  };

  NewerGroup newer;
  auto oldNew = load<NewerGroupMessage>(oldWire, newer);
  ZuCheck(oldNew && oldNew.extent == sizeof(oldWire) && newer.entries.length() == 2);
  if (!oldNew || newer.entries.length() != 2) return;
  ZuCheck(newer.entries[0].key == 3 && newer.entries[1].key == 5 &&
    newer.entries[0].inPadding == 7 && newer.entries[1].inPadding == 7);
  ZuCheck(newer.entries[0].value.data() == oldWire+25 &&
    newer.entries[0].value.length() == 2 && newer.entries[1].value.data() == oldWire+32 &&
    !newer.entries[1].value.length());
  ZuCheck(newer.siblings.length() == 1 && newer.siblings[0].id == 0x5678 &&
    newer.payload.data() == oldWire+44 && newer.payload.length() == 2);

  auto entries = view<NewerGroupMessage>(oldWire).get<ZfField(NewerGroup, entries)>();
  ZuCheck(entries && entries.value.count() == 2);
  if (!entries || entries.value.count() != 2) return;
  auto i = entries.value.begin();
  auto first = *i;
  auto second = *++i;
  ZuCheck(first.block().length() == 4 && second.block().length() == 4 &&
    first.get<ZfField(Newer, inPadding)>().state == Presence::Absent &&
    second.get<ZfField(Newer, inPadding)>().state == Presence::Absent &&
    second.get<ZfField(Newer, appended)>().state == Presence::Absent);

  OlderGroup older;
  auto newOld = load<OlderGroupMessage>(newWire, older);
  ZuCheck(newOld && newOld.extent == sizeof(newWire) && older.entries.length() == 2);
  if (!newOld || older.entries.length() != 2) return;
  ZuCheck(older.entries[0].key == 3 && older.entries[1].key == 5 &&
    older.entries[0].value.data() == newWire+27 && older.entries[0].value[0] == 'A' &&
    older.entries[1].value.data() == newWire+36 && !older.entries[1].value.length());
  ZuCheck(older.siblings.length() == 1 && older.siblings[0].id == 0x5678 &&
    older.payload.data() == newWire+48 && older.payload.length() == 2);

  auto oldEntries = view<OlderGroupMessage>(newWire).get<ZfField(OlderGroup, entries)>();
  ZuCheck(oldEntries && oldEntries.value.count() == 2);
  if (!oldEntries || oldEntries.value.count() != 2) return;
  auto j = oldEntries.value.begin();
  ZuCheck((*j).block().length() == 6 && (*++j).block().length() == 6);

  auto loaded = load<NewerGroupMessage>(newWire, newer);
  ZuCheck(loaded && newer.entries.length() == 2);
  if (!loaded || newer.entries.length() != 2) return;
  ZuCheck(newer.entries[0].inPadding == 9 && newer.entries[1].inPadding == 0x42 &&
    newer.entries[0].appended == UINT16_MAX && newer.entries[1].appended == 0x4567);
  uint8_t output[sizeof(newWire)];
  auto saved = save<NewerGroupMessage>(output, newer);
  ZuCheck(saved && saved.extent == sizeof(newWire) && ZuBSpan(output) == ZuBSpan(newWire));
}

struct MixedDimensions {
  uint8_t	blockLength;
  uint32_t	count;
  uint16_t	groups;
  uint8_t	data;
};
ZfStruct(, (MixedDimensions, SBE),
  (blockLength,	(SBE::DimensionField<DimensionMember::BlockLength>),	UInt8),
  (count,	(SBE::DimensionField<DimensionMember::NumInGroup>),	UInt32),
  (groups,	(SBE::DimensionField<DimensionMember::NumGroups>),	UInt16),
  (data,	(SBE::DimensionField<DimensionMember::NumVarData>),	UInt8));

struct MixedGroup { ZtArray<Leaf> entries; };
ZfStruct(, (MixedGroup, SBE), (entries, ((SBE::Group<Leaf, MixedDimensions>)), UDTVec));
using MixedGroupMT = MT<MixedGroup, 7, 47, Schema<0, ByteOrder::Big, Header6>>;

static void mixedDimensions()
{
  ZuTestScope(mixedDimensions);
  constexpr uint8_t golden[] = {
    0, 0, 0, 47, 0, 7, 0, 0, 0, 1, 0, 0,
    2, 0, 0, 0, 2, 0, 0, 1,
    0x12, 0x34, 1, 0xff, 0x56, 0x78, 0
  };
  MixedGroup decoded;
  auto received = load<MixedGroupMT>(golden, decoded);
  ZuCheck(received && received.extent == sizeof(golden) && decoded.entries.length() == 2,
    (return));
  ZuCheck(decoded.entries[0].price == 0x1234 && decoded.entries[0].data.data() == golden + 23 &&
    decoded.entries[0].data[0] == 0xff && decoded.entries[1].price == 0x5678 &&
    !decoded.entries[1].data.length());
  uint8_t output[sizeof(golden)];
  auto saved = save<MixedGroupMT>(output, decoded);
  ZuCheck(saved && saved.extent == sizeof(golden) && ZuBSpan(output) == ZuBSpan(golden));
}

struct EmptyEntry { };
ZfStruct(, (EmptyEntry, SBE));

struct EmptyGroup {
  ZtArray<EmptyEntry>	entries;
  ZuBSpan		payload;
};
ZfStruct(, (EmptyGroup, SBE),
  (entries,	((SBE::Group<EmptyEntry, Dimensions4>)),	UDTVec),
  (payload,	(SBE::VarData<uint8_t>),			Bytes));
using EmptyGroupMessage = MT<EmptyGroup, 7, 47, Schema<0, ByteOrder::Little, Header6>>;

static void zeroWidthBudget()
{
  ZuTestScope(zeroWidthBudget);
  constexpr uint8_t wire[] = {
    0, 0, 47, 0, 7, 0, 0, 0, 1, 0, 1, 0,
    0, 0, 2, 0, 0, 0, 0, 0,
    1, 'X'
  };
  auto limited = verify<EmptyGroupMessage>(wire, Limits{.entries = 1});
  ZuCheck(limited.status == Status::WorkLimit && limited.offset == 20);
  auto checked = verify<EmptyGroupMessage>(wire, Limits{.entries = 2});
  ZuCheck(checked && checked.extent == sizeof(wire));
  auto root = view<EmptyGroupMessage>(wire);
  auto entries = root.get<ZfField(EmptyGroup, entries)>();
  auto payload = root.get<ZfField(EmptyGroup, payload)>();
  ZuCheck(entries && entries.value.count() == 2 && payload && payload.value.data() == wire+21);
}

struct Shared {
  ZuBox<uint16_t>	number;
  ZuBSpan	payload;
};
ZfStruct(, Shared, (number,, UInt16), (payload,, Bytes));
ZfStructRender(, Shared, FIX,
  (number, FIX::ID<34>, FIX::Opt), (payload, FIX::ID<95>, FIX::Binary<96>));
ZfStructRender(, Shared, SBE, (number, SBE::Opt), (payload, SBE::VarData<uint8_t>));
using SharedMessage = MT<Shared, 7, 45>;

static void sharedFacets()
{
  ZuTestScope(sharedFacets);
  const uint8_t data[] = {'A', 1, 0, '=', 'B'};
  const char fixed[] = "95=5\1" "96=A\1\0=B\1";
  Shared original{.payload = data};
  char text[sizeof(fixed)-1];
  Zfix::Fmt::Sink sink{{text, sizeof(text)}};
  ZuCheck(Zfix::Fmt::save(sink, original) &&
    sink.data() == ZuCSpan(fixed, sizeof(fixed)-1));
  Shared fromFIX;
  ZuCheck(!Zfix::Fmt::load(fromFIX, sink.data()) && !*fromFIX.number &&
    fromFIX.payload == ZuBSpan(data));

  constexpr uint8_t sbe[] = {
    2, 0, 45, 0, 7, 0, 0, 0, 0xff, 0xff, 5, 'A', 1, 0, '=', 'B'
  };
  uint8_t binary[sizeof(sbe)];
  auto written = save<SharedMessage>(binary, original);
  ZuCheck(written && ZuBSpan(binary) == ZuBSpan(sbe));
  Shared fromSBE;
  ZuCheck(load<SharedMessage>(sbe, fromSBE) && !*fromSBE.number &&
    fromSBE.payload.data() == sbe+11 && fromSBE.payload == ZuBSpan(data));
}

static uint64_t heapAllocations()
{
  uint64_t allocations = 0;
  Ztc::HeapMgr::all(Ztc::HeapMgr::AllFn{&allocations, [](uint64_t *total, Ztc::Heap *heap) {
    Ztc::HeapTelemetry data;
    heap->telemetry(data);
    *total += data.cacheAllocs + data.heapAllocs;
  }});
  return allocations;
}

static void borrowedReads()
{
  ZuTestScope(borrowedReads);
  uint64_t before = heapAllocations();
  unsigned total = 0;
  for (unsigned i = 0; i < 16; ++i) {
    auto quote = view<QuoteMessage>(QuoteWire);
    total += quote.get<ZfField(Quote, instrument)>().value;
    auto parents = view<BranchMessage>(BranchWire).get<ZfField(Branches, parents)>();
    for (auto parent : parents.value) {
      auto children = parent.get<ZfField(Parent, children)>();
      for (auto child : children.value) total += child.get<ZfField(Leaf, price)>().value;
    }
  }
  uint64_t after = heapAllocations();
  ZuCheck(before == after);
  ZuCheck(total == 16*(0x01020304 + 0x1234));
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(quoteAndConcat);
  ZuTestCall(depthFirst);
  ZuTestCall(versionPairs);
  ZuTestCall(groupVersionPairs);
  ZuTestCall(mixedDimensions);
  ZuTestCall(zeroWidthBudget);
  ZuTestCall(sharedFacets);
  ZuTestCall(borrowedReads);
  return 0;
}
