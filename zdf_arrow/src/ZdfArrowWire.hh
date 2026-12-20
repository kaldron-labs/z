//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

// Arrow 26.0.1 format/Schema.fbs, Message.fbs and File.fbs.

#ifndef ZdfArrowWire_HH
#define ZdfArrowWire_HH

#include <zof/ZmHash.hh>
#include <zof/Zfb.hh>

#include "ZdfArrow_.hh"

namespace ZdfArrow {
  class BodyReader;
  struct Destination;
  struct Validity;
}

namespace ZdfArrow::Wire {

namespace Type {
  enum {
    Null = 1, Int, Float, Binary, Utf8, Bool, Decimal, Date, Time, Timestamp,
    Interval, List, Struct, Union, FixedBinary, FixedList, Map, Duration,
    LargeBinary, LargeUtf8, LargeList, RunEnd, BinaryView, Utf8View, ListView, LargeListView
  };
}
namespace Kind {
  enum { Schema = 1, Dictionary, Record, Tensor, SparseTensor };
}
namespace Feature {
  enum { DictionaryReplacement = 1, CompressedBody };
}

struct Empty { };
ZfStruct(, (Empty, FB));
Zfb::AsTable<"arrow.Empty"> ZfbFmt(Empty *);

struct Int { int32_t bits; bool sign; };
ZfStruct(, (Int, FB), (bits,, Int32), (sign,, Bool));
Zfb::AsTable<"arrow.Int"> ZfbFmt(Int *);

struct Unit { int16_t unit; };
ZfStruct(, (Unit, FB), (unit,, Int16));
Zfb::AsTable<"arrow.Unit"> ZfbFmt(Unit *);

struct Time { int16_t unit; int32_t bits; };
ZfStruct(, (Time, FB), (unit, (Deflt<1>), Int16), (bits, (Deflt<32>), Int32));
Zfb::AsTable<"arrow.Time"> ZfbFmt(Time *);

struct Timestamp { int16_t unit; ZuCSpan zone; };
ZfStruct(, (Timestamp, FB), (unit,, Int16), (zone,, String));
Zfb::AsTable<"arrow.Timestamp"> ZfbFmt(Timestamp *);

struct Decimal { int32_t precision; int32_t scale; int32_t bits; };
ZfStruct(, (Decimal, FB), (precision,, Int32), (scale,, Int32), (bits, (Deflt<128>), Int32));
Zfb::AsTable<"arrow.Decimal"> ZfbFmt(Decimal *);

struct TypeTag {};
Zfb::AsUnion<"arrow.Type",
  Zfb::Alt<"Null", Empty>, Zfb::Alt<"Int", Int>, Zfb::Alt<"FloatingPoint", Unit>,
  Zfb::Alt<"Binary", Empty>, Zfb::Alt<"Utf8", Empty>, Zfb::Alt<"Bool", Empty>,
  Zfb::Alt<"Decimal", Decimal>, Zfb::Alt<"Date", Unit>, Zfb::Alt<"Time", Time>,
  Zfb::Alt<"Timestamp", Timestamp>, Zfb::Alt<"Interval", Empty>, Zfb::Alt<"List", Empty>,
  Zfb::Alt<"Struct", Empty>, Zfb::Alt<"Union", Empty>, Zfb::Alt<"FixedSizeBinary", Empty>,
  Zfb::Alt<"FixedSizeList", Empty>, Zfb::Alt<"Map", Empty>, Zfb::Alt<"Duration", Unit>,
  Zfb::Alt<"LargeBinary", Empty>, Zfb::Alt<"LargeUtf8", Empty>, Zfb::Alt<"LargeList", Empty>,
  Zfb::Alt<"RunEndEncoded", Empty>, Zfb::Alt<"BinaryView", Empty>, Zfb::Alt<"Utf8View", Empty>,
  Zfb::Alt<"ListView", Empty>, Zfb::Alt<"LargeListView", Empty>> ZfbFmt(TypeTag *);

struct Meta { ZuCSpan key; ZuCSpan value; };
ZfStruct(, (Meta, FB), (key,, String), (value,, String));
Zfb::AsTable<"arrow.KeyValue"> ZfbFmt(Meta *);

struct Encoding { int64_t id; const Int *index; bool ordered; int16_t kind; };
ZfStruct(, (Encoding, FB), (id,, Int64), (index,, UDT), (ordered,, Bool), (kind,, Int16));
Zfb::AsTable<"arrow.DictionaryEncoding"> ZfbFmt(Encoding *);

struct Field {
  ZuCSpan			name;
  bool				nullable;
  TypeTag			type;
  const Encoding		*dictionary;
  ZuSpan<const Empty *>		children;
  ZuSpan<const Meta *>		metadata;
};
ZfStruct(, (Field, FB), (name,, String), (nullable,, Bool), (type,, UDT),
  (dictionary,, UDT), (children,, UDTVec), (metadata,, UDTVec));
Zfb::AsTable<"arrow.Field"> ZfbFmt(Field *);

struct Schema {
  int16_t			endian;
  ZuSpan<const Field *>		fields;
  ZuSpan<const Meta *>		metadata;
  ZuSpan<const int64_t>		features;
};
ZfStruct(, (Schema, FB), (endian,, Int16), (fields,, UDTVec),
  (metadata,, UDTVec), (features,, Int64Vec));
Zfb::AsTable<"arrow.Schema"> ZfbFmt(Schema *);

struct Node { int64_t length; int64_t nulls; };
ZfStruct(, (Node, FB), (length,, Int64), (nulls,, Int64));
Zfb::AsStruct<"arrow.FieldNode"> ZfbFmt(Node *);

struct Range { int64_t offset; int64_t length; };
ZfStruct(, (Range, FB), (offset,, Int64), (length,, Int64));
Zfb::AsStruct<"arrow.Buffer"> ZfbFmt(Range *);

struct Compression { int8_t codec; int8_t method; };
ZfStruct(, (Compression, FB), (codec,, Int8), (method,, Int8));
Zfb::AsTable<"arrow.BodyCompression"> ZfbFmt(Compression *);

struct Record {
  int64_t			length;
  ZuSpan<const Node>		nodes;
  ZuSpan<const Range>		buffers;
  const Compression		*compression;
  ZuSpan<const int64_t>		variadic;
};
ZfStruct(, (Record, FB), (length,, Int64), (nodes,, UDTVec), (buffers,, UDTVec),
  (compression,, UDT), (variadic,, Int64Vec));
Zfb::AsTable<"arrow.RecordBatch"> ZfbFmt(Record *);

struct Dictionary { int64_t id; const Record *data; bool delta; };
ZfStruct(, (Dictionary, FB), (id,, Int64), (data,, UDT), (delta,, Bool));
Zfb::AsTable<"arrow.DictionaryBatch"> ZfbFmt(Dictionary *);

struct Header {};
Zfb::AsUnion<"arrow.MessageHeader", Zfb::Alt<"Schema", Schema>,
  Zfb::Alt<"DictionaryBatch", Dictionary>, Zfb::Alt<"RecordBatch", Record>,
  Zfb::Alt<"Tensor", Empty>, Zfb::Alt<"SparseTensor", Empty>> ZfbFmt(Header *);

struct Message { int16_t version; Header header; int64_t body; ZuSpan<const Meta *> metadata; };
ZfStruct(, (Message, FB), (version,, Int16), (header,, UDT), (body,, Int64), (metadata,, UDTVec));
Zfb::AsTable<"arrow.Message"> ZfbFmt(Message *);

struct Block { int64_t offset; int32_t metadata; int64_t body; };
ZfStruct(, (Block, FB), (offset,, Int64), (metadata,, Int32), (body,, Int64));
Zfb::AsStruct<"arrow.Block"> ZfbFmt(Block *);

struct Footer {
  int16_t			version;
  const Schema			*schema;
  ZuSpan<const Block>		dictionaries;
  ZuSpan<const Block>		records;
  ZuSpan<const Meta *>		metadata;
};
ZfStruct(, (Footer, FB), (version,, Int16), (schema,, UDT), (dictionaries,, UDTVec),
  (records,, UDTVec), (metadata,, UDTVec));
Zfb::AsTable<"arrow.Footer"> ZfbFmt(Footer *);

using Table = Zfb::TableView;
using IPCHeap = ZtArrayHeapID<"ZdfArrow.IPC">;
template <typename T> using List = ZtArray<T, IPCHeap>;
using Bytes = List<uint8_t>;
using Blocks = List<Block>;

struct Body;
struct Layout {
  using Decode = Result<> (*)(
    Destination &, BodyReader &, const Layout &, Validity &, uint64_t);
  using Encode = Result<> (*)(Body &, Codecs &, const Zdf::VColumn &, uint64_t, uint64_t);
  using Valid = bool (*)(const Zdf::VColumn &, uint64_t);

  Decode	decode = nullptr;
  Encode	encode = nullptr;
  Valid		valid = nullptr;
  int64_t	id = 0;
  int		type = -1;
  int		tag = 0;
  int		width = 0;
  int		param = 0;
  int		index = 0;
  int		indexType = -1;
  unsigned	slot = 0;
  bool		indexSigned = false;
  bool		ordered = false;
};

struct Slot {
  Layout			layout;
  ZmRef<const Zdf::VColumn>		labels;
};

using DictIDs = ZmHashKV<int64_t, unsigned,
  ZmHashID<"ZdfArrow.DictIDs", ZmHashHeapID<"ZdfArrow.DictIDs.Node">>>;

struct Dictionaries : public ZmHeap<Dictionaries>, public ZmObject {
friend inline ZuStringT<"ZdfArrow.Dictionaries"> ZmHeapID(Dictionaries *);

  DictIDs		ids;
  List<Slot>		slots;
  ZmRef<const Zdf::VColumn>	empty;
};

struct Binding {
  MetaRef		schema;
  List<Layout>		fields;
  ZmRef<Dictionaries>	dicts;
  List<Layout>		labels;
};

struct Frame {
  Table		header;
  uint64_t	meta = 0;
  uint64_t	body = 0;
  int		kind = 0;
};

struct Body {
  List<Node>	nodes;
  List<Range>	ranges;
  Bytes		bytes;
  int		codec = -1;
};

constexpr uint64_t padded(uint64_t n) { return (n + 7U) & ~uint64_t(7); }
Result<uint64_t> prefix(ZuBSpan bytes);
Result<Frame> frame(ZuBSpan metadata);
Result<Binding> bind(Table schema);
Result<Binding> bind(const Zdf::Table &layout, Metadata metadata);
bool matches(const Binding &binding, const Zdf::Table &batch);
bool sameKeys(ZuSpan<const KeyValue> a, ZuSpan<const KeyValue> b);
bool sameSchema(const Binding &a, const Binding &b);
Result<Buffer> schemaFrame(const Binding &schema, int codec, bool file);
Result<Buffer> batchFrame(const Body &body, int64_t rows, bool dict, int64_t id, bool delta);
Result<Buffer> footer(
  const Binding &schema, const Blocks &dicts, const Blocks &records, int codec);

} // ZdfArrow::Wire

namespace ZdfArrow {
  void bindConversion(Wire::Layout &layout);
}

#endif /* ZdfArrowWire_HH */
