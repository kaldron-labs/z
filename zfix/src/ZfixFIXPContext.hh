//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// FIXP receive identity and retained SBE message backing

#ifndef ZfixFIXPContext_HH
#define ZfixFIXPContext_HH

#include <zof/ZfixLib.hh>

#include <stdint.h>

#include <zof/ZuSpan.hh>
#include <zof/ZuTime.hh>
#include <zof/ZmRef.hh>
#include <zof/ZiIOBuf.hh>

#include <zof/ZfixContext.hh>
#include <zof/ZfixFIXP.hh>

namespace Zfix {

struct FIXPRxIdentity {
  FIXP::SessionID	sessionID;
  uint64_t		binding = 0;
  uint64_t		seqNo = FIXP::NullSeqNo;
  uint16_t		schemaID = 0;
  uint16_t		templateID = 0;
  FIXP::Flow::T		flow = FIXP::Flow::None;
  bool			fromInitiator = false;
  bool			retransmitted = false;
};

// Copy this context with borrowed fields that escape the receive hook. It
// retains the detached frame and its receive identity across connection loss.
class FIXPRequestContext {
public:
  FIXPRequestContext() = default;

  // The range describes the checked SBE message, within its immutable backing.
  FIXPRequestContext(
    ZmRef<const ZiIOBuf> buffer, uint32_t offset, uint32_t length,
    FIXPRxIdentity identity, ZuTime received = {}, uint64_t memory = 0)
  {
    if (!buffer || !length || offset > buffer->length || length > buffer->length - offset)
      return;
    m_buffer = ZuMv(buffer);
    m_offset = offset;
    m_length = length;
    m_identity = identity;
    m_received = received;
    m_memory = memory;
  }

  explicit operator bool() const { return m_buffer.ptr(); }

  const FIXPRxIdentity &context() const { return m_identity; }
  uint64_t seqNo() const { return m_identity.seqNo; }
  ZuTime received() const { return m_received; }
  uint64_t memory() const { return m_memory; }

  ZuBSpan bytes() const {
    return m_buffer ? ZuBSpan{m_buffer->data() + m_offset, m_length} : ZuBSpan{};
  }

  template <typename Entry> bool is() const {
    return m_buffer && m_identity.schemaID == Entry::SchemaID &&
      m_identity.templateID == Entry::TemplateID;
  }

  template <typename Entry> ZfixSBE::View<Entry> view() const {
    if (!is<Entry>()) return {};
    return ZfixSBE::view<Entry>(bytes());
  }

private:
  ZmRef<const ZiIOBuf>	m_buffer;
  FIXPRxIdentity	m_identity;
  ZuTime		m_received;
  uint64_t		m_memory = 0;
  uint32_t		m_offset = 0;
  uint32_t		m_length = 0;
};

namespace Context_ {

// The selected view has completed checked dispatch. Prefer a view hook when
// both forms exist, and materialize an object only for a native-object hook.
template <typename Impl, typename Entry>
Fmt::Error receiveFIXP(
  Impl *impl, Entry *type, const ZfixSBE::View<Entry> &view, const FIXPRequestContext &context)
{
  using ViewHook = Receive<Impl, Entry, FIXPRequestContext, ZfixSBE::View<Entry>>;
  using ObjectHook = Receive<Impl, Entry, FIXPRequestContext>;
  if (!context.template is<Entry>()) return {Fmt::ErrorCode::Unresolved};
  if constexpr (ViewHook::Available) {
    return ViewHook::call(impl, type, view, context);
  } else if constexpr (ObjectHook::Available) {
    using Object = Entry::Object;
    using Layout = typename ZfixSBE::Handler<Entry>::Layout;
    auto decoded = Layout::construct(view);
    if (!decoded.template is<Object>()) {
      const auto &error = decoded.template p<ZfixSBE::Result>();
      return {Fmt::ErrorCode::Value, 0, unsigned(error.offset)};
    }
    return ObjectHook::call(impl, type, decoded.template p<Object>(), context);
  } else {
    return {Fmt::ErrorCode::Unresolved};
  }
}

} // Context_

} // Zfix

#endif /* ZfixFIXPContext_HH */
