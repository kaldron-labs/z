//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZmNode - intrusive container node (used by ZmHash, ZmRBTree, ...)

#ifndef ZmNode_HH
#define ZmNode_HH

#ifndef ZmLib_HH
#include <zof/ZmLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZmHeap.hh>

template <
  typename T,
  auto KeyAxor,
  auto ValAxor,
  typename Base,
  template <typename> class NodeExt,
  typename Impl,
  typename HeapID,
  bool Sharded,
  bool = ZuIs_<T, Base>{}>
class ZmNode_;

// node contains type
template <
  typename T_,
  auto KeyAxor_,
  auto ValAxor_,
  typename Base_,
  template <typename> class NodeExt,
  typename Impl_,
  typename HeapID,
  bool Sharded>
class ZmNode_<T_, KeyAxor_, ValAxor_, Base_, NodeExt, Impl_, HeapID, Sharded, false> :
    public ZmHeap<
      ZmNode_<T_, KeyAxor_, ValAxor_, Base_, NodeExt, Impl_, HeapID, Sharded>,
      !ZuIs_<HeapID, ZmHeapDisable>{}>,
    public Base_,
    public NodeExt<
      ZuIf<ZuIsSame<Impl_, void>{},
      ZmNode_<T_, KeyAxor_, ValAxor_, Base_, NodeExt, Impl_, HeapID, Sharded>, Impl_>> {
friend inline HeapID ZmHeapID(ZmNode_ *);
friend inline ZuBool<Sharded> ZmHeapSharded(ZmNode_ *);

public:
  using T = T_;
  static constexpr auto KeyAxor = KeyAxor_;
  static constexpr auto ValAxor = ValAxor_;
  using Data_ = ZuDecay<T>;
  using Ext = NodeExt<ZuIf<ZuIsSame<Impl_, void>{}, ZmNode_, Impl_>>;

  ZmNode_() = default;
  ZmNode_(const ZmNode_ &) = default;
  ZmNode_ &operator =(const ZmNode_ &) = default;
  ZmNode_(ZmNode_ &&) = default;
  ZmNode_ &operator =(ZmNode_ &&) = default;
  template <typename ...Args,
    decltype(Data_(ZuDeclVal<Args &&>()...), int()) = 0>
  ZmNode_(Args &&...args) : m_data{ZuFwd<Args>(args)...} { }
  template <typename Arg>
  ZmNode_ &operator =(Arg &&arg) {
    m_data = ZuFwd<Arg>(arg);
    return *this;
  }
  virtual ~ZmNode_() = default;

  ZuInline const auto &data() const & { return m_data; }
  ZuInline auto &data() & { return m_data; }
  ZuInline decltype(auto) data() && { return ZuMv(m_data); }

  ZuInline decltype(auto) key() const & { return KeyAxor(data()); }
  ZuInline decltype(auto) key() & { return KeyAxor(data()); }
  ZuInline decltype(auto) key() && { return KeyAxor(ZuMv(*this).data()); }

  ZuInline decltype(auto) val() const & { return ValAxor(data()); }
  ZuInline decltype(auto) val() & { return ValAxor(data()); }
  ZuInline decltype(auto) val() && { return ValAxor(ZuMv(*this).data()); }

private:
  Data_	m_data;
};

// node derives from type
template <
  typename T_,
  auto KeyAxor_,
  auto ValAxor_,
  typename Base_,
  template <typename> class NodeExt,
  typename Impl_,
  typename HeapID,
  bool Sharded>
class ZmNode_<T_, KeyAxor_, ValAxor_, Base_, NodeExt, Impl_, HeapID, Sharded, true> :
    public ZmHeap<
      ZmNode_<T_, KeyAxor_, ValAxor_, Base_, NodeExt, Impl_, HeapID, Sharded>,
      !ZuIs_<HeapID, ZmHeapDisable>{}>,
    public ZuDecay<T_>,
    public NodeExt<
      ZuIf<ZuIsSame<Impl_, void>{},
      ZmNode_<T_, KeyAxor_, ValAxor_, Base_, NodeExt, Impl_, HeapID, Sharded>, Impl_>> {
friend inline HeapID ZmHeapID(ZmNode_ *);
friend inline ZuBool<Sharded> ZmHeapSharded(ZmNode_ *);

public:
  using Base = ZuDecay<T_>;
  // ZuDerive_() causes gcc to choke on ZmPolyHash
  using Base::Base;
#if defined(_WIN32) && defined(__clang__)
  // Clang instantiates DLL-exported moves. Let special members decide whether
  // a node can be copied or moved instead of forwarding it to the payload.
  template <typename ...Args,
    ZuIfT<!(sizeof...(Args) == 1 && (ZuIsSame<ZuRDecay<Args>, ZmNode_>{} || ...)), int> = 0>
#else
  template <typename ...Args>
#endif
  ZmNode_(Args &&...args) : Base(ZuFwd<Args>(args)...) { }

  using T = T_;
  static constexpr auto KeyAxor = KeyAxor_;
  static constexpr auto ValAxor = ValAxor_;
  using U = ZuDecay<T>;
  using Ext = NodeExt<ZuIf<ZuIsSame<Impl_, void>{}, ZmNode_, Impl_>>;

  virtual ~ZmNode_() = default;

  ZuInline decltype(auto) data() const & {
    return static_cast<const U &>(*this);
  }
  ZuInline decltype(auto) data() & { return static_cast<U &>(*this); }
  ZuInline decltype(auto) data() && { return static_cast<U &&>(*this); }

  ZuInline decltype(auto) key() const & { return KeyAxor(data()); }
  ZuInline decltype(auto) key() & { return KeyAxor(data()); }
  ZuInline decltype(auto) key() && { return KeyAxor(ZuMv(*this).data()); }

  ZuInline decltype(auto) val() const & { return ValAxor(data()); }
  ZuInline decltype(auto) val() & { return ValAxor(data()); }
  ZuInline decltype(auto) val() && { return ValAxor(ZuMv(*this).data()); }
};

template <
  typename T,
  auto KeyAxor,
  auto ValAxor,
  typename Base,
  template <typename> class NodeExt,
  typename Impl,
  typename HeapID,
  bool Sharded>
using ZmNode =
  ZmNode_<T, KeyAxor, ValAxor, Base, NodeExt, Impl, HeapID, Sharded>;

#endif /* ZmNode_HH */
