# SBE codec and FIXP establishment verification

The configured Linux Clang debug build passed the three SBE runtime
suites, six schema compilation checks, and the FIXP state suite. The
standalone codec links through `libZfixFmt` and its formatting and
foundation dependencies. The ELF dependency list contains no transport
or FIX session library. [Implementation plan](plan.md#detailed-implementation)

- The scalar suite compares both byte orders, configured headers, signed
  widths, IEEE values and NaN nulls, character padding, fixed octet and
  scalar arrays, and raw and typed enum and set values.
- The group suite reads the published quote vector, advances across
  concatenated messages and nested data, checks entry and depth limits,
  and exercises old padding, appended fields, and a newer unresolvable
  group entry. The dual-facet fixture omits an unset FIX field and emits
  its SBE null slot. Borrowed reads keep input addresses and incur zero
  Z heap allocations in the measured fixed and group reads. Owning
  fields preserve their contents when the input or source is reused.
- The semantic suite compares exact decimal and date/time components in
  both byte orders and checks optional composites, overrides, and
  conversion failures for values beyond the native representation. A
  custom facet travels through a group of inline price composites. An
  inherited optional price keeps its null slot while its sibling's
  required override rejects null at the declared offset.
- The FIXP state suite verifies 48 independent codec cases, including all
  templates 1–18, malformed messages, unknown enum values, null versus
  zero sequences, and binary credentials. Its controlled clock drives
  initiator and acceptor establishment, rejection, keepalive and timeout,
  re-establishment, stale generations and acknowledgments, and logical
  finish. [Golden fixtures](../../../zfix/interop/sbe/README.md)

The configured check can be repeated from the repository root.

```sh
cmake --build build/clang-debug --parallel 4 --target \
  ZfixSBETest ZfixSBEGroupTest ZfixSBESemanticTest ZfixFIXPStateTest
ctest --test-dir build/clang-debug --output-on-failure --timeout 90 --parallel 4 \
  -R '^Zfix(SBE(Test|GroupTest|SemanticTest|SchemaTest-[0-9]+)|FIXPStateTest)$'
```

Independent peer qualification is recorded separately from managed Z
interop. [Peer qualification](peer_qualification.md)

## Managed attachment

The configured 17-test gate passed the SBE and FIXP suites alongside
the classic context, wire, framer, raw, and managed suites. The TCP
test pauses typed admission, resumes it once, sends a typed reply,
retains the input through disconnect, and checks that deferred work
releases the receive budget before teardown finishes.

The TLS fixture routes two preconfigured UUIDs on one listener. Each
link keeps the pending connection that authenticated and carries its
coalesced Sequence and application frame across attachment. An unknown
UUID and a credential rejection close their own candidates, and both
incumbents continue exchanging typed traffic.

The framing tests cover the standard inclusive SOFH size, custom
exclusive prefixes, unaligned and split headers, consecutive fixed
blocks of different lengths, and exact dispatch before callback.

[Managed link tests](../../../zfix/test/ZfixFIXPLinkTest.cc) ·
[TLS fixture](../../../zfix/itest/fixp_io_test.cc)
