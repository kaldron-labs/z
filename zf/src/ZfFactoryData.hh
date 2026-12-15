//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Persistent records for ZfFactory. References are indexes within the saved data.

#ifndef ZfFactoryData_HH
#define ZfFactoryData_HH

#ifndef ZfLib_HH
#include <zof/ZfLib.hh>
#endif

#include <zof/ZuCmp.hh>
#include <zof/ZuDerive.hh>

#include <zof/ZmRBTree.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>

#include <zof/ZfStruct.hh>

namespace ZuFacet { struct JSON; }

struct ZfFactoryEntry {
  ZtString<>	name;
  int		value = 0;
};
ZfStruct(ZfAPI, (ZfFactoryEntry, JSON),
  (name,,	String),
  (value,,	Int32));

ZuDerive(ZfFactoryEntries, (ZtArray<ZfFactoryEntry, ZtArrayHeapID<"ZfFactory.Entries">>));

// Only the name-to-ordinal map is serialized. Reverse lookups borrow its keys.
class ZfAPI ZfFactoryMap {
  ZmRBTreeKVDerive(Names, ZtString<>, int, ZmRBTreeHeapID<"ZfFactory.Names">);
  ZmRBTreeKVDerive(Values, int, ZuCSpan, ZmRBTreeHeapID<"ZfFactory.MapValues">);

public:
  ZfFactoryMap() = default;
  ZfFactoryMap(const ZfFactoryMap &);
  ZfFactoryMap &operator =(const ZfFactoryMap &);
  ZfFactoryMap(ZfFactoryMap &&) = default;
  ZfFactoryMap &operator =(ZfFactoryMap &&) = default;

  void add(ZuCSpan, int);
  ZfFactoryEntries entries() const;
  void entries(const ZfFactoryEntries &);
  auto values() const { return m_values.citer(); }
  ZuCSpan name(int) const;
  int value(ZuCSpan) const;

private:
  Names		m_names;
  Values	m_values;
};

template <typename Base>
struct ZfFactoryMapT : public Base {
  ZtString<>	name;
  ZfFactoryMap	map;

  ZfFactoryMapT() = default;
  explicit ZfFactoryMapT(ZuCSpan id) : name{id} { }
  ZfFactoryMapT(const Base &src) : name{ZuCSpan{src.id()}} {
    src.all([this](ZuCSpan key, int i) { map.add(key, i); });
  }
  const char *id() const final { return name.data(); }
  void all(const ZfVFieldMap::Fn &fn) const final {
    auto it = map.values();
    while (auto node = it()) fn(node->val(), node->key());
  }
};

struct ZfFactoryEnum : public ZfFactoryMapT<ZfVFieldEnum> {
  using ZfFactoryMapT::ZfFactoryMapT;
  ZuCSpan print(int i) const final { return map.name(i); }
  int scan(ZuCSpan s) const final { return map.value(s); }
};

struct ZfAPI ZfFactoryFlags : public ZfFactoryMapT<ZfVFieldFlags> {
  using ZfFactoryMapT::ZfFactoryMapT;
  void print(uint128_t, ZuVStream &, const ZtVFmt &) const final;
  uint128_t scan(ZuCSpan, const ZtVFmt &) const final;
};

ZfStruct(ZfAPI, (ZfFactoryEnum, JSON),
  (name, (Name<"id">),					String),
  ((map, AliasFn, map.entries, map.entries), (Mutable),	UDTVec));
ZfStruct(ZfAPI, (ZfFactoryFlags, JSON),
  (name, (Name<"id">),					String),
  ((map, AliasFn, map.entries, map.entries), (Mutable),	UDTVec));

struct ZfFactoryFmt {
  ZtString<>	flagsDelim;
  int		just = 0;
  unsigned	width = 0;
  int		pad = -1;
  int		ndp = 0;
  int		trim = 0;
  int		comma = 0;
  unsigned	timeFmt = 0;
  unsigned	timeUnit = 0;
  int		timeNDP = 0;
  unsigned	bytesFmt = 0;
  bool		hex = false;
  bool		upper = false;
  bool		alt = false;
  bool		numberString = false;
};

ZfStruct(ZfAPI, (ZfFactoryFmt, JSON),
  (flagsDelim,,		String),
  (just,,		Int32),
  (width,,		UInt32),
  (pad,,		Int32),
  (ndp,,		Int32),
  (trim,,		Int32),
  (comma,,		Int32),
  (timeFmt,,		UInt32),
  (timeUnit,,		UInt32),
  (timeNDP,,		Int32),
  (bytesFmt,,		UInt32),
  (hex,,		Bool),
  (upper,,		Bool),
  (alt,,		Bool),
  (numberString,,	Bool));

struct ZfFactoryField {
  ZtString<>	id;
  ZtString<>	name;
  ZfFactoryFmt	fmt;
  ZtString<>	deflt;
  ZtString<>	minimum;
  ZtString<>	maximum;
  uint64_t	keys = 0;
  uint64_t	group = 0;
  uint64_t	descend = 0;
  unsigned	type = 0;
  unsigned	props = 0;
  int		ctor = -1;
  int		ndp = ZuCmp<int8_t>::null();
  bool		writable = true;
  bool		save = true;
  bool		optional = false;
  bool		boxed = false;
  bool		hasNumberFmt = false;
  bool		hasTimeFmt = false;
};

ZfStruct(ZfAPI, (ZfFactoryField, JSON),
  (id,,			String),
  (name,,		String),
  (fmt,,		UDT),
  (deflt, (Opt),	String),
  (minimum, (Opt),	String),
  (maximum, (Opt),	String),
  (keys, (Hex),		UInt64),
  (group, (Hex),	UInt64),
  (descend, (Hex),	UInt64),
  (type,,		UInt32),
  (props,,		UInt32),
  (ctor,,		Int32),
  (ndp,,		Int32),
  (writable,,		Bool),
  (save,,		Bool),
  (optional,,		Bool),
  (boxed,,		Bool),
  (hasNumberFmt,,	Bool),
  (hasTimeFmt,,		Bool));

struct ZfFactoryType {
  int		code = -1;
  unsigned	props = 0;
  unsigned	info = 0;	// enum, flags or nested schema index, selected by code and props
};

ZfStruct(ZfAPI, (ZfFactoryType, JSON),
  (code,,	Int32),
  (props,,	UInt32),
  (info,,	UInt32));

struct ZfFactorySchema {
  ZuDerive(Enums, (ZtArray<ZfFactoryEnum, ZtArrayHeapID<"ZfFactory.Enums">>));
  ZuDerive(Flags, (ZtArray<ZfFactoryFlags, ZtArrayHeapID<"ZfFactory.Flags">>));
  ZuDerive(UDTs, (ZtArray<unsigned, ZtArrayHeapID<"ZfFactory.UDTs">>));
  ZuDerive(Types, (ZtArray<ZfFactoryType, ZtArrayHeapID<"ZfFactory.Types">>));
  ZuDerive(Fields, (ZtArray<ZfFactoryField, ZtArrayHeapID<"ZfFactory.Fields">>));

  Enums		enums;
  Flags		flags;
  UDTs		udts;
  Types		types;
  Fields	fields;
  bool		finished = false;
};

ZfStruct(ZfAPI, (ZfFactorySchema, JSON),
  (enums, (Mutable),	UDTVec),
  (flags, (Mutable),	UDTVec),
  (udts, (Mutable),	UInt32Vec),
  (types, (Mutable),	UDTVec),
  (fields, (Mutable),	UDTVec),
  (finished,,		Bool));

// Each nested schema precedes its uses. The root comes last.
ZuDerive(ZfFactorySchemas, (ZtArray<ZfFactorySchema, ZtArrayHeapID<"ZfFactory.Schemas">>));

#endif /* ZfFactoryData_HH */
