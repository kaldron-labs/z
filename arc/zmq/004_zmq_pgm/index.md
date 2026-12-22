# OpenPGM integration

The [goal](goal.md) is to bring OpenPGM's packet storage and socket I/O
under Z's control. The [implementation plan](plan.md) sets out nine
stages and the checks required at each handoff. The
[Zi raw IP precursor](../../zi/036_raw_ip/plan.md) is required for
the stage 8 cutover of native PGM. The
[existing backend](../003_initial_pgm/index.md) provides the starting
point for measuring copies, allocation and interoperability.

The [adoption map](adoption.md) names the Z facilities and the OpenPGM
operations they replace. The [source survey](source-survey.md) records
file and symbol coverage for the full production import and the six Z
layers.

## Baseline and network

Baseline revision `82f6ad8ff96fe0cb16fd0ae1f00ca842f0fd028e` used
`build/mq`, Ninja, Ubuntu Clang 21.1.8, Debug, components `mq_pgm`, unit
selectors `mq;mq_pgm;i` and integration selector `mq_pgm`. The backend
and peer both linked OpenPGM 5.3.128 at
`cd3456a5c437bb542d9af2a37778ec7941dc05a5`, with the
[phase 003 patch](../../../zmq_pgm/ext/openpgm.patch) and
`-DDISABLE_REUSEPORT`.

```sh
ctest --test-dir build/mq -L '^(zi-unit|zmq-unit|zmq_pgm-unit)$' --no-tests=error --output-on-failure
```

All three unit suites passed. The UDP fixture passed in a private
Linux network, UTS and mount namespace. This was the invocation from
the checkout root, with the capture name set to `baseline` before
stage 1 and `stage1` at the stage 1 handoff.

```sh
capture=baseline
mkdir -p build/mq/pgm-stage-evidence
hosts=$(mktemp)
printf '127.0.0.1 localhost\n192.0.2.1 zmq-fixture\n' > "$hosts"
sudo -n unshare --mount --net --uts bash -e -c '
  hostname zmq-fixture
  mount --bind "$1" /etc/hosts
  ip link set lo up
  ip link add pgm0 type veth peer name pgm1
  ip addr add 192.0.2.1/24 dev pgm0
  ip link set pgm0 up
  ip link set pgm1 up
  ip route add 239.192.42.2/32 dev pgm0
  tcpdump --immediate-mode -U -i pgm0 -Z ubuntu -w "$2" "udp port 21201" 2>"$2.log" &
  capture=$!
  trap "kill -INT $capture; wait $capture" EXIT
  for i in {1..100}; do
    if rg -q "listening on" "$2.log"; then break; fi
    sleep .01
  done
  runuser -u ubuntu -- env ZMQ_NETWORK="192.0.2.1;239.192.42.2" \
    ctest --test-dir build/mq -L "^zmq_pgm-integration$" --no-tests=error --output-on-failure
' fixture "$hosts" "$PWD/build/mq/pgm-stage-evidence/$capture.pcap"
rm "$hosts"
```

The PGM destination port was 21200 and the UDP encapsulation port was
21201. The baseline capture had 187 datagrams and zero kernel drops.
Each direction carried one 2-byte ODATA without options and one
3,951-byte APDU with three `OPT_FRAGMENT` records at offsets 0, 1,428
and 2,856. The fixture confirmed the exact echo, one recovered
6-byte update and an interruption beyond the 32-packet window. The veth
capture contains NCF and RDATA for the peer's repair. The local unicast
NAK takes the loopback path.

| Path | Payload and storage | Socket owner |
| --- | --- | --- |
| Hub to peer, short | The Hub stream writes into registered application backing. `pgm_sendv` copies into an OpenPGM packet while checksumming. Local completion releases the Hub batch and the OpenPGM Tx window retains the packet until eviction or close. Peer receive copies the accepted packet out to its application array. | OpenPGM sends and receives using its own sockets. Zi watches the Hub side. |
| Peer to Hub, short | The peer's `pgm_send` copies into the canonical-format Tx packet. Hub receive reads the OpenPGM window's packet, copies into one registered Hub buffer and delivers that backing through framing. The packet retires with the OpenPGM Rx window, and the Hub buffer retires on final frame release. | OpenPGM owns both ends. |
| Fragmented, both directions | The Hub stages several references and OpenPGM copies each payload range into its fragment packet. The 18,000-byte case also assembles the Hub inputs into one staging buffer when the vector count exceeds OpenPGM's limit. The peer sends from contiguous application storage. Each receive path joins the OpenPGM fragments into a single application span. The second fragment's transient refusal reuses the saved packet and progress. | OpenPGM performs the sends, receives and retry. |
| Repaired, both paths | The sender's Tx window supplies the retained bytes and OpenPGM forms RDATA for the original sequence. Receive inserts the RDATA in its window and uses the same copy-out path as ODATA. The fixture exercises peer-to-Hub repair. Hub-to-peer repair shares the source and receiver routines and needs independent endpoints for a live check. | OpenPGM performs the unicast NAK and multicast NCF and RDATA. |

OpenPGM packet storage, receive placeholders, peer records, repair queues
and window allocations are unmeasured by Z. Hub allocations use its
registered application allocator and named queue and message heaps.

## Stage 1 · Publication fragmentation

Code and documentation diff against the baseline for `zmq` and
`zmq_pgm` is `4bee59d8d436e699ac082461c4fdd7a7577c3cf7` from
`git diff -- zmq zmq_pgm | git hash-object --stdin`.

```sh
cmake --build build/mq --parallel 8 --target zi-unit-tests zmq-unit-tests zmq_pgm-unit-tests zmq_pgm-integration-tests
ctest --test-dir build/mq -L '^(zi-unit|zmq-unit|zmq_pgm-unit)$' --no-tests=error --output-on-failure
scripts/zverify --json --change HEAD zmq zmq_pgm
git diff --check
tshark -r - -d udp.port==21201,pgm \
  -Y 'pgm.hdr.tsdulen >= 1447 || pgm.opts.fragment.total_length == 3951' \
  -T fields -e frame.number -e pgm.hdr.sport -e pgm.hdr.opts -e pgm.hdr.tsdulen \
  -e pgm.opts.fragment.fragment_offset -e pgm.opts.fragment.total_length \
  < build/mq/pgm-stage-evidence/stage1.pcap
prefix=$PWD/build/mq/pgm-stage-evidence/stage1-sdk
cmake --install build/mq --prefix "$prefix" --component development
printf '#include <zof/Zmq.hh>\nvoid configure(Zmq::HubCf &cf, const ZfCf::AnyNode *node) { cf.protocolCf = node; }\n' |
  /usr/bin/clang++ -std=gnu++23 -w -fsyntax-only -x c++ -I"$prefix/include" -
```

The incremental build, all three unit suites, the isolated UDP fixture
and the installed-header compile passed. The Hub tests exercised sticky
overflow, reservation and detached adoption, independent publication
limits, and repeated flush with no send or completion for rejected
publications. PGM unit coverage included invalid configuration, partial
startup and allocator registration. The fixture saw the same three
fragments in both directions with the setting omitted and explicitly
enabled. The observer counted no additional ODATA for the rejected
1,449-byte write. Capture frames 382–385 were the two originals and
their echoes at 1,447 and 1,448 bytes, all with option flags zero.
The capture had 385 datagrams and zero kernel drops.

The non-fragmenting path uses `pgm_send` for a single buffer. The Hub
rejects rollover synchronously without taking a queue slot. Admitted
packets still incur one OpenPGM Tx copy and one receive copy into Hub
storage, with the same window and callback retirement as baseline.
The fragmented and repair paths keep the baseline storage and I/O.

The initial checks exposed invalid empty field properties in the schema,
missing configuration delimiters in the fixtures and member alignment in
the injected protocol. The handoff uses valid Cf syntax, fixed-count TAP
assertions and the corrected declarations. The final audit reported only
pre-existing findings reached by walking Zi headers
(`ZiEventLoop.hh`, `ZiFile.hh`, `ZiIOBuf.hh`, `ZiMultiplex.hh`).
The external OpenPGM code and its staged build are the stage 2 inputs.

## Stage 2 · Private C++ transport and canonical peer

The build, source and test patch against the baseline is
`5c92f0fa715c03f9b5fb474534ac2f5cc5a4cea4` from
`git hash-object build/mq/pgm-stage-evidence/stage2.patch`. The adapter
and the 47 private translation units use the same Clang Debug
GNU C++23 module target. The production port carries the phase 003
patch. Its generated configuration selects the Linux features, and its
version and lookup table are checked-in inputs. The C peer uses the
unpatched pin with the pkg-config filename adjustment and an upstream
portable checksum path on x86. The peer's socket-sharing option is
adjusted only in the shared-port fixture.

```sh
cmake --build build/mq --parallel 8 --target zi-unit-tests zmq-unit-tests zmq_pgm-unit-tests zmq_pgm-integration-tests
ctest --test-dir build/mq -L '^(zi-unit|zmq-unit|zmq_pgm-unit)$' --no-tests=error --output-on-failure
for mode in udp native shared; do
  args=()
  if [[ $mode != udp ]]; then args+=("--$mode"); fi
  ZMQ_CAPTURE="$PWD/build/mq/pgm-stage-evidence/stage2-$mode-final.pcap" \
    zmq_pgm/itest/pgmnet.sh "${args[@]}" build/mq
done
scripts/zverify --json zmq zmq_pgm/src/ZmqPGM.cc zmq_pgm/src/ZmqPGM_.hh \
  zmq_pgm/src/ZmqPGMTx.cc zmq_pgm/itest/zmqpgmitest.cc zmq_pgm/test/ZmqPGMTest.cc zmq_pgm/src/openpgm
ninja -C build/mq -t commands ZmqPGM
readelf -d build/mq/zmq_pgm/src/libZmqPGM.so
readelf -d build/mq/bin/openpgmpeer
cmp zmq_pgm/src/openpgm/galois_tables.cc zmq_pgm/ext/openpgm/openpgm/pgm/galois_tables.c
git diff --check
```

The unit suites and all three network runs passed. The distinct-address
runs used `192.0.2.1` for the Hub and `192.0.2.2` for the peer on a
veth pair. The capture showed unicast NAKs in both directions and Hub
RDATA with the two recovered payload bytes. The peer returned those bytes
in its echo, while the existing peer-to-Hub loss and interruption checks
still passed. The UDP and native captures showed unfragmented originals
and echoes at 1,447/1,448 and 1,455/1,456 bytes respectively. The
fragmented runs retained the second-fragment retry, and the 1/3/2-byte
short vectors exercised an odd checksum offset and unaligned input.
The final captures contained 315 UDP, 314 native and 305 shared-port
datagrams with zero kernel drops. Five additional native runs passed.

The first canonical peer build reached an upstream SIMD alignment
failure on a fragmented echo. Disabling the SIMD selection macros for
the peer selected the upstream portable path while leaving the
canonical source at its pin. The initial two-Hub send-repair trial put
two receivers on the same local unicast port. The standalone Hub repair
case uses one local receiver and waits for a source-path announcement
after the peer joins. Early peer startup failure now closes both pipes
and reaps the child. The audit found only imported C-era issues scheduled
for stages 3–8 and the pre-existing Zi findings listed above. Its
remaining import findings cover layout, names, guard names and
declarations. The port still allocates the same transport storage and
performs the stage 1 copies and socket calls. Those private allocations
remain unmeasured by Z.

Production-only configure, build and install reused the Clang Debug
objects in `build/mq-alone`. The commands ran in private network and
mount namespaces with an empty directory bind-mounted over the peer
checkout.

```sh
./zconfig.sh --non-interactive --target linux --compiler clang --build debug \
  --build-dir "$PWD/build/mq-alone" --components mq_pgm --profile consumer
cmake --build build/mq-alone --parallel 12 --target ZmqPGM
cmake --install build/mq-alone --prefix "$PWD/build/mq/pgm-stage-evidence/stage2-sdk"
touch zmq_pgm/src/openpgm/version.cc
sudo -n unshare --net runuser -u ubuntu -- cmake --build build/mq-alone --parallel 8 --target ZmqPGM
```

The offline source timestamp change recompiled `version.cc` and relinked
the module. The installed module exports `ZmqProtocol`, loads with
`$ORIGIN` runtime paths and has no canonical `libpgm` dependency.
The SDK contains the backend module, COPYING, LICENSE and provenance.
The imported headers and the standalone peer are private to the build.

```sh
peer_build="$PWD/build/mq/pgm-stage-evidence/peer-only"
./zconfig.sh --non-interactive --target linux --compiler clang --build debug \
  --build-dir "$peer_build" --components mq_pgm --profile consumer --interop-modules mq_pgm
cmake --build "$peer_build" --target zmq_pgm-interop-tests
readelf -d "$peer_build/bin/openpgmpeer"
```

The separately selected interoperability target built only the C peer
and its pinned C library. Both peer builds have a `DT_NEEDED` for
`libpgm-5.3.so.0` and a runtime path to their own canonical build.

## Stage 3 · C++ packet, window and socket ownership

The [private port](../../../zmq_pgm/src/openpgm/) and its [adapter](../../../zmq_pgm/src/) now use member functions for packet views, receive and transmit windows, peer references and socket state. The socket destructor releases partially acquired descriptors and initialized notifications. The window constructors initialize the temporary slot storage. Packet, peer and ACK-link recovery use owner pointers. `PendingSend` keeps the interrupted fragment's buffer, position and flags together. Low-level OS adapters and operations on nullable lists remain free functions. The obsolete packet-parse and timer declaration headers were removed. The stage 3 patch against the baseline hashes to `89078de8211ec8803fd5f730986914a29e76151c`.

```sh
cmake --build build/mq --parallel 12 --target zi-unit-tests zmq-unit-tests zmq_pgm-unit-tests zmq_pgm-integration-tests
ctest --test-dir build/mq -V -L '^(zi-unit|zmq-unit|zmq_pgm-unit)$' --no-tests=error --output-on-failure
for mode in udp native shared; do
  args=()
  if [[ $mode != udp ]]; then args+=("--$mode"); fi
  ZMQ_CAPTURE="$PWD/build/mq/pgm-stage-evidence/stage3-$mode.pcap" \
    zmq_pgm/itest/pgmnet.sh "${args[@]}" build/mq
done
scripts/zverify --json zmq zmq_pgm/src zmq_pgm/test/ZmqPGMTest.cc zmq_pgm/itest/zmqpgmitest.cc
git diff --check
```

The Zi, Hub and PGM unit suites and all three fixture runs passed. The new partial socket-open test exhausted the descriptor budget after the first acquisition, checked that the descriptor was returned and retried startup. Startup failure, stop, second-fragment refusal and bidirectional repair retained their existing checks. Direct includes of the socket declaration replaced the transitive includes from the retired headers.

The [packet comparison](compare-wire.py) grouped ODATA by sending session and matched destination, sequence, trail, options and payload in order. It matched 210 originals each for UDP and native, and 208 for the shared-port case. It also matched the marked `L5` RDATA and checked receipt of the canonical peer's `repair` RDATA. The stage 3 captures validated the PGM checksum on 318 UDP, 316 native and 301 shared-port packets. Counts include control packets, whose retransmission timing can vary.

The audit reported the inherited Zi findings and the import's guard names, identifier names, formatting, constant macros and array policies. The tracked diff passed the whitespace check. The full import patch still carried upstream trailing whitespace, which the stage 4 moves remove.

## Stage 4 · Private file and symbol names

The [source map](../../../zmq_pgm/src/openpgm/README.md) lists the 47 translation units and the retained headers under their new names. The build generates `ZmqPGMConfig.hh` from the renamed template. Transport types, functions and enum names moved to `Zmq::PGMImpl`, with PGM packet-type names kept in `PacketType`. Module macros use the `ZmqPGM_` prefix. The adapter calls the private C++ types under their new names. The module's C factory retains `ZmqProtocol`. The stage 4 patch hashes to `7f15accbea565ed1740410bb72422b99fd35571a`.

```sh
cmake --build build/mq --parallel 12 --target zi-unit-tests zmq-unit-tests zmq_pgm-unit-tests zmq_pgm-integration-tests
ctest --test-dir build/mq -V -L '^(zi-unit|zmq-unit|zmq_pgm-unit)$' --no-tests=error --output-on-failure
for mode in udp native shared; do
  args=()
  if [[ $mode != udp ]]; then args+=("--$mode"); fi
  captures="$PWD/build/mq/pgm-stage-evidence"
  ZMQ_CAPTURE="$captures/stage4-$mode.pcap" zmq_pgm/itest/pgmnet.sh "${args[@]}" build/mq
  python3 arc/zmq/004_zmq_pgm/compare-wire.py "$captures/stage2-$mode-final.pcap" "$captures/stage4-$mode.pcap"
done
ninja -C build/mq -t commands ZmqPGM
ldd -r build/mq/zmq_pgm/src/libZmqPGM.so
readelf --dyn-syms -W build/mq/zmq_pgm/src/libZmqPGM.so
scripts/zverify --json zmq zmq_pgm/src zmq_pgm/test/ZmqPGMTest.cc zmq_pgm/itest/zmqpgmitest.cc
git diff --check
```

The compiler input list matched all 47 renamed sources. The retained paths were unique under case folding. The module exported the factory and the loader reported no unresolved symbols after the thread-state forward declaration moved into the transport namespace. The unit suites and all three fixture runs passed without TAP skips. The comparison matched 210 UDP, 210 native and 208 shared-port originals and the marked repairs. Checksums validated on 316 UDP, 316 native and 302 shared-port packets. The full source patch passed the whitespace check.

## Stage 5 · Zu wire views and utilities

The [packet declarations](../../../zmq_pgm/src/openpgm/include/pgm/ZmqPGMPacket.hh) use `ZuBigEndian` for network-order scalar fields. The checksum field stores the wire bytes returned by the existing checksum routine. A bounded option walk validates the extent of each data, SPM and NAK-list option before accessing it. `ZuIntrin` supplies population count, transmission group shifts and checked allocation arithmetic. The power-of-two constraint is checked before shifting. `ZuCmp` and `ZuHash` compare and index the full TSI. The cached peer lookup also verifies the full identifier. `ZuTokenizer` splits configuration entities and `Zu_nscan` reads the prefix and legacy log mask. Session text uses bounded `ZuArray` storage and typed formatting. Internal checks use `ZmAssert`, and validation paths keep explicit error returns. The active CRT formatting calls at the diagnostic boundary remain for the later Ze conversion.

The stage 5 patch hashes to `cfafc4ac9e4081e251af1e18860e55dcfa410dd8`. The layout probe compiled the packet and TSI headers from the stage 4 snapshot and the working port with Clang C++23. All 36 measured sizes and alignments matched. The first comparison found the alignment of the TSI had decreased after typing the port, so the port now declares the original alignment explicitly.

```sh
cmake --build build/mq --parallel 12 --target zi-unit-tests zmq-unit-tests zmq_pgm-unit-tests zmq_pgm-integration-tests
ctest --test-dir build/mq -V -L '^(zi-unit|zmq-unit|zmq_pgm-unit)$' --no-tests=error --output-on-failure
for mode in udp native shared; do
  args=()
  if [[ $mode != udp ]]; then args+=("--$mode"); fi
  captures="$PWD/build/mq/pgm-stage-evidence"
  ZMQ_CAPTURE="$captures/stage5-$mode.pcap" zmq_pgm/itest/pgmnet.sh "${args[@]}" build/mq
  python3 arc/zmq/004_zmq_pgm/compare-wire.py "$captures/stage4-$mode.pcap" "$captures/stage5-$mode.pcap"
done
scripts/zverify --json zmq zmq_pgm/src zmq_pgm/test/ZmqPGMTest.cc zmq_pgm/itest/zmqpgmitest.cc
git diff --check
```

The Zi, Hub and PGM unit suites and all three wire fixtures passed with no TAP skips. The data packet comparisons retained 210 UDP, 210 native and 208 shared-port originals and the marked repairs. Checksums validated on 314 UDP, 317 native and 304 shared-port packets. Remaining imported findings cover layout, names, numeric constants and array heap IDs. The full patch passed the whitespace check.

## Stage 6 · Zm ownership, queues and runtime

The peer index owns one intrusive node keyed by the full TSI. The order, pending-delivery and ACK lists are shadow memberships in that node. Peer expiry and shutdown clear the cache and unlink the shadows before dropping the index reference. The ACK membership now lives on the socket. Each original receive window belonged to one peer and could queue only that peer's ACK. The sweep still uses the original peer order. [ZmLHash](../../../zm/src/ZmLHash.hh) moves entries within its array. The port uses [ZmHash](../../../zm/src/ZmHash.hh) with `ZmNoLock` for stable intrusive nodes and retains the socket's existing lookup guard.

Receive repair and Tx retransmit queues use shadow `ZmList` links in the window-owned packet records. Queue frontiers and retry state order are preserved. Setup group and interface lists use typed Zm nodes. Named heaps cover peers, sockets, window storage, packets and setup nodes. The port uses framework reference counts, atomics, locks, scratch storage, monotonic time and owner-local randomness. The rate policy still uses the synchronous sends inherited by this stage. Provider acceptance and timer-driven retry move together in stage 8.

The stage 6 patch hashes to `72e5e6e8a7de2513f7fb35672b6305dd13a6351b`. The first window heap migration left the old release call in an inline wrapper. The unit lifecycle test caught the mismatched free. Window allocation and destruction now use the matching variable-size heap.

```sh
cmake --build build/mq --parallel 12 --target zi-unit-tests zmq-unit-tests zmq_pgm-unit-tests zmq_pgm-integration-tests
ctest --test-dir build/mq -V -L '^(zi-unit|zmq-unit|zmq_pgm-unit)$' --no-tests=error --output-on-failure
for mode in udp native shared; do
  args=()
  if [[ $mode != udp ]]; then args+=("--$mode"); fi
  captures="$PWD/build/mq/pgm-stage-evidence"
  ZMQ_CAPTURE="$captures/stage6-$mode.pcap" zmq_pgm/itest/pgmnet.sh "${args[@]}" build/mq
  python3 arc/zmq/004_zmq_pgm/compare-wire.py "$captures/stage5-$mode.pcap" "$captures/stage6-$mode.pcap"
done
ZMQ_MODULE="$PWD/build/mq/zmq_pgm/src/libZmqPGM.so" valgrind --quiet --error-exitcode=77 --leak-check=full --errors-for-leak-kinds=definite,indirect build/mq/bin/ZmqPGMTest
scripts/zverify --json zmq zmq_pgm/src zmq_pgm/test/ZmqPGMTest.cc zmq_pgm/itest/zmqpgmitest.cc
git diff --check
```

The unit suites and all three wire fixtures passed without TAP skips. The scratch test forced heap fallback and verified its retirement. The three fixture runs verified zero live allocations in the named peer, packet, socket and window heaps after close using allocation and free totals. Reusable heap capacity is independent of that count. The comparison matched 210 UDP, 210 native and 208 shared-port originals and the marked repairs, with 322, 315 and 303 validated checksums respectively. Valgrind exited successfully for the unit driver, including descriptor and readiness startup failures. The audit and final patch checks ran on the stage; remaining findings are in the imported code and inherited Zi headers.

## Stage 7 · Zt metadata and bounded windows

Named Zt enums preserve the packet and socket-option values used by the transport. Zt arrays own the setup groups, heartbeat schedule, FEC matrix and diagnostic histogram storage. The Tx and Rx windows retain PGM's eviction and repair policies and allocate slot arrays from named heaps. A slot is indexed by its distance from the window trail, so arbitrary window sizes retain their slot mapping as the 32-bit sequence crosses zero. Compile-time checks cover the wrap and gaps. The live fixture checks release of the named slot allocations and exercises a 17-packet window.

The Zi, Hub and PGM unit suites, both live transport modes, the shared-port fixture and the 17-packet fixture passed. The [packet comparison](compare-wire.py) matched 210 UDP, 210 native and 208 shared-port originals and the marked repairs against stage 6. It validated 316 UDP, 313 native and 302 shared-port checksums. The local captures and TAP logs are in `build/mq/pgm-stage-evidence/stage7*`.

## Stage 8 · Ze, Zf and Zi adoption

- **Ze**. The backend reports diagnostics through Zi logging with Ze severity.
  Removed the imported global logging handlers. Packet parsing produces a
  bounded status value without allocating a diagnostic on normal input.
- **Zf**. The Hub reads typed settings from [the backend schema](../../../zmq_pgm/src/ZmqPGM.cc).
  UDP encapsulation, native PGM, group, port, window, rate and fragmentation
  retain their configured meanings. The private network parser still resolves
  interface, node and group addresses during setup.
- **Zi**. The backend registers receive and transmit allocators on the selected
  workload multiplexer. Zi owns the UDP or raw IP endpoint, multicast
  membership, datagram delivery and send retirement. PGM protocol and
  repair timers use scheduler deadlines. Close cancels timers and drains
  provider callbacks. Native SPM, NCF and RDATA carry IPv4 Router Alert.
  The native payload limit reserves the Router Alert space needed to
  repair a maximum-size original. [RFC 3208, section 8](https://www.rfc-editor.org/rfc/rfc3208.html#section-8)

| Path | Ownership and copies |
| --- | --- |
| Received single packet | PGM retains the provider backing through the receive window. When the window can release the packet, the Hub advances the retained buffer to the message payload. The subscriber can retain that buffer after Hub close while the multiplexer lives. |
| Received fragmented APDU or FEC history | The Hub assembles the delivered spans into one application buffer. PGM keeps the input backing for window history as needed. |
| Published packet | PGM consumes Hub spans directly into one transmit buffer per original and checksums as it copies. The Tx window owns the packet while the provider independently holds a device lease or send reference. Pool exhaustion preserves the APDU offset and retries before consuming additional input. |
| Control | PGM builds packets in provider Tx backing. A source-path request sent to both multicast and unicast needs a separate buffer per destination, because Zi writes the link and IP headers into that buffer. |
| Repair | PGM writes the repair header into a separate provider buffer, copies the retained payload once and reuses the cached payload checksum. Completion retires the specific request still in the Tx window. |

Linux coverage included epoll IPv4 and IPv6 raw Zi, raw permission failure,
canonical UDP and IPv4 native PGM on epoll and Zutcp/AF_PACKET, the shared
UDP port and a 17-packet window. The AF_PACKET exchange verifies both
repair directions, one deliberate loss on the peer interface and retained
registered input backing. It also exhausts the transmit pool while a
fragmented publication is pending and verifies one completion and a complete
echo after releasing capacity. The epoll fixture verifies identical
original backing across a transient refusal and separate repair backing.
IOCP verification was excluded by request. The [Zi raw IP verification](../../zi/036_raw_ip/index.md)
records coverage on other packet backends.

## Stage 9 · Private transport boundary

The [production module](../../../zmq_pgm/src/openpgm/README.md) folds the
remaining OpenPGM state into the backend. Zi owns all packet I/O. The port
no longer builds its standalone option dispatch, polling, socket
configuration or notification API. The canonical C peer is built
independently for interoperability. The installed SDK exposes the
`ZmqProtocol` factory with the original attribution and license notices.

The implementation audit used the plan baseline and included `zmq` and
`zmq_pgm`. It fixed repair completion racing with Tx window eviction,
split rate retry state by owner, selected the configured send interface
independently of the receive membership and removed the private packet
fallback when the transmit pool is full. It also coalesced receive work
and removed obsolete socket options and startup probes. The C++ audit
repaired declaration layouts and wrapped the private port while
preserving packet field order and translated diagnostic text.

## Final verification

| Check | Result |
| --- | --- |
| Linux unit and live fixtures | Zi, Hub and PGM unit suites passed. Epoll passed UDP, native, shared-port and 17-packet runs. Zutcp/AF_PACKET passed three runs in each transport mode. The Zutcp IP and runtime tests passed. |
| Wire captures | Against stage 7, the UDP, shared-port and 17-packet fixtures matched 210, 208 and 210 originals and the marked repairs. They validated 315, 302 and 297 checksums. The epoll native capture validated 311 checksums. Epoll and AF_PACKET captures confirmed Router Alert on Hub SPM, NCF and RDATA, regular headers on ODATA and repair traffic in both directions. |
| Installed SDK | A fixture compiled against installed headers using the installed `Zmq` pkg-config file passed UDP and native exchanges with `LD_LIBRARY_PATH` unset. The module exported `ZmqProtocol`, resolved its dependencies without a canonical OpenPGM library and installed all three license and provenance files. |
| Valgrind | The PGM unit driver and native and UDP exchanges passed with no invalid accesses or definite or indirect leaks reported. |
| Implementation audit | The baseline change check and the full module scan reported zero C++ findings in `zmq` and `zmq_pgm`. The scanner reports grammar recovery on framework macros and conditional C++ syntax. Its 55 findings in reached Zi, Zutcp and Zpkt headers are outside the requested module audit. |

Local TAP, capture, SDK and audit evidence lives under
`build/mq/pgm-stage-evidence/handoff-*`.
