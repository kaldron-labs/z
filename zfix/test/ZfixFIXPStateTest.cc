//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdio.h>
#include <string.h>

#include <zof/ZuHex.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZfixFIXP.hh>

using namespace ZuTestUtil;

namespace FIXP = Zfix::FIXP;
namespace SBE = ZfixSBE;

struct FixtureRow {
  const char	*name;
  ZuCSpan	expectation;
  ZuBSpan	bytes;
};

template <typename Visit> static bool readFixtures(Visit &&visit) {
  auto file = fopen(Zfix_FIXP_VECTORS, "r");
  if (!file) return false;
  ZuGuard close{[file] { fclose(file); }};
  char line[1024];
  while (fgets(line, sizeof(line), file)) {
    auto end = strchr(line, '\n');
    if (!end) return false;
    if (line[0] == '#') continue;
    if (end > line && end[-1] == '\r') --end;

    auto kind = strchr(line, '\t');
    if (!kind || kind == line) return false;
    *kind++ = 0;
    auto hex = strchr(kind, '\t');
    if (!hex || hex == kind) return false;
    *hex++ = 0;
    auto length = end - hex;
    if (length <= 0 || (length & 1)) return false;
    auto octets = reinterpret_cast<uint8_t *>(hex);
    uint64_t size = uint64_t(length)>>1;
    if (ZuHex::decode<false>({octets, size}, {octets, uint64_t(length)}) != size)
      return false;
    if (!visit(FixtureRow{line, kind, {octets, size}})) return true;
  }
  return !ferror(file);
}

// The returned span is backed by caller-owned storage.
static ZuBSpan fixtureFrame(ZuCSpan name, ZuSpan<uint8_t> storage) {
  ZuBSpan frame;
  auto dst = storage.data();
  auto capacity = storage.length();
  if (!readFixtures([name, dst, capacity, &frame](const FixtureRow &row) {
    if (ZuCSpan{row.name} != name) return true;
    if (row.bytes.length() <= capacity) {
      memcpy(dst, row.bytes.data(), row.bytes.length());
      frame = {dst, row.bytes.length()};
    }
    return false;
  })) return {};
  return frame;
}

template <typename Entry> struct ControlFields {
  using Fields = ZuActiveFields<typename Entry::Object, typename Entry::Facet>;
  using Names = ZuFieldNames<ZuFieldIDs<Fields>>;

  template <ZuString Name> static constexpr unsigned Index = Names::template index<Name, true>;
  template <ZuString Name> static constexpr bool Has = Index<Name> < Fields::N;
  template <ZuString Name> using Field = ZuType<Index<Name>, Fields>;
};

template <ZuString Name, typename Entry, typename Wire>
static bool scalar(SBE::View<Entry> view, Wire expected, unsigned state = SBE::Presence::Value) {
  using Fields = ControlFields<Entry>;
  if constexpr (!Fields::template Has<Name>) return true;
  else {
    using F = Fields::template Field<Name>;
    auto value = view.template get<F>();
    return value.state == state && value.value == expected;
  }
}

template <ZuString Name, typename Entry>
static bool payloadMatches(SBE::View<Entry> view, ZuBSpan expected) {
  using Fields = ControlFields<Entry>;
  if constexpr (!Fields::template Has<Name>) return true;
  else {
    using F = Fields::template Field<Name>;
    auto value = view.template get<F>();
    return value && value.value == expected;
  }
}

template <typename Entry>
static const char *checkEnum(SBE::View<Entry> view, const FixtureRow &row) {
  using Fields = ControlFields<Entry>;
  constexpr unsigned id = Entry::TemplateID;
  unsigned mapped = 0, offset = 0;
  bool open = row.expectation == "raw-enum", ok = true;

  ZuUnroll::all<typename Fields::Fields>([view, &row, open, &mapped, &offset, &ok]<typename F>() {
    if constexpr (ZuFieldProp::HasEnum<typename F::Props>{}) {
      auto value = view.template get<F>();
      auto slot = view.template slot<F>();
      constexpr unsigned at = id == 4 || id == 14 ? 24 : 32;
      constexpr uint8_t expected =
	id == 1 ? 1 : id == 2 ? 0 : id == 7 ? 4 : id == 14 ? 3 : 2;
      ++mapped;
      offset = at;
      ok = value && value.value == (open ? uint8_t(0x7e) : expected) &&
	slot.length() == 1 && slot.data() == row.bytes.data() + at;
    }
  });
  constexpr bool hasEnum = id <= 4 || id == 7 || id == 13 || id == 14;
  if (!ok || mapped != unsigned(hasEnum) || (open && !hasEnum))
    return "enum raw value or wire slot";
  if (open) {
    typename Entry::Object object;
    auto loaded = SBE::load<Entry>(row.bytes, object);
    auto built = SBE::construct<Entry>(row.bytes);
    if (loaded.status != SBE::Status::Conversion || loaded.offset != offset ||
	!built.template is<SBE::Result>())
      return "unknown enum typed conversion";
    auto failed = built.template p<SBE::Result>();
    if (failed.status != SBE::Status::Conversion || failed.offset != offset)
      return "unknown enum construction result";
  }
  return nullptr;
}

template <typename Entry>
static const char *checkControl(SBE::View<Entry> view, const FixtureRow &row) {
  constexpr unsigned id = Entry::TemplateID;
  static_assert(bool(Entry::SequencedApplication) == (id == 17 || id == 18));
  using Fields = ControlFields<Entry>;

  if (auto failure = checkEnum(view, row)) return failure;
  if (row.expectation == "raw-enum") return nullptr;

  constexpr uint64_t stamp = 0x0102030405060708;
  constexpr uint64_t sequence = 0x1112131415161718;
  constexpr uint8_t uuid[] = {
    0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x46, 0x77,
    0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff
  };
  if (!scalar<"timestamp">(view, stamp) || !scalar<"requestTimestamp">(view, stamp) ||
      !scalar<"keepaliveInterval">(view, uint32_t(0x01020304)) ||
      !scalar<"fromSeqNo">(view, sequence) || !scalar<"count">(view, uint32_t(0x11223344)))
    return "unsigned little-endian fields";
  auto length = strlen(row.name);
  auto suffix = length >= 5 ? row.name + length - 5 : row.name;
  bool isNull = !strcmp(suffix, ".null");
  bool isZero = !strcmp(suffix, ".zero");
  auto state = isNull ? SBE::Presence::Null : SBE::Presence::Value;
  uint64_t seq = isNull ? UINT64_MAX : isZero ? 0 : id == 15 ? sequence - 1 : sequence;
  if (!scalar<"nextSeqNo">(view, seq, state) || !scalar<"lastSeqNo">(view, seq, state))
    return "optional sequence";
  if constexpr (Fields::template Has<"sessionID">) {
    using ID = Fields::template Field<"sessionID">;
    if (view.template slot<ID>() != ZuBSpan{uuid}) return "UUID wire order";
  }

  constexpr bool hasData = id <= 5 || id == 7 || id == 13 || id == 14;
  if constexpr (hasData) {
    const auto at = view.header().blockLength + 8;
    if (row.bytes.length() < at + 2) return "data prefix";
    uint64_t size = row.bytes.length() - at - 2;
    if (row.bytes[at] != uint8_t(size) || row.bytes[at + 1] != uint8_t(size>>8))
      return "data length bytes";
    ZuBSpan payload{row.bytes.data() + at + 2, size};
    if (!payloadMatches<"credentials">(view, payload) ||
	!payloadMatches<"classification">(view, payload) ||
	!payloadMatches<"reason">(view, payload))
      return "borrowed data value";
  }

  typename Entry::Object object;
  if (!SBE::load<Entry>(row.bytes, object)) return "typed load";
  if constexpr (Fields::template Has<"sessionID">)
    if (object.sessionID.bytes() != ZuBSpan{uuid}) return "native UUID order";

  uint8_t out[512];
  auto written = SBE::save<Entry>(out, object);
  if (!written || written.extent != row.bytes.length() ||
      ZuBSpan{out, written.extent} != row.bytes)
    return "byte-for-byte re-encode";
  return nullptr;
}

static const char *checkFixture(const FixtureRow &row, unsigned &templates) {
  const char *failure = nullptr;
  bool dispatched = false;
  auto result = SBE::dispatch<FIXP::Schema, FIXP::Catalog>(
    row.bytes, [&row, &templates, &dispatched, &failure]<typename Entry>(SBE::View<Entry> view) {
      dispatched = true;
      if (row.expectation == "valid") templates |= 1U << Entry::TemplateID;
      failure = checkControl(view, row);
    });

  if (row.expectation == "malformed")
    return !result && !dispatched ? nullptr : "malformed message was accepted";
  if (row.expectation == "unsupported-template") {
    return result.status == SBE::Status::UnknownIdentity && result.offset == 2 && !dispatched ?
      nullptr : "unsupported template identity";
  }
  if (!result || !dispatched || result.extent != row.bytes.length())
    return "complete verified FIXP frame";
  return failure;
}

static void goldenControls() {
  ZuTestScopeRT(goldenControls);
  unsigned templates = 0, valid = 0, raw = 0, unknown = 0, malformed = 0;
  bool validKind = true;
  bool read = readFixtures([
    &templates, &valid, &raw, &unknown, &malformed, &validKind
  ](const FixtureRow &row) {
    if (row.expectation == "state") return true;
    if (row.expectation == "valid") ++valid;
    else if (row.expectation == "raw-enum") ++raw;
    else if (row.expectation == "unsupported-template") ++unknown;
    else if (row.expectation == "malformed") ++malformed;
    else { validKind = false; return false; }

    auto failure = checkFixture(row, templates);
    ZuTestMgr::check(nullptr, !failure, row.name);
    if (failure) log_(row.name, ": ", failure);
    return true;
  });
  ZuCheckRT(read && validKind);
  ZuCheckRT(valid == 33 && raw == 7 && unknown == 2 && malformed == 6);
  ZuCheckRT(templates == ((1U << 19) - 2));
}

#include "ZfixFIXPStateScenarios.hh"

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(goldenControls);
  ZuTestCall(stateScenarios);
  return 0;
}
