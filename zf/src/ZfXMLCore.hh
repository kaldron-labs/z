//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// XML structural views and shared wire codecs

#ifndef ZfXMLCore_HH
#define ZfXMLCore_HH

#ifndef ZfLib_HH
#include <zof/ZfLib.hh>
#endif

#include <zof/ZuPtr.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuTuple.hh>

#include <zof/ZmFn.hh>
#include <zof/ZmHeap.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtBuiltin.hh>

namespace ZfJSON { class AnyNode; }

namespace ZfXML {

struct Name {
  ZuCSpan	local;
  ZuCSpan	uri;

  constexpr bool operator ==(const Name &r) const {
    return local == r.local && uri == r.uri;
  }
};

struct ValueCache : public ZmHeap<ValueCache> {
friend inline ZuStringT<"ZfXML.ValueCache"> ZmHeapID(ValueCache *);

  ZuPtr<ZfJSON::AnyNode>	json;
  ZuSpan<char>			binary;
  int				binaryFmt = -1;
  bool				jsonScanned = false;

  ZfAPI ValueCache();
  ZfAPI ~ValueCache();
};

struct Attribute {
  using Cache = ZuPtr<ValueCache>;

  Name			name;
  mutable ZuSpan<char>	value;
  mutable Cache		cache;
  mutable bool		decoded = false;

  ZfAPI ValueCache &typed() const;

  // Null data indicates invalid character data. Empty values have non-null data.
  ZfAPI ZuSpan<char> text(bool terminate = false) const;
};

struct Node;

struct Content {
  ZuPtr<Node>	child;
  ZuSpan<char>	value;
  bool		cdata = false;
};

struct NodeHeapID : public ZuStringT<"ZfXML.Node"> { };

struct Node : public ZmHeap<Node> {
friend inline NodeHeapID ZmHeapID(Node *);

  template <typename T> using Array = ZtArray<T, ZtArrayHeapID_<NodeHeapID>>;
  // Most small messages use up to two attributes and one text item. Three
  // content slots also cover text on either side of one child without a spill.
  enum { AttrInline = 2, ContentInline = 3 };
  using Attrs = ZtBuiltin<Array<Attribute>, AttrInline>;
  using Contents = ZtBuiltin<Array<Content>, ContentInline>;
  using Strings = Array<Array<char>>;
  using Cache = ZuPtr<ValueCache>;

  Name			name;
  ZuSpan<char>		inner;
  Attrs			attrs;
  Contents		content;
  Strings		nsStrings;
  mutable Array<char>	joined;
  mutable ZuSpan<char>	direct;
  mutable Cache		cache;
  Node			*next = nullptr; // links pending nodes during teardown
  mutable bool		decoded = false;

  Node() = default;
  ZfAPI ~Node();
  Node(const Node &) = delete;
  Node &operator =(const Node &) = delete;

  ZfAPI const Attribute *attr(Name) const;
  ZfAPI ValueCache &typed() const;

  // Text split around a child uses node-owned backing. Other text borrows
  // writable input. Optional termination also writes the byte after the result.
  ZfAPI ZuSpan<char> text(bool terminate = false) const;
};

// Scan one UTF-8 XML document from a writable span. Return the number of bytes
// consumed (including trailing comments, instructions and whitespace), or
// {-1, nullptr} for malformed structure. Declarations requiring a DTD are
// unsupported. Scanning preserves the input. Selected text is decoded lazily.
ZfExtern ZuTuple<int64_t, ZuPtr<Node>> scan(ZuSpan<char>);

inline constexpr bool whitespace(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

namespace Escape {
  enum { Text, Attr, CDATA };
}

using Emit = ZmFn<void(ZuCSpan)>;

// Emit XML character data directly. Invalid characters return false.
// The sink may already have received some bytes.
ZfExtern bool escape(const Emit &, ZuCSpan, int mode);

} // ZfXML

#endif /* ZfXMLCore_HH */
