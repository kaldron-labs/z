//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZfixFIXPContextScenarios_HH
#define ZfixFIXPContextScenarios_HH

#include "ZfixTestAllocator.hh"

#include <zof/ZuTestUtil.hh>

#include <zof/ZfixFIXPContext.hh>

namespace FIXPContextScenarios {

namespace SBE = ZfixSBE;
namespace FIXP = Zfix::FIXP;
using Zfix::FIXPRequestContext;
using Zfix::FIXPRxIdentity;
using Zfix::RequestContext;
namespace Hook = Zfix::Context_;
namespace Fmt = Zfix::Fmt;

struct Payload {
  ZuBSpan	value;
};

ZfStruct(, (Payload, SBE), (value, (SBE::ID<1>, SBE::VarData<uint16_t>), Bytes));

using Viewed = SBE::MT<Payload, 99, 1>;
using Native = SBE::MT<Payload, 99, 2>;
using OtherSchema = SBE::MT<Payload, 98, 1>;
using Classic = Zfix::MT<Payload, "D">;

enum { Prefix = 3, Suffix = 2 };
inline constexpr uint8_t TestID[FIXP::SessionID::Length] = {1, 2, 3};
inline constexpr uint8_t PayloadBytes[] = {0, 0x7f, 0x80, 0xff};

static ZmRef<ZiIOBuf> pooled() {
  using Policy = Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, ZiIOBuf, ZiIOBuf_DefltSize>;
  return ZfixTest::Allocator<Policy>::get()->allocBuf();
}

template <typename Entry>
static FIXPRequestContext make(ZmRef<ZiIOBuf> buffer, const typename Entry::Object &object) {
  if (!buffer || buffer->size - buffer->skip < Prefix + Suffix) return {};
  ZuSpan<uint8_t> body{buffer->data() + Prefix, buffer->size - buffer->skip - Prefix - Suffix};
  auto saved = SBE::save<Entry>(body, object);
  if (!saved) return {};
  buffer->length = Prefix + saved.extent + Suffix;
  FIXPRxIdentity identity{
    .sessionID = FIXP::SessionID{TestID}, .binding = 71, .seqNo = 20,
    .schemaID = Entry::SchemaID, .templateID = Entry::TemplateID,
    .flow = FIXP::Flow::Recoverable, .fromInitiator = true, .retransmitted = true
  };
  return {ZuMv(buffer), Prefix, uint32_t(saved.extent), identity, ZuTime{123}, 512};
}

static void backing()
{
  ZuTestScope(backing);
  auto buffer = pooled();
  auto context = make<Viewed>(buffer, Payload{PayloadBytes});
  ZuCheck(bool(context)); if (!context) return;
  auto original = context.bytes();
  auto held = context.view<Viewed>().get<ZfField(Payload, value)>();
  ZuCheck(held && held.value == ZuBSpan{PayloadBytes});
  ZuCheck(original.data() == buffer->data() + Prefix &&
    original.length() + Prefix + Suffix == buffer->length);
  ZuCheck(context.is<Viewed>() && !context.is<Native>() && !context.is<OtherSchema>());
  ZuCheck(!context.view<OtherSchema>().block());

  auto copy = context;
  auto raw = buffer.ptr();
  ZuCheck(raw->refCount() == 3);
  buffer = nullptr;
  context = {};
  ZuCheck(!context && context.memory() == 0 && !context.bytes());
  ZuCheck(raw->refCount() == 1 && copy.bytes().data() == original.data());
  ZuCheck(held.value.data() == original.data() + 10 && held.value == ZuBSpan{PayloadBytes});
  const auto &identity = copy.context();
  ZuCheck(identity.sessionID.octets[0] == 1 && identity.sessionID.octets[2] == 3 &&
    identity.binding == 71 && copy.seqNo() == 20 && identity.flow == FIXP::Flow::Recoverable);
  ZuCheck(identity.schemaID == Viewed::SchemaID && identity.templateID == Viewed::TemplateID &&
    identity.fromInitiator && identity.retransmitted && copy.received() == ZuTime{123});
  ZuCheck(copy.memory() == 512 && bool(SBE::verify<Viewed>(copy.bytes())));

  ZmRef<const ZiIOBuf> witness{raw};
  copy = {};
  ZuCheck(witness->refCount() == 1);
  FIXPRequestContext invalid{witness, Prefix, UINT32_MAX, {}};
  ZuCheck(!invalid && invalid.seqNo() == FIXP::NullSeqNo && witness->refCount() == 1);
}

struct Hooks {
  uint64_t	activeBinding = 71;
  unsigned	classic = 0, viewed = 0, native = 0, replies = 0;
  ZuBSpan	borrowed;
  FIXPRequestContext retained;

  template <typename Entry>
  Fmt::Error fixReceiveRx(Entry *, const Payload &, const RequestContext &) {
    ++classic; return {};
  }

  template <typename Entry>
  Fmt::Error fixReceiveRx(Entry *, const Payload &payload, const FIXPRequestContext &context) {
    ++native;
    borrowed = payload.value;
    retained = context;
    return {};
  }

  Fmt::Error fixReceiveRx(
    Viewed *, const SBE::View<Viewed> &view, const FIXPRequestContext &context)
  {
    auto field = view.get<ZfField(Payload, value)>();
    if (!field) return {Fmt::ErrorCode::Value};
    ++viewed;
    borrowed = field.value;
    retained = context;
    return {};
  }

  Fmt::Error fixReplyRx(Viewed *, Native *, const FIXPRequestContext &context) {
    if (!context.is<Viewed>() || context.context().binding != activeBinding)
      return {Fmt::ErrorCode::Unresolved};
    ++replies;
    return {};
  }
};

struct Unhandled { };

static void hooks()
{
  ZuTestScope(hooks);
  Hooks app;
  auto error = Hook::Receive<Hooks, Classic>::call(&app, nullptr, Payload{PayloadBytes}, {});
  ZuCheck(!error && app.classic == 1 && !app.viewed && !app.native);

  auto viewed = make<Viewed>(pooled(), Payload{PayloadBytes});
  ZuCheck(bool(viewed)); if (!viewed) return;
  auto value = viewed.view<Viewed>();
  error = Hook::receiveFIXP(&app, static_cast<Viewed *>(nullptr), value, viewed);
  ZuCheck(!error && app.classic == 1 && app.viewed == 1 && !app.native);
  auto staleView = app.borrowed;
  auto original = viewed.bytes();
  viewed = {};
  ZuCheck(app.retained && app.retained.bytes().data() == original.data() &&
    staleView == ZuBSpan{PayloadBytes});
  error = Hook::Reply<Hooks, Viewed, Native, FIXPRequestContext>::call(&app, app.retained);
  ZuCheck(!error && app.replies == 1);
  ++app.activeBinding;
  error = Hook::Reply<Hooks, Viewed, Native, FIXPRequestContext>::call(&app, app.retained);
  ZuCheck(error.code == Fmt::ErrorCode::Unresolved && app.replies == 1 &&
    app.retained.context().binding == 71);

  auto native = make<Native>(pooled(), Payload{PayloadBytes});
  ZuCheck(bool(native)); if (!native) return;
  auto object = native.view<Native>();
  error = Hook::receiveFIXP(&app, static_cast<Native *>(nullptr), object, native);
  ZuCheck(!error && app.classic == 1 && app.viewed == 1 && app.native == 1);
  native = {};
  ZuCheck(app.retained.is<Native>() && app.borrowed == ZuBSpan{PayloadBytes});
  error = Hook::Reply<Hooks, Viewed, Native, FIXPRequestContext>::call(&app, app.retained);
  ZuCheck(error.code == Fmt::ErrorCode::Unresolved && app.replies == 1);
  error = Hook::receiveFIXP(&app, static_cast<Viewed *>(nullptr), {}, app.retained);
  ZuCheck(error.code == Fmt::ErrorCode::Unresolved && app.viewed == 1);
  Unhandled unhandled;
  error = Hook::receiveFIXP(&unhandled, static_cast<Native *>(nullptr), object, app.retained);
  ZuCheck(error.code == Fmt::ErrorCode::Unresolved);
}

struct NativeNegotiate {
  unsigned	called = 0;

  Fmt::Error fixReceiveRx(
    FIXP::Entry<FIXP::Negotiate> *, const FIXP::Negotiate &, const FIXPRequestContext &)
  {
    ++called;
    return {};
  }
};

static void conversion()
{
  ZuTestScope(conversion);
  using Entry = FIXP::Entry<FIXP::Negotiate>;
  auto buffer = pooled();
  auto context = make<Entry>(buffer, FIXP::Negotiate{.clientFlow = FIXP::Flow::Idempotent});
  ZuCheck(bool(context)); if (!context) return;
  auto identity = context.context();
  auto length = uint32_t(context.bytes().length());
  context = {};
  buffer->data()[Prefix + 32] = 0x7e;
  ZuCheck(bool(SBE::verify<Entry>({buffer->data() + Prefix, length})));
  context = {ZuMv(buffer), Prefix, length, identity};
  NativeNegotiate app;
  auto error = Hook::receiveFIXP(
    &app, static_cast<Entry *>(nullptr), context.view<Entry>(), context);
  ZuCheck(error.code == Fmt::ErrorCode::Value && error.offset == 32 && !app.called);
}

} // FIXPContextScenarios

static void fixpContextScenarios()
{
  ZuTestScope(fixpContextScenarios);
  ZuTestCall((FIXPContextScenarios::backing));
  ZuTestCall((FIXPContextScenarios::hooks));
  ZuTestCall((FIXPContextScenarios::conversion));
}

#endif /* ZfixFIXPContextScenarios_HH */
