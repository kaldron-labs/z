# SBE and FIXP peer qualification

The Aeron SBE tool passed the independent quote codec probe. The unmodified
fix2 echo utility completed the FIXP recovery exchange over TCP in both roles
against a Python peer that packed and parsed the wire fields independently.
These are early qualification results. Native Z codec exchange and the two
native Z session handshakes are recorded in the [interop handoff](verification.md).
The fixture [lock file](../../../zfix/interop/sbe/peers.lock) records source
revisions and artifact and schema hashes.

## Codec peer

Aeron SBE 1.42.1 generated Java bindings from the fixture's
[quote schema](../../../zfix/interop/sbe/quote.xml). On OpenJDK 27.0.1.1,
the generated decoder read a Python-packed quote, and the generated encoder
produced the same 64 octets. Agrona requires
`--add-exports java.base/jdk.internal.misc=ALL-UNNAMED` with that JDK.

The quote contains two levels, signed prices −73 and 81, quantities 17 and
300, venues `X` and `μ`, symbol `EUR/USD`, and an empty note. The digest
of the bare SBE message is
`7462dcd62b8c2a581936a50a72358777734d42795ae800428605775688944e24`.

```text
08 00 01 00 29 00 00 00 08 07 06 05 04 03 02 01
0d 00 02 00 01 b7 ff ff ff ff ff ff ff 11 00 00
00 01 00 58 02 51 00 00 00 00 00 00 00 2c 01 00
00 02 00 ce bc 07 00 45 55 52 2f 55 53 44 00 00
```

## Session peers

**fix2.** The checkout's FIXP XML is byte-for-byte identical to the v1.0
Technical Standard input. The Linux Go 1.27.4 build passed
`go test ./fixp/session ./sofh`. Five focused tests passed again with
`-count=1`, covering the None/Recoverable example, retransmission from
retained history, recovery of a live gap, a gap at establishment, and
client restart. Build the unmodified utility with `go build .` in
`contribs/fixpecho`. Its standard SOFH header uses network-order total
length and encoding `0xeb50`; its FIXP body uses schema 2748, version 0.
The fixture uses Idempotent client and Recoverable server flows.

- As acceptor, fix2 returned application payloads 1–3. The raw initiator
  sent template 11 with `FromSeqNo=2` and `Count=2`. Template 12 echoed
  the request timestamp, set `NextSeqNo=2` and `Count=2`, and preceded
  byte-identical copies of payloads 2 and 3. A subsequent live Sequence
  and payload both identified sequence 4.
- As initiator, fix2 sent four application payloads. The raw acceptor
  echoed sequence 1, advanced to 4, and withheld 2 and 3 until fix2
  requested that exact range. The correlated template 12 and payloads
  2 and 3 completed the gap. The utility finalized with four echoes,
  zero duplicates, zero NotApplied reports, and one connection.

The targeted upstream tests exercise those roles through an independent
byte interface as well. The echo application's schema 100/template 1
starts with two little-endian uint64 values, the probe number and timestamp.
[fix2 source](https://github.com/sylr/fix2/tree/7edb44b50133299038a6a53eb8c8ecf8bb447f7c)

**Silverflash.** Zulu JDK 8u492 (8.94.0.17) and Maven 3.9.12 built the exact
revision without source changes. The upstream report shows 32 passing tests
and three skips. With Idempotent flow configured in both roles, a TCP probe
recorded both session-ready events and received the opposite role's schema
41/template 22 payload at sequence 1. The client exited successfully after
exchange. The probe's server required the outer deadline for shutdown.

With the server configured for Recoverable flow, the same probe observed
authentication followed by a `ClassCastException` when
`FixpSession.setOutboundStream` cast `RecoverableFlowSender` to `FlowSender`.
The session-ready futures timed out. Use fix2 for independent wire recovery.
Silverflash uses a network-order length that excludes the six SOFH octets.
[Silverflash source](https://github.com/FIXTradingCommunity/silverflash/tree/ef066d2ffd4d123763e226c7caca1a976041e9f7)

**IronFix.** The inspected 0.6.0 revision
`e9175417f7cd5a0e43229eadec476255528e0b1e` targets v1.1 session behavior.
Its embedded v1.0 XML matches the standard input hash. The documented
engine can replay from memory on a connected session. Re-establishment
on another transport is available at the state-machine layer and lacks
an engine driver. The selected candidate is fix2, which also passed the
wire recovery qualification above.
[IronFix source](https://github.com/joaquinbejar/IronFix/tree/e9175417f7cd5a0e43229eadec476255528e0b1e)

## FIXP control vectors

The standard and Silverflash XML have equal schema attributes, type
definitions and template nodes for IDs 1–18 after trimming formatting
whitespace. The root block lengths in template order are
`25, 25, 25, 21, 36, 36, 25, 8, 24, 0, 36, 36, 25, 17, 24, 16, 12, 12`.
The eight-byte SBE header contains four little-endian uint16 values in
the order block length, template ID, schema ID and version. Type 13 is
the retransmission rejection. IDs 17 and 18 consume application sequence.
The mapped templates have no repeating groups. Template 19 is outside
this phase's catalog.
[FIXP 1.0 XML](https://github.com/FIXTradingCommunity/fixp-specification/blob/af0e9d7eca87b2b7a9a1ace996dd3076013e37d2/v1-0-STANDARD/resources/SBEschemaForFIXP.xml)

Use UUID `00112233-4455-4677-8899-aabbccddeeff` as the 16 octets in order.
Use timestamp `0x0102030405060708`, keepalive `0x01020304`, and present
sequence `0x1112131415161718` to expose endian and width differences.
For template 5 (Establish), the resulting bare SBE message is

```text
24 00 05 00 bc 0a 00 00 00 11 22 33 44 55 46 77
88 99 aa bb cc dd ee ff 08 07 06 05 04 03 02 01
04 03 02 01 18 17 16 15 14 13 12 11 05 00 00 ff
80 00 41
```

For template 6 (EstablishmentAck), switch the template octet from `05`
to `06` and omit the final seven octets for credential length and data.
For both, change bytes 36–43 to `ff` for null or `00` for present zero.
Test the same three cases on template 15 (FinishedSending) at bare offsets
24–31 for its optional last sequence. These changes leave root lengths
unchanged.

The eight variable fields in the mapped catalog use a little-endian
uint16 length. Include zero-length data with the two present zero
length octets, the five opaque credential octets above, and a 259-byte
payload prefixed by `03 01`. Truncate within a length prefix and within
its declared data to exercise malformed input. Tag each wire enum as
raw `0x7e` in a separate vector and verify the raw mapping preserves it
and typed conversion reports it as unrepresentable.
