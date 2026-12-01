//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// red/black tree (compile-time policy-based)
// - intrusive
// - policy-based control of key, value, locking, heap, etc.
// - intentionally disdains range-based for() and structured binding

#ifndef ZmRBTree_HH
#define ZmRBTree_HH

#ifndef ZmLib_HH
#include <zof/ZmLib.hh>
#endif

#include <zof/ZuCmp.hh>
#include <zof/ZuArray.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmGuard.hh>
#include <zof/ZmNoLock.hh>
#include <zof/ZmRef.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmNode.hh>
#include <zof/ZmNodeFn.hh>

// uses NTP (named template parameters):
//
// ZmRBTreeKV<ZtString<>, ZtString<>,	// key, value pair of ZtString<>s
//     ZmRBTreeValCmp<ZuICmp> >		// case-insensitive comparison

// NTP defaults
struct ZmRBTree_Defaults {
  static constexpr auto KeyAxor = ZuDefaultAxor();
  static constexpr auto ValAxor = ZuDefaultAxor();
  template <typename T> using CmpT = ZuCmp<T>;
  template <typename T> using ValCmpT = ZuCmp<T>;
  enum { Unique = 0 };
  using Lock = ZmNoLock;
  using Node = ZuVoid;
  enum { Shadow = 0 };
  struct HeapID : public ZuStringT<"ZmRBTree"> { };
  enum { Sharded = 0 };
};

// ZmRBTreeKey - key accessor
template <auto KeyAxor_, typename NTP = ZmRBTree_Defaults>
struct ZmRBTreeKey : public NTP {
  static constexpr auto KeyAxor = KeyAxor_;
};

// ZmRBTreeKeyVal - key and optional value accessors
template <
  auto KeyAxor_, auto ValAxor_,
  typename NTP = ZmRBTree_Defaults>
struct ZmRBTreeKeyVal : public NTP {
  static constexpr auto KeyAxor = KeyAxor_;
  static constexpr auto ValAxor = ValAxor_;
};

// ZmRBTreeCmp - the comparator
template <
  template <typename> class Cmp_,
  typename NTP = ZmRBTree_Defaults>
struct ZmRBTreeCmp : public NTP {
  template <typename T> using CmpT = Cmp_<T>;
};

// ZmRBTreeValCmp - the optional value comparator
template <
  template <typename> class ValCmp_,
  typename NTP = ZmRBTree_Defaults>
struct ZmRBTreeValCmp : public NTP {
  template <typename T> using ValCmpT = ValCmp_<T>;
};

// ZmRBTreeUnique - key is unique
template <bool Unique_, class NTP = ZmRBTree_Defaults>
struct ZmRBTreeUnique : public NTP {
  enum { Unique = Unique_ };
};

// ZmRBTreeLock - the lock type used (ZmRWLock will permit concurrent reads)
template <class Lock_, class NTP = ZmRBTree_Defaults>
struct ZmRBTreeLock : public NTP {
  using Lock = Lock_;
};

// ZmRBTreeNode - the base type for nodes
template <typename Node_, typename NTP = ZmRBTree_Defaults>
struct ZmRBTreeNode : public NTP {
  using Node = Node_;
};

// ZmRBTreeShadow - shadow nodes, do not manage ownership
template <bool Shadow_, typename NTP = ZmRBTree_Defaults>
struct ZmRBTreeShadow_;
template <typename NTP>
struct ZmRBTreeShadow_<true, NTP> : public NTP {
  enum { Shadow = true };
  struct HeapID : public ZuStringT<""> { };
};
template <typename NTP>
struct ZmRBTreeShadow_<false, NTP> : public NTP {
  enum { Shadow = false };
};
template <typename NTP = ZmRBTree_Defaults>
using ZmRBTreeShadow = ZmRBTreeShadow_<true, NTP>;

// ZmRBTreeHeapID - the heap ID
template <typename HeapID_, class NTP = ZmRBTree_Defaults>
struct ZmRBTreeHeapID_ : public NTP {
  using HeapID = HeapID_;
};
template <ZuString HeapID, class NTP = ZmRBTree_Defaults>
using ZmRBTreeHeapID = ZmRBTreeHeapID_<ZuStringT<HeapID>, NTP>;

// ZmRBTreeSharded - heap is sharded
template <bool Sharded_, typename NTP = ZmRBTree_Defaults>
struct ZmRBTreeSharded : public NTP {
  enum { Sharded = Sharded_ };
};

template <typename T_, class NTP_, typename Node_, typename Impl_>
class ZmRBTree;

// ZmRBTree node
template <typename Node>
struct ZmRBTree_NodeExt_Dup {
  ZuInline Node *dup() const { return m_dup; }
  ZuInline void dup(Node *n) { m_dup = n; }

  ZuInline void clear() { m_dup = nullptr; }

private:
  Node	*m_dup = nullptr;
};
template <typename Node>
struct ZmRBTree_NodeExt_Unique {
  ZuInline Node *dup() const { return nullptr; }
  ZuInline void dup(Node *) { }

  ZuInline void clear() { }
};
template <typename Node, bool Unique>
class ZmRBTree_NodeExt :
    private ZuIf<Unique,
      ZmRBTree_NodeExt_Unique<Node>,
      ZmRBTree_NodeExt_Dup<Node>> {
template <typename, class, typename, typename> friend class ZmRBTree;

  // 64bit pointer-packing - uses bit 63
  static constexpr uintptr_t Black() { return uintptr_t(1)<<63; }
  static constexpr uintptr_t Black(bool b) { return uintptr_t(b)<<63; }

  using Base = ZuIf<Unique,
    ZmRBTree_NodeExt_Unique<Node>,
    ZmRBTree_NodeExt_Dup<Node>>;
  using Base::dup;

  ZuInline bool black() { return m_parent &Black(); }
  ZuInline void black(bool b) {
    m_parent = (m_parent & ~Black()) | Black(b);
  }
  ZuInline void black(const ZmRBTree_NodeExt *node) {
    m_parent = (m_parent & ~Black()) | (node->m_parent &Black());
  }
  ZuInline void setBlack() { m_parent |= Black(); }
  ZuInline void clrBlack() { m_parent &= ~Black(); }

  ZuInline Node *right() const { return m_right; }
  ZuInline Node *left() const { return m_left; }
  ZuInline Node *parent() const {
    return reinterpret_cast<Node *>(m_parent & ~Black());
  }

  ZuInline void right(Node *n) { m_right = n; }
  ZuInline void left(Node *n) { m_left = n; }
  ZuInline void parent(Node *n) {
    m_parent = reinterpret_cast<uintptr_t>(n) | (m_parent &Black());
  }

  void clearDup() {
    Base::clear();
    m_parent = 0;
  }
  void clear() {
    Base::clear();
    m_right = nullptr;
    m_left = nullptr;
    m_parent = 0;
  }

private:
  Node		*m_right = nullptr;
  Node		*m_left = nullptr;
  uintptr_t	m_parent = 0;
};

template <bool Unique>
struct ZmRBTree_Ext {
  template <typename Node> using T = ZmRBTree_NodeExt<Node, Unique>;
};

template <typename T, typename NTP, typename Impl = void>
using ZmRBTree_Node = ZmNode<
  T,
  NTP::KeyAxor,
  NTP::ValAxor,
  typename NTP::Node,
  ZmRBTree_Ext<NTP::Unique>::template T,
  Impl,
  typename NTP::HeapID,
  NTP::Sharded>;

// ZmRBTree search and iteration comparators
enum {
  ZmRBTreeEqual = 0,
  ZmRBTreeGreaterEqual = 1,
  ZmRBTreeLessEqual = -1,
  ZmRBTreeGreater = 2,
  ZmRBTreeLess = -2
};

// red/black tree iterator - base
template <typename Tree_, int Direction_>
class ZmRBTreeIter_ {
friend Tree_;
template <typename, class, typename, typename> friend class ZmRBTree;

public:
  using Tree = Tree_;
  enum { Direction = Direction_ };
  using Node = Tree::Node;
  using NodeRef = Tree::NodeRef;

protected:
  ZmRBTreeIter_(const ZmRBTreeIter_ &) = delete;
  ZmRBTreeIter_ &operator =(const ZmRBTreeIter_ &) = delete;

  ZmRBTreeIter_(ZmRBTreeIter_ &&) = default;
  ZmRBTreeIter_ &operator =(ZmRBTreeIter_ &&) = default;

  ZmRBTreeIter_(Tree &tree) : m_tree(tree) {
    tree.iterBegin(*this);
  }
  template <typename P>
  ZmRBTreeIter_(Tree &tree, const P &key) : m_tree(tree) {
    tree.iterBegin(*this, key);
  }

public:
  void reset() { m_tree.iterBegin(*this); }
  template <typename P>
  void reset(const P &key) {
    m_tree.iterBegin(*this, key);
  }

  Node *operator ()() { return m_tree.iterate(*this); }

  decltype(auto) key() { return Tree::key(m_tree.iterate(*this)); }
  decltype(auto) val() { return Tree::val(m_tree.iterate(*this)); }

  unsigned count() const { return m_tree.count_(); }

protected:
  Tree		&m_tree;
  Node		*m_node;
};

// read-write tree iterator
template <typename Tree_, int Direction_ = ZmRBTreeGreaterEqual>
class ZmRBTreeIter :
    public Tree_::Guard,
    public ZmRBTreeIter_<Tree_, Direction_> {
  using Tree = Tree_;
  enum { Direction = Direction_ };
  using Guard = Tree::Guard;
  using Node = Tree::Node;
  using NodeRef = Tree::NodeRef;
  using NodeMvRef = Tree::NodeMvRef;

public:
  ZmRBTreeIter(const ZmRBTreeIter &) = delete;
  ZmRBTreeIter &operator =(const ZmRBTreeIter &) = delete;

  ZmRBTreeIter(ZmRBTreeIter &&) = default;
  ZmRBTreeIter &operator =(ZmRBTreeIter &&) = default;

  ZmRBTreeIter(Tree &tree) :
      Guard{tree.lock()},
      ZmRBTreeIter_<Tree, Direction>{tree} { }
  template <typename P>
  ZmRBTreeIter(Tree &tree, const P &key) :
    Guard{tree.lock()},
    ZmRBTreeIter_<Tree, Direction>{tree, key} { }

  NodeMvRef del(Node *node) { return this->m_tree.iterDel(node); }
};

// read-only tree iterator
template <typename Tree_, int Direction_ = ZmRBTreeGreaterEqual>
class ZmRBTreeCIter :
    public Tree_::ReadGuard,
    public ZmRBTreeIter_<Tree_, Direction_> {
  using Tree = Tree_;
  enum { Direction = Direction_ };
  using ReadGuard = Tree::ReadGuard;

public:
  ZmRBTreeCIter(const ZmRBTreeCIter &) = delete;
  ZmRBTreeCIter &operator =(const ZmRBTreeCIter &) = delete;

  ZmRBTreeCIter(ZmRBTreeCIter &&) = default;
  ZmRBTreeCIter &operator =(ZmRBTreeCIter &&) = default;

  ZmRBTreeCIter(const Tree &tree) :
    ReadGuard(tree.lock()),
    ZmRBTreeIter_<Tree, Direction>(const_cast<Tree &>(tree)) { }
  template <typename P>
  ZmRBTreeCIter(const Tree &tree, const P &key) :
    ReadGuard(tree.lock()),
    ZmRBTreeIter_<Tree, Direction>(const_cast<Tree &>(tree), key) { }
};

// compile-time check if cmp is static
template <typename T, typename Cmp, typename = void>
struct ZmRBTree_IsStaticCmp : public ZuFalse { };
template <typename T, typename Cmp>
struct ZmRBTree_IsStaticCmp<T, Cmp, decltype(
  Cmp::cmp(ZuDeclVal<const T &>(), ZuDeclVal<const T &>()),
  void())> : public ZuTrue { };
// compile-time check if equals is static
template <typename T, typename Cmp, typename = void>
struct ZmRBTree_IsStaticEquals : public ZuFalse { };
template <typename T, typename Cmp>
struct ZmRBTree_IsStaticEquals<T, Cmp, decltype(
  Cmp::equals(ZuDeclVal<const T &>(), ZuDeclVal<const T &>()),
  void())> : public ZuTrue { };

// red/black tree
template <
  typename T_,
  class NTP = ZmRBTree_Defaults,
  typename Node_ = void,
  typename Impl_ = void>
class ZmRBTree : public ZmNodeFn<NTP::Shadow, typename NTP::Node> {
  template <typename, int> friend class ZmRBTreeIter_;
  template <typename, int> friend class ZmRBTreeIter;
  template <typename, int> friend class ZmRBTreeCIter;

public:
  using T = T_;
  using Impl = ZuIf<ZuIsSame<Impl_, void>{}, ZmRBTree, Impl_>;
  static constexpr auto KeyAxor = NTP::KeyAxor;
  static constexpr auto ValAxor = NTP::ValAxor;
  using KeyRet = decltype(KeyAxor(ZuDeclVal<const T &>()));
  using ValRet = decltype(ValAxor(ZuDeclVal<const T &>()));
  using Key = ZuRDecay<KeyRet>;
  using Val = ZuRDecay<ValRet>;
  using Cmp = NTP::template CmpT<Key>;
  using ValCmp = NTP::template ValCmpT<Val>;
  enum { Unique = NTP::Unique };
  using Lock = NTP::Lock;
  using NodeBase = NTP::Node;
  enum { Shadow = NTP::Shadow };
  using HeapID = NTP::HeapID;
  enum { Sharded = NTP::Sharded };

private:
  using NodeFn = ZmNodeFn<Shadow, NodeBase>;

  using Guard = ZmGuard<Lock>;
  using ReadGuard = ZmReadGuard<Lock>;

public:
  template <int Direction = ZmRBTreeGreaterEqual>
  using Iter = ZmRBTreeIter<Impl, Direction>;
  template <int Direction = ZmRBTreeGreaterEqual>
  using CIter = ZmRBTreeCIter<Impl, Direction>;

  using Node = ZuIf<ZuIsSame<Node_, void>{}, ZmRBTree_Node<T, NTP>, Node_>;
  using NodeRef = NodeFn::template Ref<Node>;
  using NodeMvRef = NodeFn::template MvRef<Node>;
  using NodePtr = Node *;

private:
  using NodeExt = ZmRBTree_NodeExt<Node, Unique>;
  using TreeExt = ZuIf<ZuIs_<Node, NodeExt>{}, NodeExt, Node>;

  using NodeFn::nodeRef;
  using NodeFn::nodeDeref;
  using NodeFn::nodeDelete;
  using NodeFn::nodeAcquire;

  static KeyRet key(Node *node) {
    if (ZuLikely(node)) return node->Node::key();
    return ZuNullRef<Key, Cmp>();
  }
  static ValRet val(Node *node) {
    if (ZuLikely(node)) return node->Node::val();
    return ZuNullRef<Val, ValCmp>();
  }

public:
  ZmRBTree() = default;

  ZmRBTree(const ZmRBTree &) = delete;
  ZmRBTree &operator =(const ZmRBTree &) = delete;

  ZmRBTree(ZmRBTree &&tree) noexcept {
    Guard guard(tree.m_lock);
    m_root = tree.m_root;
    m_minimum = tree.m_minimum, m_maximum = tree.m_maximum;
    m_count = tree.m_count;
    tree.m_root = tree.m_minimum = tree.m_maximum = nullptr;
    tree.m_count = 0;
  }
  ZmRBTree &operator =(ZmRBTree &&tree) noexcept {
    unsigned count;
    Node *root, *minimum, *maximum;
    {
      Guard guard(tree.m_lock);
      root = tree.m_root, minimum = tree.m_minimum, maximum = tree.m_maximum;
      count = tree.m_count;
      tree.m_root = tree.m_minimum = tree.m_maximum = nullptr;
      tree.m_count = 0;
    }
    {
      clean_();
      m_root = root, m_minimum = minimum, m_maximum = maximum;
      m_count = count;
    }
    return *this;
  }

  ZmRBTree(Cmp cmp) : m_cmp{ZuMv(cmp)} { }

  ~ZmRBTree() { clean_(); }

  Lock &lock() const { return m_lock; }

  // intentionally unlocked and non-atomic
  unsigned count_() const { return m_count; }

private:
  template <typename U, typename V = Key>
  struct IsKey : public ZuBool<ZuIsConvertible<U, V>{}> { };
  template <typename U, typename R = void>
  using MatchKey = ZuIfT<IsKey<U>{}, R>;
  template <typename U, typename V = T, bool = ZuIs_<V, NodeBase>{}>
  struct IsData : public ZuBool<!IsKey<U>{} && ZuIsConvertible<U, V>{}> { };
  template <typename U, typename V>
  struct IsData<U, V, true> : public ZuFalse { };
  template <typename U, typename R = void>
  using MatchData = ZuIfT<IsData<U>{}, R>;

public:
  template <
    typename Key_ = Key,
    typename Cmp_ = Cmp,
    ZuIfT<ZmRBTree_IsStaticCmp<Key_, Cmp_>{}, int> = 0>
  static ZuInline auto cmp(const Key &l, const Key &r) {
    return Cmp::cmp(l, r);
  }
  template <
    typename Key_ = Key,
    typename Cmp_ = Cmp,
    ZuIfT<!ZmRBTree_IsStaticCmp<Key_, Cmp_>{}, int> = 0>
  auto ZuInline cmp(const Key &l, const Key &r) const {
    return m_cmp.cmp(l, r);
  }
  template <
    typename Key_ = Key,
    typename Cmp_ = Cmp,
    ZuIfT<ZmRBTree_IsStaticEquals<Key_, Cmp_>{}, int> = 0>
  static ZuInline auto equals(const Key &l, const Key &r) {
    return Cmp::equals(l, r);
  }
  template <
    typename Key_ = Key,
    typename Cmp_ = Cmp,
    ZuIfT<!ZmRBTree_IsStaticEquals<Key_, Cmp_>{}, int> = 0>
  auto ZuInline equals(const Key &l, const Key &r) const {
    return m_cmp.equals(l, r);
  }

private:
  template <
    typename P,
    typename Key_ = Key,
    typename Cmp_ = Cmp,
    ZuIfT<ZmRBTree_IsStaticCmp<Key_, Cmp_>{}, int> = 0>
  static ZuInline auto matchKey(const P &key) {
    return [&key](const Node *node) {
      return Cmp::cmp(node->Node::key(), key);
    };
  }
  template <
    typename P,
    typename Key_ = Key,
    typename Cmp_ = Cmp,
    ZuIfT<!ZmRBTree_IsStaticCmp<Key_, Cmp_>{}, int> = 0>
  ZuInline auto matchKey(const P &key) const {
    return [this, &key](const Node *node) {
      return m_cmp.cmp(node->Node::key(), key);
    };
  }
  template <
    typename P,
    typename Key_ = Key,
    typename Cmp_ = Cmp,
    ZuIfT<ZmRBTree_IsStaticCmp<Key_, Cmp_>{}, int> = 0>
  static ZuInline auto matchData(const P &data) {
    return [&data](const Node *node) {
      return Cmp::cmp(node->Node::key(), KeyAxor(data));
    };
  }
  template <
    typename P,
    typename Key_ = Key,
    typename Cmp_ = Cmp,
    ZuIfT<!ZmRBTree_IsStaticCmp<Key_, Cmp_>{}, int> = 0>
  ZuInline auto matchData(const P &data) const {
    return [this, &data](const Node *node) {
      return m_cmp.cmp(node->Node::key(), KeyAxor(data));
    };
  }

public:
  template <typename P>
  NodeRef add(P &&data) {
    Node *node = new Node(ZuFwd<P>(data));
    addNode(node);
    return node;
  }
  template <typename P0, typename P1>
  NodeRef add(P0 &&p0, P1 &&p1) {
    return add(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }
  template <bool _ = !ZuIsSame<NodeRef, Node *>{}, typename = ZuIfT<_>>
  void addNode(const NodeRef &node_) { addNode(node_.ptr()); }
  template <bool _ = !ZuIsSame<NodeRef, Node *>{}, typename = ZuIfT<_>>
  void addNode(NodeRef &&node_) {
    Node *node = ZuMv(node_).release();
    Guard guard(m_lock);
    addNode_(node);
  }
  void addNode(Node *node) {
    nodeRef(node);
    Guard guard(m_lock);
    addNode_(node);
  }
private:
  void addNode_(Node *newNode) {
    if constexpr (Unique) ZmAssert(!newNode->TreeExt::dup());
    ZmAssert(!newNode->TreeExt::left());
    ZmAssert(!newNode->TreeExt::right());
    ZmAssert(!newNode->TreeExt::parent());
    ZmAssert(!newNode->TreeExt::black());

    Node *node;

    if (!(node = m_root)) {
      newNode->TreeExt::setBlack();
      m_root = m_minimum = m_maximum = newNode;
      ++m_count;
      return;
    }

    bool minimum = true, maximum = true;
    const Key &key = newNode->Node::key();

    for (;;) {
      int c = cmp(node->Node::key(), key);

      if constexpr (!Unique) {
	if (!c) {
	  Node *child;

	  newNode->TreeExt::dup(child = node->TreeExt::dup());
	  if (child) child->TreeExt::parent(newNode);
	  node->TreeExt::dup(newNode);
	  newNode->TreeExt::parent(node);
	  ++m_count;
	  return;
	}
      }

      if (c >= 0) {
	if (!node->TreeExt::left()) {
	  node->TreeExt::left(newNode);
	  newNode->TreeExt::parent(node);
	  if (minimum) m_minimum = newNode;
	  break;
	}

	node = node->TreeExt::left();
	maximum = false;
      } else {
	if (!node->TreeExt::right()) {
	  node->TreeExt::right(newNode);
	  newNode->TreeExt::parent(node);
	  if (maximum) m_maximum = newNode;
	  break;
	}

	node = node->TreeExt::right();
	minimum = false;
      }
    }

    rebalance(newNode);
    ++m_count;
  }

  template <int Direction, typename MatchCmp, typename MatchEquals,
    typename = ZuIfT<
      (Direction == ZmRBTreeEqual) ||
      (Direction == ZmRBTreeGreaterEqual) ||
      (Direction == ZmRBTreeGreater) ||
      (Direction == ZmRBTreeLessEqual) ||
      (Direction == ZmRBTreeLess)>>
  Node *find_(
    MatchCmp matchCmp, MatchEquals matchEquals) const
  {
    if constexpr (Direction == ZmRBTreeEqual) {
      Node *node = m_root;
      for (;;) {
	if (!node) return nullptr;
	int c = matchCmp(node);
	if (!c) {
	  if constexpr (Unique) {
	    if (matchEquals(node)) return node;
	    return nullptr;
	  } else {
	    while (!matchEquals(node)) if (!(node = node->TreeExt::dup())) break;
	    return node;
	  }
	} else if (c > 0) {
	  node = node->TreeExt::left();
	} else {
	  node = node->TreeExt::right();
	}
      }
    } else if constexpr (Direction == ZmRBTreeGreaterEqual) {
      Node *node = m_root, *foundNode = nullptr;
      for (;;) {
	if (!node) return foundNode;
	int c = matchCmp(node);
	if (!c) {
	  return node;
	} else if (c > 0) {
	  foundNode = node;
	  node = node->TreeExt::left();
	} else {
	  node = node->TreeExt::right();
	}
      }
    } else if constexpr (Direction == ZmRBTreeGreater) {
      Node *node = m_root, *foundNode = nullptr;
      for (;;) {
	if (!node) return foundNode;
	int c = matchCmp(node);
	if (!c) {
	  node = node->TreeExt::right();
	} else if (c > 0) {
	  foundNode = node;
	  node = node->TreeExt::left();
	} else {
	  node = node->TreeExt::right();
	}
      }
    } else if constexpr (Direction == ZmRBTreeLessEqual) {
      Node *node = m_root, *foundNode = nullptr;
      for (;;) {
	if (!node) return foundNode;
	int c = matchCmp(node);
	if (!c) {
	  return node;
	} else if (c > 0) {
	  node = node->TreeExt::left();
	} else {
	  foundNode = node;
	  node = node->TreeExt::right();
	}
      }
    } else {
      Node *node = m_root, *foundNode = nullptr;
      for (;;) {
	if (!node) return foundNode;
	int c = matchCmp(node);
	if (!c) {
	  node = node->TreeExt::left();
	} else if (c > 0) {
	  node = node->TreeExt::left();
	} else {
	  foundNode = node;
	  node = node->TreeExt::right();
	}
      }
    }
  }

public:

  template <int Direction = ZmRBTreeEqual, typename P,
    typename = ZuIfT<(IsKey<P>{}) || (IsData<P>{})>>
  NodeRef find(const P &key) const {
    if constexpr (IsKey<P>{}) {
      ReadGuard guard(m_lock);
      return find_<Direction>(matchKey(key),
	[](const Node *) constexpr { return true; });
    } else {
      ReadGuard guard(m_lock);
      return find_<Direction>(matchData(key), [&key](const Node *node) {
	return node->Node::key() == key;
      });
    }
  }
  template <int Direction = ZmRBTreeEqual, typename P0, typename P1>
  NodeRef find(P0 &&p0, P1 &&p1) {
    return find<Direction>(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }

  template <int Direction = ZmRBTreeEqual, typename P,
    typename = ZuIfT<(IsKey<P>{}) || (IsData<P>{})>>
  Node *findPtr(const P &key) const {
    if constexpr (IsKey<P>{}) {
      ReadGuard guard(m_lock);
      return find_<Direction>(matchKey(key),
	[](const Node *) constexpr { return true; });
    } else {
      ReadGuard guard(m_lock);
      return find_<Direction>(matchData(key), [&key](const Node *node) {
	return node->Node::key() == key;
      });
    }
  }

  template <int Direction = ZmRBTreeEqual, typename P,
    typename = ZuIfT<(IsKey<P>{}) || (IsData<P>{})>>
  Key findKey(const P &data) const {
    if constexpr (IsKey<P>{}) {
      ReadGuard guard(m_lock);
      return data(find_<Direction>(matchKey(data),
	  [](const Node *) constexpr { return true; }));
    } else {
      ReadGuard guard(m_lock);
      return key(find_<Direction>(matchData(data), [&data](const Node *node) {
	return node->Node::data() == data;
      }));
    }
  }
  template <int Direction = ZmRBTreeEqual, typename P0, typename P1>
  Key findKey(P0 &&p0, P1 &&p1) {
    return findKey<Direction>(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }

  template <int Direction = ZmRBTreeEqual, typename P,
    typename = ZuIfT<(IsKey<P>{}) || (IsData<P>{})>>
  Val findVal(const P &key) const {
    if constexpr (IsKey<P>{}) {
      ReadGuard guard(m_lock);
      return val(find_<Direction>(matchKey(key),
	  [](const Node *) constexpr { return true; }));
    } else {
      ReadGuard guard(m_lock);
      return val(find_<Direction>(matchData(key), [&key](const Node *node) {
	return node->Node::key() == key;
      }));
    }
  }
  template <int Direction = ZmRBTreeEqual, typename P0, typename P1>
  Val findVal(P0 &&p0, P1 &&p1) {
    return findVal<Direction>(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }

public:
  NodeRef minimum() const { ReadGuard guard(m_lock); return m_minimum; }
  Node *minimumPtr() const { ReadGuard guard(m_lock); return m_minimum; }
  Key minimumKey() const { ReadGuard guard(m_lock); return key(m_minimum); }
  Val minimumVal() const { ReadGuard guard(m_lock); return val(m_minimum); }

  NodeRef maximum() const { ReadGuard guard(m_lock); return m_maximum; }
  Node *maximumPtr() const { ReadGuard guard(m_lock); return m_maximum; }
  Key maximumKey() const { ReadGuard guard(m_lock); return key(m_maximum); }
  Val maximumVal() const { ReadGuard guard(m_lock); return val(m_maximum); }

  template <int Direction = ZmRBTreeEqual, typename P,
    typename = ZuIfT<(IsKey<P>{}) || (IsData<P>{})>>
  NodeMvRef del(const P &key) {
    if constexpr (IsKey<P>{}) {
      ReadGuard guard(m_lock);
      Node *node = find_<Direction>(matchKey(key),
	[](const Node *) constexpr { return true; });
      if (!node) return nullptr;
      delNode_(node);
      return nodeAcquire(node);
    } else {
      ReadGuard guard(m_lock);
      Node *node = find_<Direction>(matchData(key), [&key](const Node *node) {
	return node->Node::key() == key;
      });
      if (!node) return nullptr;
      delNode_(node);
      return nodeAcquire(node);
    }
  }
  template <int Direction = ZmRBTreeEqual, typename P0, typename P1>
  NodeMvRef del(P0 &&p0, P1 &&p1) {
    auto data = ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1));
    ReadGuard guard(m_lock);
    Node *node = find_<Direction>(matchKey(KeyAxor(data)),
	[&data](const Node *node) { return node->Node::data() == data; });
    if (!node) return nullptr;
    delNode_(node);
    return nodeAcquire(node);
  }

  template <int Direction = ZmRBTreeEqual, typename P,
    typename = ZuIfT<(IsKey<P>{}) || (IsData<P>{})>>
  Key delKey(const P &data) {
    if constexpr (IsKey<P>{}) {
      ReadGuard guard(m_lock);
      NodeMvRef node = find_<Direction>(matchKey(data),
	[](const Node *) constexpr { return true; });
      if (!node) return ZuNullRef<Key, Cmp>();
      delNode_(node);
      return ZuMv(*node).Node::data();
    } else {
      ReadGuard guard(m_lock);
      NodeMvRef node =
	find_<Direction>(matchData(data), [&data](const Node *node) {
	  return node->Node::data() == data;
	});
      if (!node) return ZuNullRef<Key, Cmp>();
      delNode_(node);
      return ZuMv(*node).Node::key();
    }
  }
  template <int Direction = ZmRBTreeEqual, typename P0, typename P1>
  Key delKey(P0 &&p0, P1 &&p1) {
    return delKey<Direction>(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }

  template <int Direction = ZmRBTreeEqual, typename P,
    typename = ZuIfT<(IsKey<P>{}) || (IsData<P>{})>>
  Val delVal(const P &key) {
    if constexpr (IsKey<P>{}) {
      ReadGuard guard(m_lock);
      NodeMvRef node = find_<Direction>(matchKey(key),
	[](const Node *) constexpr { return true; });
      if (!node) return ZuNullRef<Val, ValCmp>();
      delNode_(node);
      return ZuMv(*node).Node::val();
    } else {
      ReadGuard guard(m_lock);
      NodeMvRef node =
	find_<Direction>(matchData(key), [&key](const Node *node) {
	  return node->Node::key() == key;
	});
      if (!node) return ZuNullRef<Val, ValCmp>();
      delNode_(node);
      return ZuMv(*node).Node::val();
    }
  }
  template <int Direction = ZmRBTreeEqual, typename P0, typename P1>
  Val delVal(P0 &&p0, P1 &&p1) {
    return delVal<Direction>(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }

  NodeMvRef delNode(Node *node) {
    if (ZuUnlikely(!node)) return {};
    Guard guard(m_lock);
    if (!node->TreeExt::right() && !node->TreeExt::left() &&
        !node->TreeExt::parent() && node != m_root)
      return {};
    delNode_(node);
    return nodeAcquire(node);
  }

private:
  void delNode_(Node *node) {
    if constexpr (!Unique) {
      Node *parent = node->TreeExt::parent();
      Node *dup = node->TreeExt::dup();

      if (parent && parent->TreeExt::dup() == node) {
	parent->TreeExt::dup(dup);
	if (dup) dup->TreeExt::parent(parent);
	--m_count;
	node->TreeExt::clearDup();
	return;
      }
      if (dup) {
	{
	  Node *child;

	  dup->TreeExt::left(child = node->TreeExt::left());
	  if (child) {
	    node->TreeExt::left(nullptr);
	    child->TreeExt::parent(dup);
	  }
	  dup->TreeExt::right(child = node->TreeExt::right());
	  if (child) {
	    node->TreeExt::right(nullptr);
	    child->TreeExt::parent(dup);
	  }
	}
	if (!parent) {
	  m_root = dup;
	  dup->TreeExt::parent(0);
	} else if (node == parent->TreeExt::right()) {
	  parent->TreeExt::right(dup);
	  dup->TreeExt::parent(parent);
	} else {
	  parent->TreeExt::left(dup);
	  dup->TreeExt::parent(parent);
	}
	dup->TreeExt::black(node);
	if (node == m_minimum) m_minimum = dup;
	if (node == m_maximum) m_maximum = dup;
	--m_count;
	node->TreeExt::clearDup();
	return;
      }
    }
    delRebalance(node);
    node->TreeExt::clear();
    --m_count;
  }

public:
  template <int Direction = ZmRBTreeGreaterEqual>
  auto iter() {
    return Iter<Direction>{static_cast<Impl &>(*this)};
  }
  template <int Direction = ZmRBTreeGreaterEqual, typename P>
  auto iter(P &&key) {
    return Iter<Direction>{static_cast<Impl &>(*this), ZuFwd<P>(key)};
  }
  template <int Direction = ZmRBTreeGreaterEqual>
  auto citer() const {
    return CIter<Direction>{static_cast<const Impl &>(*this)};
  }
  template <int Direction = ZmRBTreeGreaterEqual, typename P>
  auto citer(P &&key) const {
    return CIter<Direction>{static_cast<const Impl &>(*this), ZuFwd<P>(key)};
  }

// clean tree

  void clean() { clean([](auto) { }); }
  template <typename L> void clean(L &&l) {
    Guard guard(m_lock);
    clean_(ZuFwd<L>(l));
    m_minimum = m_maximum = m_root = nullptr;
    m_count = 0;
  }
private:
  void clean_() { clean_([](auto) { }); }
  template <typename L> void clean_(L &&l) {
    Node *node = m_root, *next;
    if (!node) return;
    do {
      if (next = node->TreeExt::left()) { node = next; continue; }
      if (next = node->TreeExt::dup()) { node = next; continue; }
      if (next = node->TreeExt::right()) { node = next; continue; }
      if (next = node->TreeExt::parent()) {
	if (node == next->TreeExt::left())
	  next->TreeExt::left(nullptr);
	else if constexpr (!Unique) {
	  if (node == next->TreeExt::dup())
	    next->TreeExt::dup(nullptr);
	  else
	    next->TreeExt::right(nullptr);
	} else
	  next->TreeExt::right(nullptr);
      }
      ZuFwd<L>(l)(NodeMvRef{nodeAcquire(node)});
      node = next;
    } while (node);
  }

  void rotateRight(Node *node, Node *parent) {
    Node *left = node->TreeExt::left();
    Node *mid = left->TreeExt::right();

  // move left to the right, under node's parent
  // (make left the root if node is the root)

    if (parent) {
      if (parent->TreeExt::left() == node)
	parent->TreeExt::left(left);
      else
	parent->TreeExt::right(left);
    } else
      m_root = left;
    left->TreeExt::parent(parent);

  // node descends to left's right

    left->TreeExt::right(node), node->TreeExt::parent(left);

  // mid switches from left's right to node's left

    node->TreeExt::left(mid); if (mid) mid->TreeExt::parent(node);
  }

  void rotateLeft(Node *node, Node *parent) {
    Node *right = node->TreeExt::right();
    Node *mid = right->TreeExt::left();

  // move right to the left, under node's parent
  // (make right the root if node is the root)

    if (parent) {
      if (parent->TreeExt::right() == node)
	parent->TreeExt::right(right);
      else
	parent->TreeExt::left(right);
    } else
      m_root = right;
    right->TreeExt::parent(parent);

  // node descends to right's left

    right->TreeExt::left(node), node->TreeExt::parent(right);

  // mid switches from right's left to node's right

    node->TreeExt::right(mid); if (mid) mid->TreeExt::parent(node);
  }

  void rebalance(Node *node) {

  // rebalance until we hit a black node (the root is always black)

    for (;;) {
      Node *parent = node->TreeExt::parent();

      if (!parent) { node->TreeExt::setBlack(); return; }// force root to black

      if (parent->TreeExt::black()) return;

      Node *gParent = parent->TreeExt::parent();

      if (parent == gParent->TreeExt::left()) {
	Node *uncle = gParent->TreeExt::right();

	if (uncle && !uncle->TreeExt::black()) {
	  parent->TreeExt::setBlack();
	  uncle->TreeExt::setBlack();
	  (node = gParent)->TreeExt::clrBlack();
	} else {
	  if (node == parent->TreeExt::right()) {
	    rotateLeft(node = parent, gParent);
	    gParent = (parent = node->TreeExt::parent())->TreeExt::parent();
	  }
	  parent->TreeExt::setBlack();
	  gParent->TreeExt::clrBlack();
	  rotateRight(gParent, gParent->TreeExt::parent());
	  m_root->TreeExt::setBlack();			// force root to black
	  return;
	}
      } else {
	Node *uncle = gParent->TreeExt::left();

	if (uncle && !uncle->TreeExt::black()) {
	  parent->TreeExt::setBlack();
	  uncle->TreeExt::setBlack();
	  (node = gParent)->TreeExt::clrBlack();
	} else {
	  if (node == parent->TreeExt::left()) {
	    rotateRight(node = parent, gParent);
	    gParent = (parent = node->TreeExt::parent())->TreeExt::parent();
	  }
	  parent->TreeExt::setBlack();
	  gParent->TreeExt::clrBlack();
	  rotateLeft(gParent, gParent->TreeExt::parent());
	  m_root->TreeExt::setBlack();			// force root to black
	  return;
	}
      }
    }
  }

  void delRebalance(Node *node) {
    Node *successor = node;
    Node *child, *parent;

    if (!successor->TreeExt::left())
      child = successor->TreeExt::right();
    else if (!successor->TreeExt::right())
      child = successor->TreeExt::left();
    else {
      successor = successor->TreeExt::right();
      while (successor->TreeExt::left()) successor = successor->TreeExt::left();
      child = successor->TreeExt::right();
    }

    if (successor != node) {
      node->TreeExt::left()->TreeExt::parent(successor);
      successor->TreeExt::left(node->TreeExt::left());
      if (successor != node->TreeExt::right()) {
	parent = successor->TreeExt::parent();
	if (child) child->TreeExt::parent(parent);
	successor->TreeExt::parent()->TreeExt::left(child);
	successor->TreeExt::right(node->TreeExt::right());
	node->TreeExt::right()->TreeExt::parent(successor);
      } else
	parent = successor;

      Node *childParent = parent;

      parent = node->TreeExt::parent();

      if (!parent)
	m_root = successor;
      else if (node == parent->TreeExt::left())
	parent->TreeExt::left(successor);
      else
	parent->TreeExt::right(successor);
      successor->TreeExt::parent(parent);

      bool black = node->TreeExt::black();

      node->TreeExt::black(successor);
      successor->TreeExt::black(black);

      successor = node;

      parent = childParent;
    } else {
      parent = node->TreeExt::parent();

      if (child) child->TreeExt::parent(parent);

      if (!parent)
	m_root = child;
      else if (node == parent->TreeExt::left())
	parent->TreeExt::left(child);
      else
	parent->TreeExt::right(child);

      if (node == m_minimum) {
	if (!node->TreeExt::right())
	  m_minimum = parent;
	else {
	  Node *minimum = child;

	  do {
	    m_minimum = minimum;
	  } while (minimum = minimum->TreeExt::left());
	}
      }

      if (node == m_maximum) {
	if (!node->TreeExt::left())
	  m_maximum = parent;
	else {
	  Node *maximum = child;

	  do {
	    m_maximum = maximum;
	  } while (maximum = maximum->TreeExt::right());
	}
      }
    }

    if (successor->TreeExt::black()) {
      Node *sibling;

      while (parent && (!child || child->TreeExt::black()))
	if (child == parent->TreeExt::left()) {
	  sibling = parent->TreeExt::right();
	  if (!sibling->TreeExt::black()) {
	    sibling->TreeExt::setBlack();
	    parent->TreeExt::clrBlack();
	    rotateLeft(parent, parent->TreeExt::parent());
	    sibling = parent->TreeExt::right();
	  }
	  if ((!sibling->TreeExt::left() ||
		sibling->TreeExt::left()->TreeExt::black()) &&
	      (!sibling->TreeExt::right() ||
		sibling->TreeExt::right()->TreeExt::black())) {
	    sibling->TreeExt::clrBlack();
	    child = parent;
	    parent = child->TreeExt::parent();
	  } else {
	    if (!sibling->TreeExt::right() ||
		sibling->TreeExt::right()->TreeExt::black()) {
	      if (sibling->TreeExt::left())
		sibling->TreeExt::left()->TreeExt::setBlack();
	      sibling->TreeExt::clrBlack();
	      rotateRight(sibling, parent);
	      sibling = parent->TreeExt::right();
	    }
	    sibling->TreeExt::black(parent);
	    parent->TreeExt::setBlack();
	    if (sibling->TreeExt::right())
	      sibling->TreeExt::right()->TreeExt::setBlack();
	    rotateLeft(parent, parent->TreeExt::parent());
	    break;
	  }
	} else {
	  sibling = parent->TreeExt::left();
	  if (!sibling->TreeExt::black()) {
	    sibling->TreeExt::setBlack();
	    parent->TreeExt::clrBlack();
	    rotateRight(parent, parent->TreeExt::parent());
	    sibling = parent->TreeExt::left();
	  }
	  if ((!sibling->TreeExt::right() ||
		sibling->TreeExt::right()->TreeExt::black()) &&
	      (!sibling->TreeExt::left() ||
		sibling->TreeExt::left()->TreeExt::black())) {
	    sibling->TreeExt::clrBlack();
	    child = parent;
	    parent = child->TreeExt::parent();
	  } else {
	    if (!sibling->TreeExt::left() ||
		sibling->TreeExt::left()->TreeExt::black()) {
	      if (sibling->TreeExt::right())
		sibling->TreeExt::right()->TreeExt::setBlack();
	      sibling->TreeExt::clrBlack();
	      rotateLeft(sibling, parent);
	      sibling = parent->TreeExt::left();
	    }
	    sibling->TreeExt::black(parent);
	    parent->TreeExt::setBlack();
	    if (sibling->TreeExt::left())
	      sibling->TreeExt::left()->TreeExt::setBlack();
	    rotateRight(parent, parent->TreeExt::parent());
	    break;
	  }
	}
      if (child) child->TreeExt::setBlack();
    }
  }

public:
  Node *next(Node *node) const {
    Node *next;

    if constexpr (!Unique) {
      if (next = node->TreeExt::dup()) return next;

      if (next = node->TreeExt::parent())
	while (node == next->TreeExt::dup()) {
	  node = next;
	  if (!(next = node->TreeExt::parent())) break;
	}
    }

    if (next = node->TreeExt::right()) {
      node = next;
      while (node = node->TreeExt::left()) next = node;
      return next;
    }

    if (!(next = node->TreeExt::parent())) return nullptr;

    while (node == next->TreeExt::right()) {
      node = next;
      if (!(next = node->TreeExt::parent())) return nullptr;
    }

    return next;
  }

  Node *prev(Node *node) const {
    Node *prev;

    if constexpr (!Unique) {
      if (prev = node->TreeExt::dup()) return prev;

      if (prev = node->TreeExt::parent())
	while (node == prev->TreeExt::dup()) {
	  node = prev;
	  if (!(prev = node->TreeExt::parent())) break;
	}
    }

    if (prev = node->TreeExt::left()) {
      node = prev;
      while (node = node->TreeExt::right()) prev = node;
      return prev;
    }

    if (!(prev = node->TreeExt::parent())) return nullptr;

    while (node == prev->TreeExt::left()) {
      node = prev;
      if (!(prev = node->TreeExt::parent())) return nullptr;
    }

    return prev;
  }

private:

// iterator functions

  template <int Direction>
  using Iter_ = ZmRBTreeIter_<ZmRBTree, Direction>;

  template <int Direction,
    typename = ZuIfT<((Direction >= 0)) || ((Direction < 0))>>
  void iterBegin(
      ZmRBTreeIter_<Impl, Direction> &iter) {
    if constexpr ((Direction >= 0)) {
      iter.m_node = m_minimum;
    } else {
      iter.m_node = m_maximum;
    }
  }
  template <int Direction, typename P>
  void iterBegin(ZmRBTreeIter_<Impl, Direction> &iter, const P &key) {
    iter.m_node = find_<Direction>(matchKey(key),
      [](const Node *) constexpr { return true; });
  }

  template <int Direction,
    typename = ZuIfT<((Direction > 0)) || ((!Direction)) || ((Direction < 0))>>
  Node *iterate(
      ZmRBTreeIter_<Impl, Direction> &iter) {
    if constexpr ((Direction > 0)) {
      Node *node = iter.m_node;
      if (!node) return nullptr;
      iter.m_node = next(node);
      return node;
    } else if constexpr ((!Direction)) {
      Node *node = iter.m_node;
      if (!node) return nullptr;
      iter.m_node = node->TreeExt::dup();
      return node;
    } else {
      Node *node = iter.m_node;
      if (!node) return nullptr;
      iter.m_node = prev(node);
      return node;
    }
  }

  NodeMvRef iterDel(Node *node) {
    if (ZuUnlikely(!node)) return nullptr;
    delNode_(node);
    return nodeAcquire(node);
  }

  Cmp		m_cmp;
  mutable Lock	m_lock;
    Node	  *m_root = nullptr;
    Node	  *m_minimum = nullptr;
    Node	  *m_maximum = nullptr;
    unsigned	  m_count = 0;
};

template <typename P0, typename P1, typename NTP = ZmRBTree_Defaults>
using ZmRBTreeKV =
  ZmRBTree<ZuTuple<P0, P1>,
    ZmRBTreeKeyVal<ZuTupleAxor<0>(), ZuTupleAxor<1>(), NTP>>;

#define ZmRBTreeDerive(Name, T_, ...) \
  ZuDerive(Name ## _NTP, (__VA_ARGS__)); \
  ZuDerive(Name ## _Node, \
    (ZmRBTree_Node<ZuPP_Strip(T_), Name ## _NTP, Name ## _Node>)); \
  ZuDerive(Name, \
    (ZmRBTree<ZuPP_Strip(T_), Name ## _NTP, Name ## _Node, Name>));

#define ZmRBTreeDeriveT_4(Args, Name, T_, NTP) \
  ZuPP_PfxTypename(Args) ZuDerive(Name ## _NTP, NTP); \
  ZuPP_PfxTypename(Args) \
    ZuDerive(Name ## _Node, (ZmRBTree_Node<ZuPP_Strip(T_), \
      Name ## _NTP<ZuPP_Strip(Args)>, \
      Name ## _Node<ZuPP_Strip(Args)>>)); \
  ZuPP_PfxTypename(Args) ZuDerive(Name, \
    (ZmRBTree<ZuPP_Strip(T_), \
      Name ## _NTP<ZuPP_Strip(Args)>, \
      Name ## _Node<ZuPP_Strip(Args)>, \
      Name<ZuPP_Strip(Args)>>));
#define ZmRBTreeDeriveT_5(Args, XArgs, Name, T_, NTP) \
  ZuPP_PfxTypename(Args) ZuDerive(Name ## _NTP, NTP); \
  ZuPP_PfxTypename(Args) \
    ZuDerive(Name ## _Node, (ZmRBTree_Node<ZuPP_Strip(T_), \
      Name ## _NTP<ZuPP_Strip(Args)>, \
      Name ## _Node<ZuPP_Strip(Args)>>)); \
  ZuPP_PfxTypename((ZuPP_Strip(Args) ZuPP_StripAppend(XArgs))) \
    ZuDerive(Name, (ZmRBTree<ZuPP_Strip(T_), \
      Name ## _NTP<ZuPP_Strip(Args)>, \
      Name ## _Node<ZuPP_Strip(Args)>, \
      Name<ZuPP_Strip(Args) ZuPP_StripAppend(XArgs)>>));
#define ZmRBTreeDeriveT_N(_0, _1, _2, _3, _4, Fn, ...) Fn
#define ZmRBTreeDeriveT(...) \
  ZmRBTreeDeriveT_N(__VA_ARGS__, \
    ZmRBTreeDeriveT_5(__VA_ARGS__), \
    ZmRBTreeDeriveT_4(__VA_ARGS__))

#define ZmRBTreeKVDerive(Name, P0_, P1_, ...) \
  ZuDerive(Name ## _NTP, \
    (ZmRBTreeKeyVal<ZuTupleAxor<0>(), ZuTupleAxor<1>(), __VA_ARGS__>)); \
  ZuDerive(Name ## _Node, \
    (ZmRBTree_Node<ZuTuple<ZuPP_Strip(P0_), ZuPP_Strip(P1_)>, \
      Name ## _NTP, Name ## _Node>)); \
  ZuDerive(Name, \
    (ZmRBTree<ZuTuple<ZuPP_Strip(P0_), ZuPP_Strip(P1_)>, \
      Name ## _NTP, Name ## _Node, Name>))

#endif /* ZmRBTree_HH */
