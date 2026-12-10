//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// public Zum service-client wire types

#ifndef ZumTypes_HH
#define ZumTypes_HH

#ifndef ZumLib_HH
#include <zof/ZumLib.hh>
#endif

#include <zof/ZtArray.hh>
#include <zof/ZtBitmap.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZtFmt.hh>
#include <zof/ZtString.hh>

namespace Zum {

ZtFlagsNS(ZumAPI, ClientGrant, uint8_t, AuthCode, ClientCredentials, Refresh);
namespace ClientGrant {
  constexpr ZuCSpan delim() { return ","; }
  using Fmt = ZtFmt::Flags<delim>;
}

ZuDerive(String, ZtString<ZtStringHeapID<"Zum.String">>);
ZuDerive(TextScratch, (ZtString<ZtStringSharded<true,
  ZtStringHeapID<"Zum.String">>>));
ZuDerive(Bytes, (ZtArray<uint8_t, ZtArrayHeapID<"Zum.Bytes">>));
ZuDerive(SecretString, (ZtString<ZtStringSecret<true,
  ZtStringHeapID<"Zum.String">>>));
ZuDerive(Secret, (ZtArray<uint8_t, ZtArraySecret<true,
  ZtArrayHeapID<"Zum.Bytes">>>));
struct VecHeapID : public ZuStringT<"Zum.Vec"> { };
using VecHeap = ZtArrayHeapID_<VecHeapID>;
ZuDerive(StringVec, (ZtArray<String, VecHeap>));
ZuDerive(BytesVec, (ZtArray<Bytes,
  ZtArrayHeapID<"Zum.Saga.Images">>));
ZuDerive(IDVec, (ZtArray<uint64_t, VecHeap>));
ZuDerive(ActionIDVec, (ZtArray<uint32_t, VecHeap>));

using AppID = uint64_t;
using UserID = uint64_t;
using RoleID = uint64_t;
using ProviderID = uint64_t;
using ActionID = uint32_t;
using ActionBitmap = ZtBitmapT<"Zum.Actions">;

} // namespace Zum

#endif /* ZumTypes_HH */
