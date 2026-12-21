//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// intrusive policy-based double-linked list
// - Perl-style function naming (shift/unshift at head, push/pop at tail)

#ifndef ZmList_HH
#define ZmList_HH

#ifndef ZmLib_HH
#include <zof/ZmLib.hh>
#endif

#include <zof/ZuCmp.hh>
#include <zof/ZuObject.hh>

#include <zof/ZmNoLock.hh>
#include <zof/ZmGuard.hh>
#include <zof/ZmAssert.hh>
#include <zof/ZmRef.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmNode.hh>
#include <zof/ZmNodeFn.hh>

// ZmList is not a keyed container, but nodes have key and value accessors

// NTP (named template parameters) convention:
//
// ZmList<ZtString<>,			// list of ZtString<>s
//   ZmListLock<ZmRWLock,		// lock with R/W lock
//     ZmListCmp<ZuICmp>>>		// case-insensitive comparison

// NTP defaults
struct ZmList_Defaults {
  static constexpr auto KeyAxor = ZuDefaultAxor();
  static constexpr auto ValAxor = ZuDefaultAxor();
  template <typename T> using CmpT = ZuCmp<T>;
  template <typename T> using ValCmpT = ZuCmp<T>;
  using Lock = ZmNoLock;
  using Node = ZuVoid;
  enum { Shadow = 0 };
  struct HeapID : public ZuStringT<"ZmList"> { };
  enum { Sharded = 0 };
};

// ZmListKey - key accessor
template <auto KeyAxor_, typename NTP = ZmList_Defaults>
struct ZmListKey : public NTP {
  static constexpr auto KeyAxor = KeyAxor_;
};

// ZmListKeyVal - key and optional value accessors
template <
  auto KeyAxor_, auto ValAxor_,
  typename NTP = ZmList_Defaults>
struct ZmListKeyVal : public NTP {
  static constexpr auto KeyAxor = KeyAxor_;
  static constexpr auto ValAxor = ValAxor_;
};

// ZmListCmp - the comparator
template <template <typename> class Cmp_, typename NTP = ZmList_Defaults>
struct ZmListCmp : public NTP {
  template <typename T> using CmpT = Cmp_<T>;
};

// ZmListLock - the lock type used (ZmRWLock will permit concurrent reads)
template <class Lock_, class NTP = ZmList_Defaults>
struct ZmListLock : public NTP {
  using Lock = Lock_;
};

// ZmListNode - the base type for nodes
template <typename Node_, typename NTP = ZmList_Defaults>
struct ZmListNode : public NTP {
  using Node = Node_;
};

// ZmListShadow - shadow nodes, do not manage ownership
template <bool Shadow_, typename NTP = ZmList_Defaults>
struct ZmListShadow_;
template <typename NTP>
struct ZmListShadow_<true, NTP> : public NTP {
  enum { Shadow = true };
  struct HeapID : public ZuStringT<""> { };
};
template <typename NTP>
struct ZmListShadow_<false, NTP> : public NTP {
  enum { Shadow = false };
};
template <typename NTP = ZmList_Defaults>
using ZmListShadow = ZmListShadow_<true, NTP>;

// ZmListHeapID - the heap ID
template <ZuString HeapID_, class NTP = ZmList_Defaults>
struct ZmListHeapID : public NTP {
  using HeapID = ZuStringT<HeapID_>;
};

// ZmListSharded - heap is sharded
template <bool Sharded_, typename NTP = ZmList_Defaults>
struct ZmListSharded : public NTP {
  enum { Sharded = Sharded_ };
};

// ZmList node
template <typename Node>
struct ZmList_NodeExt {
  Node	*next = nullptr, *prev = nullptr;
};

template <typename T, typename NTP, typename Impl = void>
using ZmList_Node = ZmNode<
  T,
  NTP::KeyAxor,
  NTP::ValAxor,
  typename NTP::Node,
  ZmList_NodeExt,
  Impl,
  typename NTP::HeapID,
  NTP::Sharded>;

template <
  typename T_,
  class NTP = ZmList_Defaults,
  typename Node_ = void,
  typename Impl_ = void>
class ZmList : public ZmNodeFn<NTP::Shadow, typename NTP::Node> {
public:
  using T = T_;
  using Impl = ZuIf<ZuIsSame<Impl_, void>{}, ZmList, Impl_>;
  static constexpr auto KeyAxor = NTP::KeyAxor;
  static constexpr auto ValAxor = NTP::ValAxor;
  using KeyRet = decltype(KeyAxor(ZuDeclVal<const T &>()));
  using ValRet = decltype(ValAxor(ZuDeclVal<const T &>()));
  using Key = ZuRDecay<KeyRet>;
  using Val = ZuRDecay<ValRet>;
  using Cmp = NTP::template CmpT<T>;
  using ValCmp = NTP::template ValCmpT<Val>;
  using Lock = NTP::Lock;
  using NodeBase = NTP::Node;
  enum { Shadow = NTP::Shadow };
  using HeapID = NTP::HeapID;
  enum { Sharded = NTP::Sharded };

private:
  using NodeFn = ZmNodeFn<Shadow, NodeBase>;

  using Guard = ZmGuard<Lock>;
  using ReadGuard = ZmReadGuard<Lock>;

private:
  template <typename I> class Iter_;
template <typename> friend class Iter_;

public:
  using Node = ZuIf<ZuIsSame<Node_, void>{}, ZmList_Node<T_, NTP>, Node_>;
  using NodeRef = NodeFn::template Ref<Node>;
  using NodeMvRef = NodeFn::template MvRef<Node>;
  using NodePtr = Node *;

private:
  using NodeFn::nodeRef;
  using NodeFn::nodeDeref;
  using NodeFn::nodeDelete;
  using NodeFn::nodeAcquire;

  static Node *next(Node *node) {
    return static_cast<Node *>(node->Ext::next);
  }
  static void next(Node *node, Node *next_) {
    node->Ext::next = next_;
  }
  static Node *prev(Node *node) {
    return static_cast<Node *>(node->Ext::prev);
  }
  static void prev(Node *node, Node *prev_) {
    node->Ext::prev = prev_;
  }

  static KeyRet key(Node *node) {
    if (ZuLikely(node)) return node->Node::key();
    return ZuNullRef<T, Cmp>();
  }
  static Key keyMv(NodeMvRef node) {
    if (ZuLikely(node)) return ZuMv(*node).Node::key();
    return ZuNullRef<T, Cmp>();
  }
  static ValRet val(Node *node) {
    if (ZuLikely(node)) return node->Node::val();
    return ZuNullRef<Val, ValCmp>();
  }
  static Val valMv(NodeMvRef node) {
    if (ZuLikely(node)) return ZuMv(*node).Node::val();
    return ZuNullRef<Val, ValCmp>();
  }

private:
  template <typename I> struct Iter__ { // CRTP
    KeyRet key() {
      auto node = (*static_cast<I *>(this))();
      if (ZuLikely(node)) return node->key();
      return ZuNullRef<Key, Cmp>();
    }
    ValRet val() {
      auto node = (*static_cast<I *>(this))();
      if (ZuLikely(node)) return node->val();
      return ZuNullRef<Val, ValCmp>();
    }
  };

  template <typename I> class Iter_ : public Iter__<I> { // CRTP
    Iter_(const Iter_ &) = delete;
    Iter_ &operator =(const Iter_ &) = delete;

    using List = Impl;
  friend List;
  friend ZmList;

  protected:
    Iter_(Iter_ &&) = default;
    Iter_ &operator =(Iter_ &&) = default;

    Iter_(List &list) : m_list(list) { }

  public:
    void reset() {
      m_list.iterBegin(static_cast<I &>(*this));
    }
    Node *operator ()() {
      return m_list.iterate(static_cast<I &>(*this));
    }

    unsigned count() const { return m_list.count_(); }

  protected:
    List	&m_list;
    Node	*m_node;
  };

public:
  class Iter : public Iter_<Iter> {
    Iter(const Iter &) = delete;
    Iter &operator =(const Iter &) = delete;

    using List = Impl;
  friend List;
    using Base = Iter_<Iter>;

    using Base::m_list;

  public:
    Iter(Iter &&) = default;
    Iter &operator =(Iter &&) = default;

    Iter(List &list) : Base{list} { list.iterBegin(*this); }
    ~Iter() { m_list.iterEnd(); }

    void push(List &&list) {
      m_list.pushIterateList(*this, ZuMv(list));
    }
    template <typename P>
    NodeRef push(P &&data) {
      return m_list.pushIterate(*this, ZuFwd<P>(data));
    }
    template <typename P0, typename P1>
    NodeRef push(P0 &&p0, P1 &&p1) {
      return push(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
    }
    void pushNode(Node *node) {
      m_list.pushIterateNode(*this, node);
    }

    void unshift(List &&list) {
      m_list.unshiftIterateList(*this, ZuMv(list));
    }
    template <typename P>
    NodeRef unshift(P &&data) {
      return m_list.unshiftIterate(*this, ZuFwd<P>(data));
    }
    template <typename P0, typename P1>
    NodeRef unshift(P0 &&p0, P1 &&p1) {
      return unshift(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
    }
    void unshiftNode(Node *node) {
      m_list.unshiftIterateNode(*this, node);
    }

    NodeMvRef del() { return this->m_list.iterDel(*this); }
  };

  class CIter : public Iter_<CIter> {
    CIter(const CIter &) = delete;
    CIter &operator =(const CIter &) = delete;

    using List = Impl;
  friend List;
    using Base = Iter_<CIter>;

    using Base::m_list;

  public:
    CIter(CIter &&) = default;
    CIter &operator =(CIter &&) = default;

    CIter(const List &list) : Base{const_cast<List &>(list)} {
      const_cast<List &>(list).iterBegin(*this);
    }
    ~CIter() { m_list.iterEnd(); }
  };

  ZmList() = default;

  ZmList(const ZmList &) = delete;
  ZmList &operator =(const ZmList &) = delete;

private:
  struct Chain {
    Node	*head;
    Node	*tail;
    unsigned	count;
  };

  Chain detach() {
    Guard guard(m_lock);
    Chain chain{m_head, m_tail, m_count};
    m_head = m_tail = nullptr;
    m_count = 0;
    return chain;
  }

  // The caller holds the destination lock and supplies a non-empty chain.
  void splice_(Node *before, Node *after, Chain chain) {
    prev(chain.head, before);
    next(chain.tail, after);
    if (before)
      next(before, chain.head);
    else
      m_head = chain.head;
    if (after)
      prev(after, chain.tail);
    else
      m_tail = chain.tail;
    m_count += chain.count;
  }

public:
  ZmList(ZmList &&list) noexcept {
    auto chain = list.detach();
    m_head = chain.head, m_tail = chain.tail;
    m_count = chain.count;
  }
  ZmList &operator =(ZmList &&list) noexcept {
    auto chain = list.detach();
    Guard guard(m_lock);
    clean_();
    m_head = chain.head, m_tail = chain.tail;
    m_count = chain.count;
    return *this;
  }
  ZmList &operator +=(ZmList &&list) {
    push(ZuMv(list));
    return *this;
  }
  ZmList &operator -=(ZmList &&list) {
    unshift(ZuMv(list));
    return *this;
  }

  ~ZmList() { clean_(); }

  // unsigned count() const { ReadGuard guard(m_lock); return m_count; }
  bool empty() const { ReadGuard guard(m_lock); return !m_count; }
  unsigned count_() const { return m_count; }
  bool empty_() const { return !m_count; }

  template <typename P> void add(P &&data) { push(ZuFwd<P>(data)); }
  template <typename P> void addNode(P &&node) { pushNode(ZuFwd<P>(node)); }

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

  template <typename P>
  static auto matchKey(const P &key) {
    return [&key](const Node *node) -> bool {
      return Cmp::equals(node->Node::key(), key);
    };
  }
  template <typename P>
  static auto matchData(const P &data) {
    return [&data](const Node *node) -> bool {
      return node->Node::data() == data;
    };
  }

public:

  template <typename P, ZuIfT<(IsKey<P>{}) || (IsData<P>{}), int> = 0>
  NodeRef find(const P &key) {
    if constexpr (IsKey<P>{}) {
      return find_(matchKey(key));
    } else {
      return find_(matchData(key));
    }
  }
  template <typename P0, typename P1>
  NodeRef find(P0 &&p0, P1 &&p1) {
    return find(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }

  template <typename P, ZuIfT<(IsKey<P>{}) || (IsData<P>{}), int> = 0>
  Node *findPtr(const P &key) {
    if constexpr (IsKey<P>{}) {
      return find_(matchKey(key));
    } else {
      return find_(matchData(key));
    }
  }

  template <typename P, ZuIfT<(IsKey<P>{}) || (IsData<P>{}), int> = 0>
  Key findKey(const P &data) {
    if constexpr (IsKey<P>{}) {
      return data(find_(matchKey(data)));
    } else {
      return key(find_(matchData(data)));
    }
  }
  template <typename P0, typename P1>
  Key findKey(P0 &&p0, P1 &&p1) {
    return findKey(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }

  template <typename P, ZuIfT<(IsKey<P>{}) || (IsData<P>{}), int> = 0>
  Val findVal(const P &key) {
    if constexpr (IsKey<P>{}) {
      return val(find_(matchKey(key)));
    } else {
      return val(find_(matchData(key)));
    }
  }
  template <typename P0, typename P1>
  Val findVal(P0 &&p0, P1 &&p1) {
    return findVal(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }

private:
  template <typename Match>
  NodeRef find_(Match match) {
    Node *node;
    Guard guard(m_lock);
    if (!m_count) return nullptr;
    for (node = m_head; node && !match(node); node = next(node));
    return node;
  }

public:

  template <typename P, ZuIfT<(IsKey<P>{}) || (IsData<P>{}), int> = 0>
  NodeRef del(const P &key) {
    if constexpr (IsKey<P>{}) {
      return del_(matchKey(key));
    } else {
      return del_(matchData(key));
    }
  }
  template <typename P0, typename P1>
  NodeMvRef del(P0 &&p0, P1 &&p1) {
    return del(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }
  NodeMvRef delNode(Node *node) {
    Guard guard(m_lock);
    if (ZuUnlikely(!node)) return {};
    if (!del__(node)) return {};
    return nodeAcquire(node);
  }

  template <typename P, ZuIfT<(IsKey<P>{}) || (IsData<P>{}), int> = 0>
  Key delKey(const P &key) {
    if constexpr (IsKey<P>{}) {
      return keyMv(del_(matchKey(key)));
    } else {
      return keyMv(del_(matchData(key)));
    }
  }
  template <typename P0, typename P1>
  Key delKey(P0 &&p0, P1 &&p1) {
    return delKey(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }
  template <typename P>
  Key delNodeKey(Node *node) {
    Guard guard(m_lock);
    if (ZuUnlikely(!node)) return {};
    if (!del__(node)) return {};
    return nodeAcquire(node);
  }

  template <typename P, ZuIfT<(IsKey<P>{}) || (IsData<P>{}), int> = 0>
  Val delVal(const P &key) {
    if constexpr (IsKey<P>{}) {
      return valMv(del_(matchKey(key)));
    } else {
      return valMv(del_(matchData(key)));
    }
  }
  template <typename P0, typename P1>
  Val delVal(P0 &&p0, P1 &&p1) {
    return delVal(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }
  template <typename P>
  Val delNodeVal(Node *node) {
    Guard guard(m_lock);
    if (ZuUnlikely(!node)) return {};
    if (!del__(node)) return {};
    return nodeAcquire(node);
  }

private:
  template <typename Match>
  NodeMvRef del_(Match match) {
    Guard guard(m_lock);
    if (!m_count) return nullptr;
    Node *node;
    for (node = m_head; node && !match(node); node = next(node));
    if (ZuUnlikely(!node)) return {};
    if (!del__(node)) return {};
    return nodeAcquire(node);
  }

public:
  void push(ZmList &&list) {
    if (this == &list) return;
    auto chain = list.detach();
    if (!chain.head) return;
    Guard guard(m_lock);
    splice_(m_tail, nullptr, chain);
  }
  template <typename P, ZuIfT<!ZuIsSame<P, Impl>{}, int> = 0>
  NodeRef push(P &&data) {
    NodeRef node = new Node{ZuFwd<P>(data)};
    pushNode(node);
    return node;
  }
  template <typename P0, typename P1>
  NodeRef push(P0 &&p0, P1 &&p1) {
    return push(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }
  template <bool _ = !ZuIsSame<NodeRef, Node *>{}, ZuIfT<_, int> = 0>
  void pushNode(const NodeRef &node_) { pushNode(node_.ptr()); }
  template <bool _ = !ZuIsSame<NodeRef, Node *>{}, ZuIfT<_, int> = 0>
  void pushNode(NodeRef &&node_) {
    Node *node = ZuMv(node_).release();
    Guard guard(m_lock);
    pushNode_(node);
  }
  void pushNode(Node *node) {
    nodeRef(node);
    Guard guard(m_lock);
    pushNode_(node);
  }
private:
  void pushNode_(Node *node) {
    next(node, nullptr);
    prev(node, m_tail);
    if (!m_tail)
      m_head = node;
    else
      next(m_tail, node);
    m_tail = node;
    ++m_count;
  }
public:
  NodeMvRef pop() {
    Guard guard(m_lock);
    Node *node;

    if (!(node = m_tail)) return nullptr;

    if (!(m_tail = prev(node)))
      m_head = nullptr;
    else
      next(m_tail, nullptr);

    prev(node, nullptr);

    NodeMvRef ret = node;

    nodeDeref(node);
    --m_count;

    return ret;
  }
  Key popKey() { return keyMv(pop()); }
  Val popVal() { return valMv(pop()); }
  NodeRef rpop() {
    Guard guard(m_lock);
    Node *node;

    if (!(node = m_tail)) return nullptr;

    if (!(m_tail = prev(node)))
      m_tail = node;
    else {
      next(node, m_head);
      prev(m_head, node);
      m_head = node;
      prev(m_head, nullptr);
      next(m_tail, nullptr);
    }

    return node;
  }
  Key rpopKey() { return keyMv(rpop()); }
  Val rpopVal() { return valMv(rpop()); }

  void unshift(ZmList &&list) {
    if (this == &list) return;
    auto chain = list.detach();
    if (!chain.head) return;
    Guard guard(m_lock);
    splice_(nullptr, m_head, chain);
  }
  template <typename P, ZuIfT<!ZuIsSame<P, Impl>{}, int> = 0>
  NodeRef unshift(P &&data) {
    NodeRef node = new Node{ZuFwd<P>(data)};
    unshiftNode(node);
    return node;
  }
  template <typename P0, typename P1>
  NodeRef unshift(P0 &&p0, P1 &&p1) {
    return unshift(ZuFwdTuple(ZuFwd<P0>(p0), ZuFwd<P1>(p1)));
  }
  void unshiftNode(Node *node) {
    Guard guard(m_lock);

    nodeRef(node);
    prev(node, nullptr);
    next(node, m_head);
    if (!m_head)
      m_tail = node;
    else
      prev(m_head, node);
    m_head = node;
    ++m_count;
  }

  NodeMvRef shift() {
    Guard guard(m_lock);
    Node *node;

    if (!(node = m_head)) return nullptr;

    if (!(m_head = next(node)))
      m_tail = nullptr;
    else
      prev(m_head, nullptr);

    next(node, nullptr);

    NodeMvRef ret = node;

    nodeDeref(node);
    --m_count;

    return ret;
  }
  Key shiftKey() { return keyMv(shift()); }
  Val shiftVal() { return valMv(shift()); }
  NodeRef rshift() {
    Guard guard(m_lock);
    Node *node;

    if (!(node = m_head)) return nullptr;

    if (!(m_head = next(node)))
      m_head = node;
    else {
      prev(node, m_tail);
      next(m_tail, node);
      m_tail = node;
      next(m_tail, nullptr);
      prev(m_head, nullptr);
    }

    return node;
  }
  Key rshiftKey() { return keyMv(rshift()); }
  Val rshiftVal() { return valMv(rshift()); }

  T head() const {
    ReadGuard guard(m_lock);
    if (ZuUnlikely(!m_head)) return T{};
    return m_head->Node::data();
  }
  NodeRef headNode() const { ReadGuard guard(m_lock); return m_head; }
  NodePtr headPtr() const { ReadGuard guard(m_lock); return m_head; }
  T tail() const {
    ReadGuard guard(m_lock);
    if (ZuUnlikely(!m_tail)) return T{};
    return m_tail->Node::data();
  }
  NodeRef tailNode() const { ReadGuard guard(m_lock); return m_tail; }
  NodePtr tailPtr() const { ReadGuard guard(m_lock); return m_tail; }

  void clean() {
    Guard guard(m_lock);
    clean_();
    m_head = m_tail = nullptr;
    m_count = 0;
  }

  auto iter() { return Iter{static_cast<Impl &>(*this)}; }
  auto citer() const { return CIter{static_cast<const Impl &>(*this)}; }

protected:
  template <typename I>
  void iterBegin(I &iter) {
    m_lock.lock();
    iter.m_node = nullptr;
  }
  template <typename I>
  Node *iterate(I &iter) {
    Node *node = iter.m_node;

    if (!node)
      node = m_head;
    else
      node = next(node);

    if (!node) return nullptr;

    return iter.m_node = node;
  }
  template <typename I, typename P>
  NodeRef pushIterate(I &iter, P &&data) {
    pushIterateNode(iter, new Node{ZuFwd<P>(data)});
  }
  template <typename I>
  void pushIterateList(I &iter, ZmList &&list) {
    if (this == &list) return;
    auto chain = list.detach();
    if (!chain.head) return;
    Node *node = iter.m_node;
    splice_(node ? node : m_tail, node ? next(node) : nullptr, chain);
  }
  template <typename I>
  void pushIterateNode(I &iter, Node *node) {
    Node *prevNode = iter.m_node;

    if (!prevNode) { pushNode(node); return; }

    nodeRef(node);
    if (Node *nextNode = next(prevNode)) {
      next(node, nextNode);
      prev(nextNode, node);
    } else {
      m_tail = node;
      next(node, nullptr);
    }
    prev(node, prevNode);
    next(prevNode, node);
    ++m_count;
  }

  template <typename I, typename P>
  NodeRef unshiftIterate(I &iter, P &&data) {
    unshiftIterateNode(iter, new Node{ZuFwd<P>(data)});
  }
  template <typename I>
  void unshiftIterateList(I &iter, ZmList &&list) {
    if (this == &list) return;
    auto chain = list.detach();
    if (!chain.head) return;
    Node *node = iter.m_node;
    splice_(node ? prev(node) : nullptr, node ? node : m_head, chain);
  }
  template <typename I>
  void unshiftIterateNode(I &iter, Node *node) {
    Node *nextNode = iter.m_node;

    if (!nextNode) { unshiftNode(node); return; }

    nodeRef(node);
    if (Node *prevNode = prev(nextNode)) {
      prev(node, prevNode);
      next(prevNode, node);
    } else {
      m_head = node;
      prev(node, nullptr);
    }
    next(node, nextNode);
    prev(nextNode, node);
    ++m_count;
  }

  template <typename I>
  NodeMvRef iterDel(I &iter) {
    if (!m_count) return nullptr;

    Node *node = iter.m_node;

    if (ZuUnlikely(!node)) return {};
    iter.m_node = prev(node);
    if (!del__(node)) return {};
    return nodeAcquire(node);
  }

  void iterEnd() {
    m_lock.unlock();
  }

  bool del__(Node *node) {
    Node *prevNode = prev(node);
    Node *nextNode = next(node);

    if (!prevNode && !nextNode && (m_head != node || m_tail != node))
      return false;

    ZmAssert(prevNode || nextNode || (m_head == node && m_tail == node));

    if (!prevNode)
      m_head = nextNode;
    else
      next(prevNode, nextNode);

    if (!nextNode)
      m_tail = prevNode;
    else
      prev(nextNode, prevNode);

    --m_count;

    next(node, nullptr);
    prev(node, nullptr);
    return true;
  }

  void clean_() {
    // Shadow lists own no references and do not clear individual node links.
    // Their owner may already have released the nodes before resetting the
    // list, so neither clean nor destruction may traverse those pointers.
    if constexpr (!Shadow) {
      if (!m_count) return;

      Node *node = m_head, *prevNode;

      while (prevNode = node) {
	node = next(prevNode);
	nodeDeref(prevNode);
	nodeDelete(prevNode);
      }
    }
  }

  Lock		m_lock;
    unsigned	  m_count = 0;
    Node	  *m_head = nullptr;
    Node	  *m_tail = nullptr;
};

template <typename P0, typename P1, typename NTP = ZmList_Defaults>
using ZmListKV =
  ZmList<ZuTuple<P0, P1>,
    ZmListKeyVal<ZuTupleAxor<0>(), ZuTupleAxor<1>(), NTP>>;

#define ZmListDerive(Name, T_, ...) \
  ZuDerive(Name ## _NTP, (__VA_ARGS__)); \
  ZuDerive(Name ## _Node, \
    (ZmList_Node<ZuPP_Strip(T_), Name ## _NTP, Name ## _Node>)); \
  ZuDerive(Name, \
    (ZmList<ZuPP_Strip(T_), Name ## _NTP, Name ## _Node, Name>));

#define ZmListDeriveT_4(Args, Name, T_, NTP) \
  ZuPP_PfxTypename(Args) ZuDerive(Name ## _NTP, NTP); \
  ZuPP_PfxTypename(Args) \
    ZuDerive(Name ## _Node, (ZmList_Node<ZuPP_Strip(T_), \
      Name ## _NTP<ZuPP_Strip(Args)>, \
      Name ## _Node<ZuPP_Strip(Args)>>)); \
  ZuPP_PfxTypename(Args) ZuDerive(Name, \
    (ZmList<ZuPP_Strip(T_), \
      Name ## _NTP<ZuPP_Strip(Args)>, \
      Name ## _Node<ZuPP_Strip(Args)>, \
      Name<ZuPP_Strip(Args)>>));
#define ZmListDeriveT_5(Args, XArgs, Name, T_, NTP) \
  ZuPP_PfxTypename(Args) ZuDerive(Name ## _NTP, NTP); \
  ZuPP_PfxTypename(Args) \
    ZuDerive(Name ## _Node, (ZmList_Node<ZuPP_Strip(T_), \
      Name ## _NTP<ZuPP_Strip(Args)>, \
      Name ## _Node<ZuPP_Strip(Args)>>)); \
  ZuPP_PfxTypename((ZuPP_Strip(Args) ZuPP_StripAppend(XArgs))) \
    ZuDerive(Name, (ZmList<ZuPP_Strip(T_), \
      Name ## _NTP<ZuPP_Strip(Args)>, \
      Name ## _Node<ZuPP_Strip(Args)>, \
      Name<ZuPP_Strip(Args) ZuPP_StripAppend(XArgs)>>));
#define ZmListDeriveT_N(_0, _1, _2, _3, _4, Fn, ...) Fn
#define ZmListDeriveT(...) \
  ZmListDeriveT_N(__VA_ARGS__, \
    ZmListDeriveT_5(__VA_ARGS__), \
    ZmListDeriveT_4(__VA_ARGS__))

#endif /* ZmList_HH */
