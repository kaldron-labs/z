# Python and Node.js migration

The [inventory](inventory.md) records repository-owned Python and Node.js files
and embedded code. The [migration plan](plan.md) sequences work on existing
code and on-demand acquisition for programs synced to third-party
interoperability frameworks.

## Implementation progress

- The original Node.js tooling now uses extensionless filenames. The
  verifier package, both workers, setup entry points, generated launchers,
  CI commands and documentation use the new names. The zprove installer
  prefers the pinned pnpm installation and retains the locked npm fallback.
- Linux verification passed all 74 verifier tests. Node.js 22.12.0 passed
  the 16 AST, CLI and staged installer tests. Locked zprove installation,
  discovery and offline reuse passed with pnpm 10, pnpm 12 and npm 12.
  Native Windows launcher and build-selection results appear below.
- The clean and package dispatchers, GNU Global hook, release manifest,
  audit workflow and image-export metadata now use Node.js. The Linux
  cleanup output and GNU Global file list matched the original helpers.
  The manifest matched byte-for-byte with the new pnpm lock and correct
  checksums. The Make packaging entry passed a staged fixture with stubbed
  host tools. Native distribution package verification remains pending.
- The [Node.js guide](../../../docs/node.md) now defines the Kaldron-style
  two-space JavaScript format, ESLint checks, and Vitest suites. The existing
  Node.js sources pass lint. Vitest passed 74 tests on Linux and skipped the
  native Windows case. Nine focused Vitest tests passed on Node.js 22.12.
- The source archive writer matched the Python archive's 3,395 file payloads,
  permissions, and timestamps. Repeat output was byte-identical. The Node.js
  verifier built the archived Zu SDK, passed its 42-unit suite, and tested
  relocated CMake and pkg-config consumers.
- The Node.js TOML converter matched the three peer configuration fixtures
  byte-for-byte, preserved 64-bit integers and nanosecond date-times, and
  rejected invalid dates. Zv's interoperability test and the synthetic QIR
  suite passed.
- The staged PostgreSQL extension regressions and all three ZdbPQ integration
  tests passed with the Node.js JUnit check.
- The Debian installer verifier passed PTY fixtures for all four prompt
  paths, failure status, and timeout. The Docker onboarding check reached
  the approved install and then failed building DPDK because the image lacked
  `infiniband/mlx5dv.h`.
- Zi's [Node.js residue helper](../../../zi/itest/residue/node-residue)
  preserves cross-process cleanup and failed-run retention. The Linux shell,
  Node.js, and Go CTests passed. The Windows lock implementation still needs
  native execution.
- The Zum ring-GC fixture and OpenSSL JWT fixture passed their CTest runs.
  The shared [Node.js identity provider](../../../zum/itest/zumidp) passed its
  TLS, signing, PKCE, and proxy checks.
- The local QUIC report, runner registration, result validation, and dry-run
  matrix assertions use Node.js. The synthetic lifecycle test passed and
  the report matched its baseline with the generation timestamp excluded.
- The [Go and .NET gRPC launchers](../../../zgrpc/interop/README.md) use
  their shared Node.js driver. Both Go transports passed CTest and Valgrind
  in both directions. The .NET peer built with its locked dependencies.
  The .NET client reproduced the Python baseline's HTTP/3 ALPN failure
  against both its own peer and the native server. The native client passed
  against the .NET server. Simulated peers confirmed TAP parity, propagation
  of native exit status, and cleanup of both children on interruption.
- Linux Vitest passed 84 tests on Node.js 22.12 and 26 and skipped one
  Windows-only case on each runtime.
- The FIX native pair driver, matrix, fault relay, SDK dependency probe, and
  [benchmark reducer](../../../zfix/bench/summarize-results) use Node.js.
  CTest passed the 18 native TCP/TLS cases, 76 canonical interoperability
  cases, 104 directional fault cases, and the dependency, lifecycle, and
  probe checks. The reducer matched the Python benchmark table data and JSON
  on fresh measurements, preserved full-width timing budgets, and reproduced
  the saved single-session benchmark's JSON.
- The [flat ESLint configuration](../../../tools/zverify/dev/eslint-config)
  adopts the Kaldron factory simulator's recommended Node rules and overrides.
  Repository lint and 84 Vitest tests passed on Node.js 22.12 and 26. The
  Windows-only case was skipped on both Linux runs.
- The FIX identity and TLS, duplicate attachment, checkpoint lifecycle, and
  liveness probe drivers now run in Node.js. CTest passed all four suites
  with 40, 4, 24, and 6 cases respectively. The security fixture uses a
  dedicated signing CA to distinguish it from the localhost server under
  OpenSSL 4. The duplicate fixture records the stopped state of every
  initiator thread and the retained established socket.
- The [direct TCP/FIX analyzer](../../../zutcp/bench/analyze-wire) and
  [managed FIX wire checker](../../../zfix/bench/check-wire) share an
  extensionless Node.js pcap decoder. Both matched baseline reports on
  private veth captures over IPv4 and IPv6 with kernel TCP and AF_PACKET.
  The direct analyzer also matched the IPv4 native AF_XDP bridge capture.
  The live AF_PACKET capture gate passed with the same decoder. ESLint
  passed, and Vitest passed 91 tests with one Windows-only case skipped on
  Node.js 22.12 and 26.
- The [TCP recovery fixture](../../../zutcp/bench/bench-recovery) now
  checks evidence in Node.js. The Linux native helper provides AF_PACKET
  access inside the private fixture namespace. Live loss and reorder runs
  passed over IPv4 and IPv6. Checking all four retained baseline captures
  produced identical reports after accounting for the new artifact paths.
- Native Windows verification over SSH passed the foundation build and all
  42 Zu unit tests. The zprove installer passed locked installation and
  offline reuse. The TOML, TCP recovery evidence, managed FIX capture, and
  Zi residue wrappers passed with native paths. The verifier's locked npm
  and pnpm launcher tests and Windows build-selection tests passed.
  ESLint passed and Vitest passed 92 tests with two platform-specific skips.
  On Linux, ESLint passed and Vitest passed 94 tests with one Windows-only
  skip on Node.js 22.12 and 26.
  The installed Windows verifier ran from outside the checkout. The full Zm
  smoke test selected 148 files and reported Clang gaps without a compilation
  database. Using the native foundation compilation database, the same
  launcher verified `zm/src/ZmHeap.cc` with status zero.
- The private TCP pair fixture uses Node.js for
  [capture validation](../../../zutcp/itest/capture-evidence) and
  [Fast Open evidence](../../../zutcp/itest/zutcptfo). All 16 live cases
  passed across IPv4 and IPv6, and the same 16 retained captures matched
  the Python reports. Both Windows wrappers reproduced the response-loss
  reports byte-for-byte. The full `zutcppairtest` CTest and its staged-file
  setup also passed on Linux.
- The [FlatBuffers allocation tracer](../../../zfb/interop/trace-growth) now
  uses GDB/MI. On the same GCC x86-64 release binary, five row, wide and
  vector workloads matched the Python counters for pool requests, variable
  requests, extensions and copy bytes. The comparison used a temporary
  Python baseline with the current debug type and allocator entry points.
  The Node.js 22.12 vector report matched Node.js 26. The PowerShell wrapper
  returned the expected Linux ABI requirement on the native Windows host.
- The Python FIX load benchmark passed a fresh baseline of 48 cases across
  four peer pairings, six profiles and TCP and TLS. Each case used two
  sessions, 30 measured orders and five warmup orders per session, with
  framework allocator evidence enabled. The
  [Node.js driver](../../../zfix/bench/load) passed the same 48 cases and
  reproduced the retained Python case report byte-for-byte. The Python
  driver and pair helper were removed. The native `zfixwait4` collector
  measured each peer and relay, including a forced-stop case. Heap and audit
  diagnostic reruns, two real remote-mode TLS cases, and 16 private veth
  cases across kernel TCP and Zutcp/AF_XDP passed. The QuickFIX process and
  lifecycle CTests also passed. ESLint passed on both hosts. Vitest passed
  95 tests on Linux and 93 on Windows, with platform-specific skips. The
  native Windows load wrapper returned the benchmark's POSIX requirement.
- The QUIC Interop Runner is acquired on demand at revision
  `6eefc1cd8ee7bf00a31ea902ffbfd420a6b83c2a` with
  [qir-acquire](../../../scripts/qir-acquire). A cold cache and offline
  reuse passed, and the pinned runner started directly on Python 3.14.
  The checked-in Python adapter and generated customization were removed.
  [qir-probes](../../../scripts/qir-probes) checks retained captures and
  preserves the upstream JSON when a result changes. The existing runner
  lifecycle and result fixtures passed. Native Windows verified offline
  materialization through the PowerShell wrapper and all four probe tests.
  With the freshly built endpoint, both ngtcp2 handshake directions passed.
  The Z server's preferred-address case passed after the capture check
  confirmed probe ordering, the matching response and a client CID change.
  The original upstream failure and exit status were retained. In the
  reverse direction, the capture showed non-probing output before the
  challenge, so the migration case remained failed.
- The [shared Zum fixture](../../../zum/itest/zum-fixture) now supports
  WebAuthn bootstrap, OAuth, CLI callbacks and daemon lifecycle in Node.js.
  The staged failover, Vault, telemetry cluster and daemon telemetry
  suites passed. The full HTTP, native ping discovery, federation and SSF
  fixtures passed with the native HTTP allocators registered before their
  multiplexers start. The standalone Python rekey fixture and the Python
  support it used remained in the first migration commit. The follow-up
  runs the [standalone rekey fixture](../../../zum/itest/zumdrekey) and the
  HTTP fixture's rekey scenario with [Node.js crypto](../../../zum/itest/zum-rekey).
  Both exercise recovery after partial rotation, idempotent retry, and backup
  restore. The standalone fixture also checks the persisted SSF callback
  credential under both keys. The Python fixture modules and their package
  installer have been removed. On Linux, both fixtures and their staging
  checks passed all four CTests.
- The [TCP kernel interoperability fixture](../../../zutcp/interop/zutcptcp)
  passed all 36 live Linux profiles and reproduced the 36 Python reports.
  The Windows wrapper replayed retained evidence from a path with spaces.
  The migrated native pair, Mx, AFP and UDP CTests passed on Linux, and the
  native fixture PowerShell wrappers passed argument and status checks.
- The [HTTP app socket probe](../../../zhttp/itest/http-app-probe) passed
  invalid-method and request pipeline checks in the staged native Linux
  application test. Its Windows wrapper passed both loopback probe modes.
- The [dashboard launcher](../../../scripts/zdash-local) reached
  `zdash signed in` with a fresh native stack under Xvfb. Interrupting the
  launcher returned 130 and removed its run directory. The Linux native
  direct telemetry, dashboard OAuth, hub agent, hub routing, hub cluster, and
  live dashboard suites passed. Windows SSH runs exercised the PowerShell wrappers for
  direct telemetry, the dashboard and the Zum fixtures.
- On Node.js 22.12.0, repository ESLint passed and Vitest passed 99 tests,
  with one platform-specific skip. All 125 Node.js entry points and modules
  parsed at that runtime floor. `make Z_BUILD_DIR=build/clang-asan test`
  passed 334 TAP tests in the configured Zm unit suite.
