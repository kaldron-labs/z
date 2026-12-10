# SBE and FIXP fixtures

## Independent Aeron codec exchange

Configure the Z FIX interoperability module and set `Z_AERON_SBE_JAR`
to a local copy of the `sbe-all-1.42.1.jar` recorded in
[`peers.lock`](peers.lock). Install Java 17 or newer with `javac`.
Build and run the codec fixture in the configured build directory.

```sh
cmake --build build/clang-debug --target zfix-sbe-aeron-codec
ctest --test-dir build/clang-debug -R '^zfix-sbe-aeron-codec$' --output-on-failure
```

The test reports a skip when Java or the JAR is absent. A JAR whose
hash differs from the pin fails configuration. Java generation and
compilation occur in the fixture's build directory. The native
codec executable uses only its C++ mappings.

The plain quote fixture checks fixed-width scalars, variable text in
a repeating group, and an empty note. The companion book fixture
checks nested market and order groups, a sibling group, empty data
and groups, and a 259-byte opaque field. Each peer encodes both
fixtures, and the other peer validates all typed fields, including
the opaque bytes. The runner also compares both encodings byte for
byte. It repeats the checks with big-endian XML generated inside
the fixture build directory.

The eight directional checks passed with Aeron SBE 1.42.1 and OpenJDK
27.0.1.1. These are the SHA-256 digests of the matching wire images.

| Fixture | Bytes | Little-endian | Big-endian |
| --- | ---: | --- | --- |
| Quote | 64 | `7462dcd62b8c2a581936a50a72358777734d42795ae800428605775688944e24` | `abbd47bb4f66434d2fe34d85ccb60145bddb38f8f7940b4bb5cabaeba154c6c0` |
| Book | 327 | `cc1db95860e0f6e50e87ff65ffe014a33093ed70236badf29f76e6fa440f7b59` | `d248f60fcfaf45a6578f282d332d147498fa96cd2e79adf7e5fc78f767abf4ec` |

## FIXP control golden data

[`fixp-controls.tsv`](fixp-controls.tsv) lists a case name, an expectation,
and the bare SBE octets as hexadecimal. The checked-in data can be used
offline. To regenerate it, pass the published FIXP v1.0 XML to the
[generator](make_fixp_vectors.py). It verifies the hash in
[`peers.lock`](peers.lock) and packs fields directly from the XML using
Python's standard library. The generator does not load Z or peer bindings.

```sh
python3 zfix/interop/sbe/make_fixp_vectors.py /path/to/SBEschemaForFIXP.xml \
  > /tmp/fixp-controls.tsv
cmp zfix/interop/sbe/fixp-controls.tsv /tmp/fixp-controls.tsv
```

All offsets are relative to the beginning of the bare SBE message. For
standard SOFH, prepend the four-byte big-endian size including the
six-byte prefix and the big-endian encoding `eb50`. Examples and
qualification results are in the [phase record](../../../arc/zfix/010_sbe/peer_qualification.md).

### Codec cases

- `valid` covers templates 1–18, a nonzero UUID in standard octet order,
  five opaque credential bytes, empty variable fields, and a 259-byte
  credential value with prefix `03 01`. Optional sequence values are
  present in the baseline rows, null with eight `ff` bytes in the null
  rows, and present as zero in the zero rows. The offsets are 36 for
  templates 5 and 6 and 24 for template 15.
- `raw-enum` puts `7e` in each enum field role. Raw decoding and encoding
  preserve it. Typed conversion reports an unrepresentable enum value.
- `unsupported-template` supplies both a complete template 19 message
  outside the supported catalog and an unassigned template ID 255.
- `malformed` covers a truncated header, truncated fixed block, fixed
  block dimension below the known layout, truncated variable length,
  truncated payload, and a null variable length. Complete validation
  or materialization should reject each input.

### State scenarios

The `state` rows are frames for a separate, controlled-clock session
test. The fixture UUID is shared except in `session.foreign-reestablish`.
The prefixes below refer to case names without their leading `session.`.
An application frame uses test schema 99, template 1, version 0, and a
single little-endian uint64 marker. The marker identifies the bytes in
assertions. The running FIXP direction supplies the implicit sequence.

| Scenario | Inputs and expected behavior |
| --- | --- |
| Initiator establishment | Emit `negotiate`, deliver `negotiation-response`, emit `establish`, then deliver `establishment-ack`. Establish only after matching the response timestamp and UUID. |
| Acceptor establishment | Deliver `negotiate` and `establish`; compare the outbound response and acknowledgment to the corresponding rows. The credential hook accepts the opaque bytes. A successful session binds the Idempotent client and Recoverable server directions. |
| Rejection | Replace accepting responses with `negotiation-reject` or `establishment-reject`. For the acceptor case, deny credentials and compare the equivalent outbound code and correlation. No business delivery occurs. |
| Before admission and keepalive timeout | Deliver `application-71` before establishment and verify no application hook fires. In a separate established run, advance the clock past the armed keepalive deadline without delivering a peer frame. Retire that binding and ignore its late callbacks. `heartbeat` and `unsequenced-heartbeat` are available for the relevant negotiated directions. |
| Reconnect and stale response | Retain an eligible logical session after transport loss. On the new binding send `reestablish`. An old `establishment-ack` has the first request's timestamp and must not establish the successor. Apply `reestablishment-ack` on the new binding and reconcile the reported next sequence, 73. On the acceptor, reject `foreign-reestablish` when the selected logical link owns a different UUID. |
| Finalized identity | Exchange `finished-sending` and `finished-receiving` in each direction after delivery drains, then exercise transport termination. Attempt `reestablish` for the retired ID. The `finalized-reject` row represents the rejection and correlates with the new request. |
| Recoverable gap | With next expected report 71, expose live 73 with `heartbeat` and `application-73`. Match `start-replay`, return `replay-71` and `application-71`, then match `request-remainder` and return `replay-72` and `application-72`. Hold 73 while application admission for 72 pauses. Deliver 71–73 exactly once in order and repeat with the endpoint roles reversed. A separate run substitutes `replay-unavailable` for the first batch. |
| Idempotent gap and sequenced session-schema messages | With 20 expected, send `sequence-21` and `application-21`. Expect one `not-applied-20` notification and one delivery of 21, including after a duplicate. Run a separate case with `applied-21` or `not-applied-20` on its established sequenced direction and check the next application frame has advanced by one. |

State cases supply valid wire frames with deterministic values. Transport
loss, deadlines, credential decisions, admission pauses and application
observations are events the test harness must drive. Rejection reason
strings are fixture data; the cases for a denied credential or finalized
identity can assert a reason chosen by that harness.

## Independent FIXP sessions

Build `fixpecho` from the clean `FIX2_COMMIT` checkout in
[`peers.lock`](peers.lock), with Go VCS metadata enabled.

```sh
(cd /path/to/fix2 && go build -buildvcs=true -o /tmp/fixpecho ./contribs/fixpecho)
Z_FIXP_FIX2_PEER=/tmp/fixpecho ./zconfig.sh --non-interactive --components fix \
  --interop-modules zfix --build-dir ../z-fix-interop
cmake --build ../z-fix-interop --target zfix-sbe-fix2-session
ctest --test-dir ../z-fix-interop -R '^zfix-sbe-fix2-session$' \
  --no-tests=error --output-on-failure
```

Run the driver directly to print the full wire transcript.

```sh
python3 zfix/interop/sbe/session_peer.py ../z-fix-interop/bin/zfix-sbe-session /tmp/fixpecho
```

The driver runs the native client against `fixpecho server` and the native
server against `fixpecho client`. Both use standard six-byte SOFH with encoding
`eb50`, FIXP schema 2748, and a 16-byte application block in schema 100,
template 1. The client negotiates Idempotent and the server Recoverable.
The driver checks the establishment and finish exchanges, the native sequence
range 1–3, and byte equality of the original probes and echoes.

In each recovery case, the loopback relay withholds the first copy of echoes 2
and 3 without rewriting any frame. The receiving engine detects the gap and
requests the records. The driver checks the correlated request and replay
range 2–3 and compares each replayed frame with the withheld bytes. The native
server begins finishing as soon as it queues the original echoes, so the
independent client also exercises replay after receiving FinishedSending.
Select a single case with `--role client|server` and `--mode live|recovery`.

### Silverflash qualification fixture

`Peer.java` exercises the Idempotent profile of the pinned Silverflash
revision. Compile it with JDK 8 and the upstream
`silverflash-core/target/classes` and Maven dependency classpath.
Launch `Peer server PORT` and `Peer client PORT` on loopback. The server
reads stdin after sending its report. Close stdin or send a newline
after the client has printed `RESULT ok`.

The two Silverflash fixture roles exchanged one marker each with
schema 100, template 1 and exclusive SOFH length. The earlier
qualification records the Recoverable acceptor failure. The managed
recovery gate uses fix2. [Peer qualification](../../../arc/zfix/010_sbe/peer_qualification.md)
