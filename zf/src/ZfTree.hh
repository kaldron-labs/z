//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// hierarchical key/value tree
// - shared intermediate representation for YAML, TOML, Cf

#ifndef ZfTree_HH
#define ZfTree_HH

#ifndef ZfLib_HH
#include <zof/ZfLib.hh>
#endif

#include <stdint.h>

#include <zof/ZuDateTime.hh>
#include <zof/ZuPtr.hh>
#include <zof/ZuDerive.hh>

#include <zof/ZmHeap.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtBuiltin.hh>
#include <zof/ZtString.hh>

namespace ZfTree {

struct Node_HeapID : public ZuStringT<"ZfTree.Node"> { };

namespace ScalarTC {
  enum { None, String, Number, False, True, Null };
}

// node in a scan tree
class AnyNode {
  ZuDerive(LayoutString, (ZtString<ZtStringHeapID_<Node_HeapID>>));

  AnyNode() = delete;
  AnyNode(const AnyNode &) = delete;
  AnyNode &operator =(const AnyNode &) = delete;
  AnyNode(AnyNode &&) = delete;
  AnyNode &operator =(AnyNode &&) = delete;

public:
  AnyNode	*parent;
  unsigned	index;		// slot in parent, zero for the root
  int8_t	type;
  int8_t	scalarType;

  AnyNode(AnyNode *parent_, unsigned index_, int type_, int scalarType_) :
    parent{parent_}, index{index_},
    type{int8_t(type_)}, scalarType{int8_t(scalarType_)} { }
  virtual ~AnyNode() = default;

  template <typename Data>
  bool has() const;

  template <typename Data>
  decltype(auto) data(this auto &&);

  template <typename S> void path(S &s) const;

  static constexpr unsigned LNodeSize = 512;
  static constexpr unsigned SNodeSize = 48;

  static constexpr int StringSize =
    SNodeSize - (sizeof(LayoutString) - LayoutString::BuiltinSize);
  ZuAssert(StringSize > 0);
  ZuDerive(String, (ZtString<
      ZtStringBuiltin<StringSize, ZtStringHeapID_<Node_HeapID>>>));

  ZuDerive(Field, (ZuTuple<String, ZuPtr<AnyNode>>));

  static constexpr int ArraySize =
    (LNodeSize - sizeof(ZtArray<ZuPtr<AnyNode>>)) / sizeof(ZuPtr<AnyNode>);
  static constexpr int ObjectSize =
    (LNodeSize - sizeof(ZtArray<Field>)) / sizeof(Field);
  ZuAssert(ArraySize > 0);
  ZuAssert(ObjectSize > 0);

  // Children may be constructed out of order. Assign slots on insertion.
  using ArrayBase = ZtBuiltin<
    ZtArray<ZuPtr<AnyNode>, ZtArrayHeapID_<Node_HeapID>>, ArraySize>;
  struct Array : public ArrayBase {
    ZuDerive_(Array, (ArrayBase));

    template <typename T> auto push(ZuPtr<T> &&child) {
      child->index = length();
      return Base::push(ZuMv(child));
    }
  };

  using ObjectBase = ZtBuiltin<
    ZtArray<Field, ZtArrayHeapID_<Node_HeapID>>, ObjectSize>;
  struct Object : public ObjectBase {
    ZuDerive_(Object, (ObjectBase));

    auto push(Field &&field) {
      field.p<1>()->index = length();
      return Base::push(ZuMv(field));
    }

    void del(unsigned i) {
      splice(i, 1);
      for (unsigned n = length(); i < n; ++i) (*this)[i].p<1>()->index = i;
    }
  };

  using DateTime = ZuDateTime;

  using TL = ZuTypeList<Array, Object, String, DateTime>;

  template <typename T>
  using Index = ZuTypeIndex<T, TL>;
};

// value type enum (with same values as the AnyNode typelist indices)
namespace ValueTC {
  enum {
    Array = AnyNode::Index<AnyNode::Array>{},
    Object = AnyNode::Index<AnyNode::Object>{},
    String = AnyNode::Index<AnyNode::String>{},
    DateTime = AnyNode::Index<AnyNode::DateTime>{}
  };
}

template <typename Data>
class Node : public ZmHeap<Node<Data>>, public AnyNode {
friend inline Node_HeapID ZmHeapID(Node *);

public:
  Node &operator =(const Node &) = delete;
  Node &operator =(Node &&) = delete;

private:
  Node(const Node &) = delete;
  Node(Node &&) = delete;

public:
  using AnyNode::TL;

  template <typename ...Args>
  Node(AnyNode *parent, Args &&...args) :
    AnyNode{
      parent, 0, ZuTypeIndex<Data, TL>{}(),
      bool(ZuIs_<Data, AnyNode::String>{}) ? ScalarTC::String : ScalarTC::None},
    data(ZuFwd<Args>(args)...) { }
  ~Node() = default;

  Data	data;
};

template <typename Data>
inline bool AnyNode::has() const {
  return type == ZuTypeIndex<Data, TL>{};
}

template <typename Data>
inline decltype(auto) AnyNode::data(this auto &&self) {
  using Self = decltype(self);
  using NodeT = Node<Data>;
  return ZuFwdLike<Self>(ZuFwdLike<Self, NodeT>(self).data);
}

template <typename S> void AnyNode::path(S &s) const {
  if (!parent) return;
  parent->path(s);
  if (parent->has<Object>()) {
    if (parent->parent) s << '.';
    s << parent->data<Object>()[index].p<0>();
  } else
    s << '[' << index << ']';
}

using NodeArray = AnyNode::Array;
using CNodeArray = const NodeArray;

template <typename Data, typename ...Args>
inline auto newNode(AnyNode *parent, Args && ...args) {
  using T = Node<Data>;
  return ZuPtr<T>{new T(parent, ZuFwd<Args>(args)...)};
}

} // ZfTree

#endif /* ZfTree_HH */
