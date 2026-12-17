//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZdbTest_HH
#define ZdbTest_HH

#include <zof/ZuLib.hh>
#include <zof/ZuArray.hh>
#include <zof/ZuInt.hh>

#include <zof/ZfStruct.hh>
#include <zof/ZfJSON.hh>

#include <zof/Zfb.hh>

#include <zof/Zdb.hh>


namespace zdbtest {

template <typename T>
using PolicyStorage = Zi::IOBufBuiltin<Zdb_::IOBuf,
  Zi::BuiltinSize<Zdb_::IOBuf, ZiIOBuf_Align>(ZdbBuf_Size<T>{}),
  ZiIOBuf_Align, ZdbBuf_HeapID<T>>;

ZtEnumNS(, Side, int8_t, Buy, Sell);
namespace Side { Zfb::AsEnum<"zdbtest.fbs.Side"> ZfbFmt(Map *); }

struct Order {
friend ZfStructPrint ZuPrintType(Order *);
friend ZuStringT<"zdbtest.order"> ZdbHeapID(Order *);
friend ZuUnsigned<512> ZdbBufSize(Order *);
friend ZuStringT<"zdbtest.order.buf"> ZdbBufHeapID(Order *);
friend Zfb::AsTable<"zdbtest.fbs.Order"> ZfbFmt(Order *);

  using Prices = ZtArray<int, ZtArrayHeapID<"Zdb.Test.Order.Prices">>;
  using Qtys = ZtArray<int, ZtArrayHeapID<"Zdb.Test.Order.Qtys">>;

  ZuCArray<32>		symbol;
  ZuNBox<uint64_t>	orderID;
  ZuCArray<32>		link;
  ZuCArray<32>		clOrdID;
  ZuNBox<uint64_t>	seqNo;
  int8_t		side;
  Prices		prices;
  Qtys			qtys;
  ZtBitmap		flags;
};

ZfStruct(, (Order, FB, JSON),
  (symbol,	(Ctor<0>, Keys<0>),				String),
  (orderID,	(Ctor<1>, Keys<0>, Mutable),			UInt64),
  (link,	(Ctor<2>, (Keys<1, 2>), Group<2>, Descend<2>),	String),
  (clOrdID,	(Ctor<3>, Keys<1>, Mutable),			String),
  (seqNo,	(Ctor<4>, Keys<2>, Descend<2>, Mutable),	UInt64),
  (side,	(Ctor<5>, Enum<Side::Map>),			Int8),
  (prices,	(Ctor<6>, Mutable),				Int32Vec),
  (qtys,	(Ctor<7>, Mutable),				Int32Vec),
  (flags,	(Ctor<8>, Mutable, Deflt<"4,8,16-42"_z>),	UDT));


ZdbTableDerive(OrderTable, Order);
ZuAssert((ZuIsSame<ZdbRow<Order>, OrderTable_Row>{}));
ZuAssert((ZuIsSame<Zdb_::Cache<Order>::Node, OrderTable_Row>{}));

}

#endif /* ZdbTest_HH */
