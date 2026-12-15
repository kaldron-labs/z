//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZfixSBE.hh>
#include <zof/ZtArray.hh>

using namespace ZuFieldProp;
using namespace ZfixSBE;

struct Row {
  uint32_t	bid = 0;
  uint16_t	quantity = 0;
};

#if Zfix_SBE_SCHEMA_CASE == 1
ZfStruct(, (Row, SBE),
  (bid,		(SBE::ID<1>),				UInt32),
  (quantity,	(SBE::ID<2>, SBE::Offset<3>),		UInt16));
#else
ZfStruct(, (Row, SBE),
  (bid,		(SBE::ID<1>),				UInt32),
  (quantity,	(SBE::ID<2>, SBE::Offset<4>),		UInt16));
#endif

using First = MT<Row, 1, 7>;
#if Zfix_SBE_SCHEMA_CASE == 2
using Second = MT<Row, 1, 7, Schema<1>>;
#else
using Second = MT<Row, 2, 7>;
#endif
static_assert(sizeof(MTList<First, Second>) > 0);

#if Zfix_SBE_SCHEMA_CASE >= 3
struct InvalidOrder {
  uint16_t	fixed = 0;
  ZtArray<Row>	rows;
  ZuBSpan	data;
};
#if Zfix_SBE_SCHEMA_CASE == 3
ZfStruct(, (InvalidOrder, SBE),
  (rows,	(SBE::Group<Row>),			UDTVec),
  (fixed,,						UInt16));
#elif Zfix_SBE_SCHEMA_CASE == 4
ZfStruct(, (InvalidOrder, SBE),
  (data,	(SBE::VarData<uint8_t>),			Bytes),
  (rows,	(SBE::Group<Row>),			UDTVec));
#elif Zfix_SBE_SCHEMA_CASE == 5
ZfStruct(, (InvalidOrder, SBE),
  (fixed,,						UInt16),
  (data,	(SBE::VarData<uint8_t>, SBE::Offset<2>),	Bytes));
#endif
using Invalid = MT<InvalidOrder, 3, 7>;
auto verifyInvalid(ZuBSpan input) { return verify<Invalid>(input); }
#endif

auto verifySchema(ZuBSpan input) { return verify<First>(input); }
