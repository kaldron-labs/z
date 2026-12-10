//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZfixSBELayout_HH
#define ZfixSBELayout_HH

// Internal layout support, included by ZfixSBE.hh after the scalar codec.

namespace ZfixSBE {
  struct Dimensions2;
}

namespace ZuFieldProp::SBE {
  template <
    typename Length, uint64_t Max = uint64_t(ZuCmp<Length>::maximum()), uint64_t Min = 0>
  struct VarData {
    using Wire = Length;
    static constexpr uint64_t Minimum = Min;
    static constexpr uint64_t Maximum = Max;
  };
  template <typename Entry, typename Dimensions = ZfixSBE::Dimensions2>
  struct Group { using Object = Entry; using Header = Dimensions; };
  struct Inline { };
  struct FixedExtensions { };
  template <typename> struct Facet { };
  template <unsigned> struct DimensionField { };
}

namespace ZfixSBE {

struct Composite { };

struct Limits {
  uint64_t	entries = 65536;
  unsigned	depth = 64;
};

namespace DimensionMember {
  enum { BlockLength, NumInGroup, NumGroups, NumVarData, N };
}

struct Dimensions2 {
  uint16_t	blockLength = 0;
  uint16_t	numInGroup = 0;
};

ZfStruct(, (Dimensions2, SBE),
  (blockLength, (SBE::DimensionField<DimensionMember::BlockLength>), UInt16),
  (numInGroup, (SBE::DimensionField<DimensionMember::NumInGroup>), UInt16));

struct Dimensions4 {
  uint16_t	blockLength = 0;
  uint16_t	numInGroup = 0;
  uint16_t	numGroups = 0;
  uint16_t	numVarData = 0;
};

ZfStruct(, (Dimensions4, SBE),
  (blockLength, (SBE::DimensionField<DimensionMember::BlockLength>), UInt16),
  (numInGroup, (SBE::DimensionField<DimensionMember::NumInGroup>), UInt16),
  (numGroups, (SBE::DimensionField<DimensionMember::NumGroups>), UInt16),
  (numVarData, (SBE::DimensionField<DimensionMember::NumVarData>), UInt16));

template <typename Record> class RecordView;
template <typename Record> class GroupView;

namespace Detail {

enum { Fixed, Inline, Group, Data };

struct Counts {
  uint64_t	groups = 0;
  uint64_t	data = 0;
  bool		hasGroups = false;
  bool		hasData = false;
};

struct RecordPosition {
  uint64_t	start = 0;
  uint64_t	blockLength = 0;
  uint64_t	version = 0;
  Counts	counts;
  uint64_t	schemaVersion = 0;
};

struct Scan {
  ZuBSpan	input;
  Limits	limits;
  uint64_t	at = 0;
  Result	error;
  bool		checked = true;
  bool		selected = false;

  bool fail(unsigned status, uint64_t offset) {
    error = {status, offset, 0};
    return false;
  }
  bool take(uint64_t width) {
    if (width > input.length() - at) return fail(Status::Truncated, input.length());
    at += width;
    return true;
  }
  bool entry(unsigned depth) {
    if (!limits.entries || depth > limits.depth) return fail(Status::WorkLimit, at);
    --limits.entries;
    return true;
  }
  Result result() const {
    return error ? Result{Status::OK, 0, at} : error;
  }
};

struct Output {
  ZuSpan<uint8_t>	bytes;
  uint64_t		at = 0;
  Result		error;
  bool			measuring = false;

  bool fail(unsigned status, uint64_t offset) {
    error = {status, offset, 0};
    return false;
  }
  bool take(uint64_t width) {
    if (measuring) {
      if (width > UINT64_MAX - at) return fail(Status::Range, at);
    } else if (width > bytes.length() - at) {
      return fail(Status::Capacity, bytes.length());
    }
    at += width;
    return true;
  }
  Result result() const {
    return error ? Result{Status::OK, 0, at} : error;
  }
};

struct SkipField {
  template <typename F, typename V> void operator()(V &&) const { }
};

template <typename O, typename Facet, unsigned Order> struct Record;

template <typename O, typename Facet, typename Props,
  bool = ZuFieldProp::HasType<Props, SBE::Facet>{}>
struct NestedFacet {
  using Type = ZuIf<ZuFields<O, Facet>::N != 0, Facet, ZuFacet::SBE>;
};
template <typename O, typename Facet, typename Props>
struct NestedFacet<O, Facet, Props, true> {
  using Type = ZuFieldProp::GetType<Props, SBE::Facet>;
};

template <typename P> struct IsGroup : public ZuFalse { };
template <typename O, typename H>
struct IsGroup<SBE::Group<O, H>> : public ZuTrue { };

template <typename P> struct IsVarData : public ZuFalse { };
template <typename L, uint64_t Max, uint64_t Min>
struct IsVarData<SBE::VarData<L, Max, Min>> : public ZuTrue { };

template <typename F> struct Structure {
  using Native = ZuDecay<typename F::T>;
  using Props = ZfValueProps<Native, typename F::Props>;
  using Groups = ZuTypeGrep<IsGroup, Props>;
  using DataFields = ZuTypeGrep<IsVarData, Props>;
  enum {
    IsInline = ZuTypeIn<SBE::Inline, Props>{} ||
      ZuIsSame<typename Format<Native, void>::Type, Composite>{},
    Kind = Groups::N ? Group : DataFields::N ? Data : IsInline ? Inline : Fixed,
    Since = getProp<typename F::Props, SBE::SinceVersion, 0U>()
  };
  static_assert(!(Groups::N && (DataFields::N || IsInline)) &&
    !(DataFields::N && IsInline), "contradictory SBE field placement");
};

template <typename O, unsigned Order> struct DimensionLayout :
    Layout<O, ZuFacet::SBE, Order> {
  using Base = Layout<O, ZuFacet::SBE, Order>;

  struct Slots {
    HeaderSlot	field[DimensionMember::N]{};
    bool		valid = true;
  };
  static constexpr Slots Slots_ = [] {
    Slots slots;
    ZuUnroll::all<typename Base::Fields>([&slots]<typename F>() {
      using Code = Field<F, ZuFacet::SBE, Order>;
      if constexpr (ZuFieldProp::HasValue<typename F::Props, SBE::DimensionField>{}) {
	constexpr unsigned role = getProp<typename F::Props, SBE::DimensionField, 0U>();
	static_assert(role < DimensionMember::N, "unknown SBE dimension role");
	static_assert(ZuTraits<typename Code::Wire>::IsIntegral &&
	  !ZuTraits<typename Code::Wire>::IsSigned && !Code::Optional &&
	  !Code::Constant && !Code::Since && Code::Count == 1,
	  "SBE dimension role requires an unversioned required unsigned scalar");
	auto &slot = slots.field[role];
	if (slot.width) slots.valid = false;
	slot = {Base::template offset<F>(), unsigned(Code::Width), Code::Order};
      }
    });
    for (unsigned i = 0; i <= DimensionMember::NumInGroup; ++i)
      if (!slots.field[i].width) slots.valid = false;
    return slots;
  }();
  static_assert(Slots_.valid, "missing or duplicate SBE dimension role");

  template <unsigned Role>
  static uint64_t get(const uint8_t *p) {
    constexpr auto slot = Slots_.field[Role];
    if constexpr (!slot.width) return 0;
    else if constexpr (slot.width == 1) return p[slot.offset];
    else if constexpr (slot.width == 2) return read<uint16_t, slot.order>(p + slot.offset);
    else if constexpr (slot.width == 4) return read<uint32_t, slot.order>(p + slot.offset);
    else return read<uint64_t, slot.order>(p + slot.offset);
  }

  template <unsigned Role>
  static bool put(Output &out, uint64_t start, uint64_t value) {
    constexpr auto slot = Slots_.field[Role];
    if constexpr (slot.width) {
      if constexpr (slot.width < 8)
	if (value >= (uint64_t(1) << (slot.width << 3)))
	  return out.fail(Status::Range, start + slot.offset);
      if (out.measuring) return true;
      auto p = out.bytes.data() + start + slot.offset;
      if constexpr (slot.width == 1) *p = uint8_t(value);
      else if constexpr (slot.width == 2) write<uint16_t, slot.order>(p, uint16_t(value));
      else if constexpr (slot.width == 4) write<uint32_t, slot.order>(p, uint32_t(value));
      else write<uint64_t, slot.order>(p, value);
    }
    return true;
  }
};

template <typename F, typename Facet, unsigned Order, unsigned Kind_ = Structure<F>::Kind>
struct Node : Field<F, Facet, Order> {
  using Code = Field<F, Facet, Order>;
  using Wire = Code::Wire;
  enum { Kind = Fixed };
  static auto get(ZuBSpan input, RecordPosition pos, uint64_t field, unsigned i) {
    if (pos.version < Code::Since || i >= Code::Count) return Value<Wire>{};
    if constexpr (Code::Constant) return Code::get(nullptr, pos.version, i);
    else return Code::get(input.data() + pos.start + field, pos.version, i);
  }

  static bool check(Scan &scan, RecordPosition pos, uint64_t field) {
    if constexpr (!Code::Constant) {
      if constexpr (Code::Optional && Code::Array)
	if (get(scan.input, pos, field, 0).state == Presence::Null) return true;
      for (unsigned i = 0; i < Code::Count; ++i) {
	auto value = get(scan.input, pos, field, i);
	if (value && !Code::validSlot(value.value))
	  return scan.fail(Status::Range, pos.start + field + uint64_t(i)*sizeof(Wire));
      }
    }
    return true;
  }

  static bool isNull(ZuBSpan input, RecordPosition pos, uint64_t field) {
    return Code::isNull(get(input, pos, field, 0).value);
  }
  template <typename Object>
  static bool isNativeNull(const Object &object, uint64_t) {
    return Code::nativeNull(F::get(object));
  }

  template <typename Object>
  static bool setNativeNull(Object &object, uint64_t) {
    if constexpr (!ZfFieldWritable<F>{}) return false;
    else {
      typename Code::Native native{};
      if constexpr (!Code::Array)
	if (!Code::load({Presence::Null, Code::null()}, native)) return false;
      F::set(object, ZuMv(native));
      return true;
    }
  }

  static bool setNull(Output &out, uint64_t pos, uint64_t) {
    if constexpr (Code::NoNull) return out.fail(Status::Required, pos);
    else {
      write<Wire, Code::Order>(out.bytes.data() + pos, Code::null());
      return true;
    }
  }

  template <template <typename> class Filter, typename Object>
  static bool put(Output &out, uint64_t pos, const Object &object, uint64_t) {
    auto status = Code::template save<Filter<F>{}>(out.bytes.data() + pos, object);
    return status == Status::OK || out.fail(status, pos);
  }

};

template <typename F, typename Facet, unsigned Order>
struct Node<F, Facet, Order, Inline> : Structure<F> {
  using Meta = Structure<F>;
  using Native = Meta::Native;
  using Props = Meta::Props;
  using ChildFacet = NestedFacet<Native, Facet, Props>::Type;
  enum {
    Kind = Inline,
    ChildOrder = getProp<Props, SBE::ByteOrder, Order>(),
    Optional = getProp<Props, SBE::Optional, false>()
  };
  using Record = Detail::Record<Native, ChildFacet, ChildOrder>;
  static constexpr uint64_t Width =
    getProp<Props, SBE::BlockLength, Record::BlockLength>();
  static_assert(Width >= Record::BlockLength, "SBE inline composite block is too short");
  static_assert(!Record::HasTail, "SBE inline composite contains a variable field");

  using View = RecordView<Record>;
  static auto get(ZuBSpan input, RecordPosition pos, uint64_t field, unsigned i) {
    if (i || pos.version < Meta::Since) return Value<View>{};
    RecordPosition child{pos.start + field, Width, pos.version, {}, pos.schemaVersion};
    View view{input, child};
    if constexpr (Optional)
      if (Record::isNull(input, child)) return Value<View>{Presence::Null, view};
    return Value<View>{Presence::Value, view};
  }

  static bool check(Scan &scan, RecordPosition pos, uint64_t field) {
    RecordPosition child{pos.start + field, Width, pos.version, {}, pos.schemaVersion};
    if (Record::isNull(scan.input, child))
      return Optional || scan.fail(Status::Range, child.start);
    return Record::verifyFixed(scan, child);
  }

  static bool isNull(ZuBSpan input, RecordPosition pos, uint64_t field) {
    return Record::isNull(input, {pos.start + field, Width, pos.version, {}, pos.schemaVersion});
  }
  template <typename Object>
  static bool isNativeNull(const Object &object, uint64_t version) {
    return Record::isNativeNull(F::get(object), version);
  }
  template <typename Object> static bool setNativeNull(Object &object, uint64_t version) {
    if constexpr (!ZfFieldWritable<F>{}) return false;
    else {
      Native native{};
      if (!Record::setNativeNull(native, version)) return false;
      F::set(object, ZuMv(native));
      return true;
    }
  }
  static bool setNull(Output &out, uint64_t pos, uint64_t version) {
    return Record::setNull(out, pos, version);
  }

  static bool load(Value<View> value, Native &to) {
    if (!value) {
      if (value.state == Presence::Absent) {
	if constexpr (ZuFieldProp::HasDeflt<Props>{})
	  to = Native(ZuFieldProp::GetDeflt<Props>::deflt());
	else if constexpr (!ZuIsSame<decltype(F::deflt()), void>{}) to = Native(F::deflt());
      } else {
	to = Native{};
	return Record::setNativeNull(to, value.value.position().version);
      }
      return true;
    }
    return Record::template apply<ZfFieldFilter::Load>(value.value, to);
  }

  template <template <typename> class Filter, typename Object>
  static bool put(Output &out, uint64_t pos, const Object &object, uint64_t version) {
    if constexpr (!Filter<F>{})
      return Optional ? setNull(out, pos, version) : out.fail(Status::Required, pos);
    else {
      const auto &native = F::get(object);
      if constexpr (Optional)
	if (Record::isNativeNull(native, version)) return setNull(out, pos, version);
      return Record::template writeFixed<ZfFieldFilter::Save>(out, pos, native, version);
    }
  }
};

template <typename F, typename Facet, unsigned Order>
struct Node<F, Facet, Order, Data> : Structure<F> {
  using Meta = Structure<F>;
  using Native = Meta::Native;
  using Props = Meta::Props;
  using Encoding = ZuType<Meta::DataFields::N - 1, typename Meta::DataFields>;
  using Wire = Encoding::Wire;
  enum { Kind = Data, DataOrder = getProp<Props, SBE::ByteOrder, Order>() };
  static constexpr uint64_t Width = 0;
  static_assert(Primitive<Wire> && ZuTraits<Wire>::IsIntegral && !ZuTraits<Wire>::IsSigned,
    "SBE data length must be an unsigned scalar");
  static_assert(Encoding::Minimum <= Encoding::Maximum &&
    Encoding::Maximum <= uint64_t(ZuCmp<Wire>::maximum()),
    "invalid SBE data length range");

  template <typename Visit>
  static bool walk(Scan &scan, RecordPosition, unsigned, Visit &visit) {
    auto start = scan.at;
    if (!scan.take(sizeof(Wire))) return false;
    uint64_t size = read<Wire, DataOrder>(scan.input.data() + start);
    if (!validLength(size)) return scan.fail(Status::Range, start);
    auto payload = scan.at;
    if (!scan.take(size)) return false;
    visit.template operator()<F>(Value<ZuBSpan>{Presence::Value,
      {scan.input.data() + payload, size}});
    return true;
  }

  static bool load(Value<ZuBSpan> value, Native &to) {
    if (!value) {
      if constexpr (ZuFieldProp::HasDeflt<Props>{})
	to = Native(ZuFieldProp::GetDeflt<Props>::deflt());
      else if constexpr (!ZuIsSame<decltype(F::deflt()), void>{}) to = Native(F::deflt());
      return true;
    }
    auto bytes = value.value;
    if constexpr (F::Code == ZfFieldTC::String)
      to = Native(ZuCSpan{reinterpret_cast<const char *>(bytes.data()), bytes.length()});
    else to = Native(bytes);
    return true;
  }

  template <template <typename> class Filter, typename Object>
  static bool put(Output &out, uint64_t, const Object &object, uint64_t) {
    if constexpr (!Filter<F>{}) return putBytes(out, {});
    else {
      const auto &native = F::get(object);
      if constexpr (F::Code == ZfFieldTC::String) {
	ZuCSpan text{native};
	return putBytes(out, {reinterpret_cast<const uint8_t *>(text.data()), text.length()});
      } else return putBytes(out, ZuBSpan{native});
    }
  }

private:
  static bool validLength(uint64_t size) {
    return size >= Encoding::Minimum && size <= Encoding::Maximum;
  }

  static bool putBytes(Output &out, ZuBSpan bytes) {
    auto size = bytes.length();
    auto start = out.at;
    if (!validLength(size)) return out.fail(Status::Range, start);
    if (!out.take(sizeof(Wire)) || !out.take(size)) return false;
    if (out.measuring) return true;
    auto p = out.bytes.data() + start;
    write<Wire, DataOrder>(p, Wire(size));
    if (size) memcpy(p + sizeof(Wire), bytes.data(), size);
    return true;
  }
};

template <typename F, typename Facet, unsigned Order>
struct Node<F, Facet, Order, Group> : Structure<F> {
  using Meta = Structure<F>;
  using Native = Meta::Native;
  using Props = Meta::Props;
  using Spec = ZuType<Meta::Groups::N - 1, typename Meta::Groups>;
  using Object = Spec::Object;
  using EntryFacet = NestedFacet<Object, Facet, Props>::Type;
  enum { Kind = Group, EntryOrder = getProp<Props, SBE::ByteOrder, Order>() };
  using Record = Detail::Record<Object, EntryFacet, EntryOrder>;
  using Dim = DimensionLayout<typename Spec::Header, EntryOrder>;
  using View = GroupView<Record>;
  static constexpr uint64_t Width = 0;

  template <typename Visit>
  static bool walk(Scan &scan, RecordPosition pos, unsigned depth, Visit &visit) {
    auto start = scan.at;
    if (!scan.take(Dim::BlockLength)) return false;
    auto p = scan.input.data() + start;
    uint64_t count = Dim::template get<DimensionMember::NumInGroup>(p);
    RecordPosition entry{
      scan.at, Dim::template get<DimensionMember::BlockLength>(p), pos.version,
      {Dim::template get<DimensionMember::NumGroups>(p),
	Dim::template get<DimensionMember::NumVarData>(p),
	bool(Dim::Slots_.field[DimensionMember::NumGroups].width),
	bool(Dim::Slots_.field[DimensionMember::NumVarData].width)},
      pos.schemaVersion
    };
    auto group = Value<View>{Presence::Value, View{scan.input, entry, count}};
    if (!scan.checked) {
      visit.template operator()<F>(group);
      if (scan.selected) return true;
    }
    SkipField skip;
    for (uint64_t i = 0; i < count; ++i) {
      entry.start = scan.at;
      if (!scan.entry(depth + 1) || !Record::walk(scan, entry, depth + 1, skip)) return false;
    }
    if (scan.checked) visit.template operator()<F>(group);
    return true;
  }

  static bool load(Value<View> value, Native &to) {
    if (!value) {
      if constexpr (ZuFieldProp::HasDeflt<Props>{})
	to = Native(ZuFieldProp::GetDeflt<Props>::deflt());
      else if constexpr (!ZuIsSame<decltype(F::deflt()), void>{}) to = Native(F::deflt());
      return true;
    }
    Native collection;
    for (auto entry : value.value) {
      auto decoded = Record::construct(entry);
      if (!decoded.template is<Object>()) return false;
      collection.push(ZuMv(decoded.template p<Object>()));
    }
    to = ZuMv(collection);
    return true;
  }

  template <template <typename> class Filter, typename Parent>
  static bool put(Output &out, uint64_t, const Parent &object, uint64_t version) {
    auto start = out.at;
    if (!out.take(Dim::BlockLength)) return false;
    if (!out.measuring) memset(out.bytes.data() + start, 0, Dim::BlockLength);
    uint64_t count = 0;
    if constexpr (Filter<F>{}) count = F::get(object).length();
    auto counts = Record::counts(version);
    if (!Dim::template put<DimensionMember::BlockLength>(out, start, Record::BlockLength) ||
	!Dim::template put<DimensionMember::NumInGroup>(out, start, count) ||
	!Dim::template put<DimensionMember::NumGroups>(out, start, counts.groups) ||
	!Dim::template put<DimensionMember::NumVarData>(out, start, counts.data)) return false;
    if constexpr (Filter<F>{}) {
      for (const auto &entry : F::get(object))
	if (!Record::template put<ZfFieldFilter::Save>(out, entry, version)) return false;
    }
    return true;
  }
};

template <typename F, typename Facet, unsigned Order> using FieldNode = Node<F, Facet, Order>;

template <typename O, typename Facet, unsigned Order> struct Record :
    Layout<O, Facet, Order, FieldNode> {
  using Base = Layout<O, Facet, Order, FieldNode>;
  using Object = O;
  using Fields = Base::Fields;
  using View = RecordView<Record>;
  using ConstructResult = ZuUnion<Result, O>;
  template <typename F> using Code = Node<F, Facet, Order>;

  static constexpr bool HasTail = [] {
    bool found = false;
    ZuUnroll::all<Fields>([&found]<typename F>() { found |= Code<F>::Kind >= Group; });
    return found;
  }();

  static_assert([] {
    unsigned previous = Fixed;
    bool valid = true;
    ZuUnroll::all<Fields>([&previous, &valid]<typename F>() {
      constexpr unsigned kind = unsigned(Code<F>::Kind);
      if (kind >= Group && ZuFieldProp::HasValue<typename F::Props, SBE::Offset>{})
	valid = false;
      unsigned order = kind >= Group ? kind : unsigned(Fixed);
      if (order < previous) valid = false;
      previous = order;
    });
    return valid;
  }(), "invalid SBE field order or offset");

  static Counts counts(uint64_t version) {
    Counts result;
    ZuUnroll::all<Fields>([version, &result]<typename F>() {
      if constexpr (Code<F>::Kind == Group) result.groups += version >= Code<F>::Since;
      if constexpr (Code<F>::Kind == Data) result.data += version >= Code<F>::Since;
    });
    return result;
  }

  static bool verifyFixed(Scan &scan, RecordPosition pos) {
    bool ok = true;
    ZuUnroll::all<Fields>([&scan, pos, &ok]<typename F>() {
      using C = Code<F>;
      if constexpr (C::Kind < Group) {
	if (!ok || pos.version < C::Since) return;
	constexpr uint64_t field = Base::template offset<F>();
	if constexpr (C::Width) {
	  if (field > pos.blockLength || C::Width > pos.blockLength - field) {
	    ok = scan.fail(Status::Truncated, pos.start + field);
	    return;
	  }
	}
	ok = C::check(scan, pos, field);
      }
    });
    return ok;
  }

  template <typename Visit>
  static bool walk(Scan &scan, RecordPosition pos, unsigned depth, Visit &visit) {
    if (!scan.take(pos.blockLength)) return false;
    if (scan.checked && !verifyFixed(scan, pos)) return false;
    auto known = counts(pos.version);
    const bool mayExtend = pos.version > pos.schemaVersion &&
      !ZuTypeIn<SBE::FixedExtensions, ZfTypeProps<O>>{};
    if (pos.counts.hasGroups && pos.counts.groups < known.groups)
      return scan.fail(Status::UnsupportedLayout, scan.at);
    if (!walkTail<Group>(scan, pos, depth, visit)) return false;
    if (scan.selected) return true;
    if (pos.counts.hasGroups ? pos.counts.groups > known.groups : mayExtend)
      return scan.fail(Status::UnsupportedLayout, scan.at);
    if (pos.counts.hasData && pos.counts.data < known.data)
      return scan.fail(Status::UnsupportedLayout, scan.at);
    if (!walkTail<Data>(scan, pos, depth, visit)) return false;
    if (scan.selected) return true;
    if (pos.counts.hasData ? pos.counts.data > known.data : mayExtend)
      return scan.fail(Status::UnsupportedLayout, scan.at);
    return true;
  }

  static bool isNull(ZuBSpan input, RecordPosition pos) {
    return first(pos.version, [input, pos]<typename F>() {
      constexpr uint64_t field = Base::template offset<F>();
      return field <= pos.blockLength && Code<F>::Width <= pos.blockLength - field &&
	Code<F>::isNull(input, pos, field);
    });
  }

  static bool isNativeNull(const O &object, uint64_t version) {
    return first(version, [&object, version]<typename F>() {
      return Code<F>::isNativeNull(object, version);
    });
  }

  static bool setNativeNull(O &object, uint64_t version) {
    return first(version, [&object, version]<typename F>() {
      return Code<F>::setNativeNull(object, version);
    });
  }

  static bool setNull(Output &out, uint64_t pos, uint64_t version) {
    bool first = true, ok = false;
    ZuUnroll::all<Fields>([&out, pos, version, &first, &ok]<typename F>() {
      using C = Code<F>;
      if constexpr (C::Kind < Group && C::Width) {
	if (version < C::Since) return;
	auto at = pos + Base::template offset<F>();
	if (first) {
	  first = false;
	  ok = C::setNull(out, at, version);
	} else if constexpr (__is_constructible(O)) {
	  if (!ok) return;
	  // A null composite carries its first-member sentinel. Emit a trailing
	  // default where that member can represent it, including semantic nulls.
	  Output tail{out.bytes, out.at};
	  const O defaults{};
	  if (!C::template put<ZfFieldFilter::All>(tail, at, defaults, version))
	    memset(out.bytes.data() + at, 0, C::Width);
	}
      }
    });
    if (first) return out.fail(Status::Required, pos);
    return ok;
  }

  template <template <typename> class Filter>
  static bool writeFixed(Output &out, uint64_t pos, const O &object, uint64_t version) {
    bool ok = true;
    ZuUnroll::all<Fields>([&out, pos, &object, version, &ok]<typename F>() {
      using C = Code<F>;
      if constexpr (C::Kind < Group)
	if (ok && version >= C::Since)
	  ok = C::template put<Filter>(out, pos + Base::template offset<F>(), object, version);
    });
    return ok;
  }

  template <template <typename> class Filter>
  static bool put(Output &out, const O &object, uint64_t version) {
    uint64_t start = out.at;
    if (!out.take(Base::BlockLength)) return false;
    if (!out.measuring) {
      if constexpr (Base::BlockLength)
	memset(out.bytes.data() + start, 0, Base::BlockLength);
      if (!writeFixed<Filter>(out, start, object, version)) return false;
    }
    bool ok = true;
    ZuUnroll::all<Fields>([&out, &object, version, &ok]<typename F>() {
      using C = Code<F>;
      if constexpr (C::Kind >= Group)
	if (ok && version >= C::Since) ok = C::template put<Filter>(out, out.at, object, version);
    });
    return ok;
  }

  template <template <typename> class Filter>
  static bool apply(const View &view, O &object) {
    bool ok = true;
    apply<Filter>(view, object, ok);
    return ok;
  }

  template <template <typename> class Filter>
  static Result assign(const View &view, O &object, Result result) {
    apply<Filter>(view, object, result);
    return result;
  }

  template <typename ...Args>
  static ConstructResult construct(const View &view, Args &&...args) {
    return construct_(view, CtorFields{}, ZuFwd<Args>(args)...);
  }

private:
  template <typename Fn> static bool first(uint64_t version, Fn &&fn) {
    bool checked = false, result = false;
    ZuUnroll::all<Fields>([version, &fn, &checked, &result]<typename F>() {
      using C = Code<F>;
      if constexpr (C::Kind < Group && C::Width) {
	if (checked || version < C::Since) return;
	checked = true;
	result = fn.template operator()<F>();
      }
    });
    return result;
  }

  template <typename F> using CtorIndex = ZuFieldProp::GetCtor<typename F::Props>;
  using CtorFields = ZuTypeSort<CtorIndex, ZuTypeGrep<ZfFieldFilter::Ctor, Fields>>;

  template <unsigned Kind, typename Visit>
  static bool walkTail(Scan &scan, RecordPosition pos, unsigned depth, Visit &visit) {
    bool ok = true;
    ZuUnroll::all<Fields>([&scan, pos, depth, &visit, &ok]<typename F>() {
      using C = Code<F>;
      if constexpr (C::Kind == Kind)
	if (ok && !scan.selected && pos.version >= C::Since)
	  ok = C::walk(scan, pos, depth, visit);
    });
    return ok;
  }

  template <typename F>
  static bool load_(const View &view, typename Code<F>::Native &to) {
    using C = Code<F>;
    if constexpr (C::Kind == Fixed) {
      if constexpr (C::Array)
	return C::loadArray(view.template slot<F>().data(), view.position().version, to);
      else return C::load(view.template get<F>(), to);
    } else return C::load(view.template get<F>(), to);
  }

  template <typename F> static void failed(const View &, bool &ok) { ok = false; }
  template <typename F> static void failed(const View &view, Result &result) {
    uint64_t at = view.position().start;
    if constexpr (Code<F>::Kind < Group) at += Base::template offset<F>();
    else at += view.position().blockLength;
    result = {Status::Conversion, at, 0};
  }

  template <template <typename> class Filter, typename State>
  static void apply(const View &view, O &object, State &state) {
    using Selected = ZuTypeGrep<Filter, Fields>;
    ZuUnroll::all<Selected>([&view, &object, &state]<typename F>() {
      if constexpr (ZfFieldWritable<F>{}) {
	if (!state) return;
	typename Code<F>::Native value{};
	if (load_<F>(view, value)) F::set(object, ZuMv(value));
	else failed<F>(view, state);
      }
    });
  }

  template <typename ...F, typename ...Args>
  static ConstructResult construct_(const View &view, ZuTypeList<F...>, Args &&...args) {
    Result result;
    ZuTuple<typename Code<F>::Native...> values;
    [&view, &result, &values]<unsigned ...I>(ZuSeq<I...>) {
      ((result && !load_<F>(view, values.template p<I>()) ?
	  failed<F>(view, result) : void()), ...);
    }(ZuMkSeq<sizeof...(F)>{});
    if (!result) return result;
    O object = [&values, &args...]<unsigned ...I>(ZuSeq<I...>) {
      return O{ZuFwd<Args>(args)..., ZuMv(values.template p<I>())...};
    }(ZuMkSeq<sizeof...(F)>{});
    apply<ZfFieldFilter::Init>(view, object, result);
    if (!result) return result;
    return ZuMv(object);
  }
};

} // Detail

template <typename Record> class RecordView {
  using Position = Detail::RecordPosition;

public:
  RecordView() = default;
  RecordView(ZuBSpan input, Position pos) : m_input{input}, m_position{pos} { }

  const Position &position() const { return m_position; }
  ZuBSpan block() const {
    if (!m_input.data()) return {};
    return {m_input.data() + m_position.start, m_position.blockLength};
  }

  template <typename F> ZuBSpan slot() const {
    using Code = typename Record::template Code<typename Record::template Effective<F>>;
    static_assert(Code::Kind < Detail::Group, "SBE slot requires a fixed field");
    constexpr auto offset = Record::template offset<F>();
    if (!m_input.data() || m_position.version < Code::Since ||
      offset > m_position.blockLength || Code::Width > m_position.blockLength - offset) return {};
    return {m_input.data() + m_position.start + offset, Code::Width};
  }

  template <typename F> auto get(unsigned i = 0) const {
    using Effective = Record::template Effective<F>;
    using Code = Record::template Code<Effective>;
    if constexpr (Code::Kind < Detail::Group) {
      using V = decltype(Code::get(m_input, m_position, 0, i));
      if (!m_input.data()) return V{};
      if constexpr (Code::Width) if (!slot<F>().data()) return V{};
      return Code::get(m_input, m_position, Record::template offset<F>(), i);
    } else {
      using T = ZuIf<Code::Kind == Detail::Group, typename GroupValue<Code>::Type, ZuBSpan>;
      Value<T> value;
      if (!m_input.data() || m_position.version < Code::Since || i) return value;
      Detail::Scan scan{m_input, {UINT64_MAX, UINT_MAX}, m_position.start};
      scan.checked = false;
      auto visitor = [&value, &scan]<typename Field>(auto item) {
	if constexpr (ZuIsSame<Field, Effective>{}) {
	  value = ZuMv(item);
	  scan.selected = true;
	}
      };
      Record::walk(scan, m_position, 0, visitor);
      return value;
    }
  }

private:
  template <typename Code, bool = (Code::Kind == Detail::Group)>
  struct GroupValue { using Type = void; };
  template <typename Code> struct GroupValue<Code, true> {
    using Type = typename Code::View;
  };

  ZuBSpan	m_input;
  Position	m_position;
};

template <typename Record> class GroupView {
  using Position = Detail::RecordPosition;

public:
  class Iterator {
  public:
    Iterator() = default;
    Iterator(ZuBSpan input, Position pos, uint64_t n) :
	m_input{input}, m_position{pos}, m_n{n} { }

    RecordView<Record> operator *() const { return {m_input, m_position}; }

    Iterator &operator ++() {
      if (--m_n) {
	Detail::Scan scan{m_input, {UINT64_MAX, UINT_MAX}, m_position.start};
	scan.checked = false;
	Detail::SkipField skip;
	if (Record::walk(scan, m_position, 0, skip)) m_position.start = scan.at;
	else m_n = 0;
      }
      return *this;
    }
    bool operator ==(const Iterator &r) const { return m_n == r.m_n; }

  private:
    ZuBSpan	m_input;
    Position	m_position;
    uint64_t	m_n = 0;
  };

  GroupView() = default;
  GroupView(ZuBSpan input, Position first, uint64_t count) :
      m_input{input}, m_first{first}, m_count{count} { }

  uint64_t count() const { return m_count; }
  Iterator begin() const { return {m_input, m_first, m_count}; }
  Iterator end() const { return {}; }

private:
  ZuBSpan	m_input;
  Position	m_first;
  uint64_t	m_count = 0;
};

} // ZfixSBE

#endif /* ZfixSBELayout_HH */
