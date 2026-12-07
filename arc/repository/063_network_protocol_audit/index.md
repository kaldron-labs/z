# Network protocol audit

The audit covers `zpkt`, `zutcp`, `ztcp`, `ztls`, `zquic`, `zhttp`,
`zws`, `zrest`, `zjrpc`, `zmcp`, and `zfix`. It uses module-level
`scripts/zverify` runs and the [audit repair procedure](../../../skills/audit/SKILL.md).

## Verification setup

The Linux analysis uses the Clang 21.1.8 Debug commands from
`build/clang-network-audit/compile_commands.json`. Derived command databases
retain the target flags and resolve the audited modules' headers to live
source. The framework include directory is reached through an external
alias so the verifier can project the audited source without retaining the
entire framework AST. Sources with multiple target configurations are
checked with separate command entries.

Large ASTs that exceeded the default worker heap are checked with larger
heaps and a single worker per retry. For the REST-only overlay, Clang's
resolved dependency sets and normalized preprocessor output matched the
combined HTTP, WebSocket, and REST header view for both REST examples.
The REST examples' full semantic replays used a temporary Clang 21.1.8
emitter that represented repeated type subtrees by reference. It keyed
references by their source-location cursor and restored that cursor during
replay. Stock and replayed ASTs matched on synthetic cases and a real
HTTP translation unit. The verifier evaluated the original projected
tree shape and used its ordinary checks and cache format.

The Markdown pass checks current module documentation and incoming links
that the module scan selects. Historical archive records outside those
links are beyond this audit's scope.

## Findings and repairs

- JSON-RPC and FIX put output operator constraints in non-type template
  parameters. An explicit type argument could previously bypass the
  constraint. The check preserves ordinary character, numeric, and text
  output.
- JSON-RPC batch dispatch allocates one pooled intrusive work node per
  admitted member. Admission limits the number of outstanding nodes, and
  the dispatch limit bounds a scheduler turn. A member can complete
  independently of its siblings, so its node must have independent storage.
- MCP places public model and test fields ahead of methods while preserving
  the relative order of the fields.
- The REST fixture now owns raw response bytes for its owning descriptor.
  The borrowed descriptor still tests the parser's retained input storage.
- The REST client example prepares browser arguments and the child CA
  environment before calling `posix_spawnp`. It bounds interval conversion
  to `timespec` and preserves a failed request wave across interval pacing.
  The server example checks absolute expiry arithmetic before issuing tokens
  and shares the checked expiry across the token and stored state.
- The HTTP and WebSocket benchmarks now stop running endpoints before
  releasing their initialized state, including after partial startup.
- The verifier now uses the lambda call operator's return type when
  checking returns of borrowed locals. Clang also emits a copy of the body
  under the lambda expression. The regression checks both valid value
  returns and dangling reference returns in ordinary and generic lambdas.
- Module selection and filename checks include the 51 C++ files in the
  five Zpkt backend directories. A regression checks module selection,
  explicit file selection, library filename rules, and standalone
  resolution of a backend header.
- The AST cache writer compresses large serialized trees in bounded gzip
  members. The QPACK replay exposed the synchronous Node zlib binding's
  32-bit input length. The regression exercises a multi-member cache with
  the verifier's normal AST reader.
- Current module documentation links to the CMake manifests, archive records,
  and retained benchmark data.

## Completed checks

- The `zverify` package suite passed all 67 tests.
- Source-level checks found zero violations across the 646 selected C++ files.
- The official documentation scan passed across 81 selected files, including
  incoming links into the audited modules.
- The FIX library source pass checked 46 selected files with zero proven
  findings, analysis errors, or gaps. Its review notes concern dependent
  synchronous visitors, compile-time dispatch, and teardown visitors.
- The final FIX replay covered 146 compiler-valid files with zero proven
  findings, errors, or gaps. It used 84 recorded contexts and one standalone
  fixture header. The complete 147-file module invocation selected
  `ZfixSendSchemaTest.cc`, whose expected compiler rejection is verified by
  CTest. FIX's additional container review notes concern shared message or
  buffer objects whose application queues need independent links.
- Focused Clang checks passed for the repaired JSON-RPC and FIX output
  operators. The same check rejected the pre-repair explicit template
  argument bypass.
- CTest passed the three selected FIX schema cases, including the fixture
  whose expected result is a compiler rejection of a foreign message type.
- A fresh `ZfixCodecTest` build against the existing Linux libraries passed all
  30 TAP subtests, including under Valgrind Memcheck.
- Fresh Linux builds of `ZjrpcDispatchTest` and `ZmcpJSONTest` passed all
  17 TAP subtests. `ZjrpcWireTest` and `ZmcpPeerTest` passed another
  25 TAP subtests.
- Both Linux and MinGW-target Ztcp module audits passed with zero proven
  findings, errors, or gaps across six translation units each. The three
  native Ztcp unit binaries also passed, including under Memcheck.
- The full TLS audit passed across 96 selected files and all 56 recorded
  translation units, including the Windows vault implementation. It
  reported zero proven findings, invocation errors, or gaps.
- The full QUIC audit passed across 71 selected files, 40 recorded
  translation units, and one recorded interop header. Fresh compilation
  of a stale codec test AST cleared the final diagnostic. The TLS and
  QUIC reports retain callback-lifetime review notes for unresolved binding.
- The full Zpkt audit passed across 103 selected files and 56 recorded
  translation units. This includes the 51 backend C++ files.
- The full Zutcp audit passed across 90 selected files, 53 recorded
  translation units, and one standalone test header, with no proven
  findings, errors, or gaps. The TLS application and DPDK benchmark
  configurations also passed.
- The full JSON-RPC audit passed across 28 selected files and 10 recorded
  translation units. It reported zero proven findings, errors, or gaps.
- The full MCP audit passed across 25 selected files and 11 recorded
  translation units. It reported zero proven findings, errors, or gaps.
- The WebSocket module scan covered 26 selected files and ten recorded
  translation units with zero proven findings or gaps. Fresh checks also
  passed for its H2 and H3 test configurations.
- The six FIX integration translation units passed in the recorded native
  TLS, AF_XDP, and AF_XDP with TLS configurations, with no proven findings
  or gaps.
- Focused native TLS and QUIC binaries passed 211 TAP subtests.
- Four focused Zpkt and Zutcp tests passed with AddressSanitizer and leak
  detection enabled. The XDP test configuration passed its verifier check
  with seven private headers included.
- CTest passed the rebuilt `ZhttpQPackDynamicTest`,
  `ZhttpTransportContractTest`, `ZwsProtocolTest`, `ZwsSourceBoundaryTest`,
  `ZrestTest`, and `zrestendpoint`. Memcheck passed the QPACK, WebSocket
  protocol, and REST unit tests.
- The rebuilt HTTP boundary and H3 push tests passed all seven native TAP
  cases. Fresh recorded ASTs for both tests passed with no proven findings,
  errors, or gaps.
- Fresh recorded checks cleared the HTTP findings in the H1 and H2 hubs,
  stream lifecycle paths, and example fallback handlers. The single-worker
  HPACK replay also passed.
- The HTTP module scan selected 106 files and 62 recorded translation
  units. The final QPACK replay wrote and read the full multi-member AST
  cache. Fresh recorded checks cleared every proven finding, analysis error,
  and coverage gap from the module scan.
- A fresh REST check cleared the completion-access findings in the unit and
  endpoint fixtures. Both standalone REST examples passed Clang syntax checks
  with their recorded arguments.
- The REST module scan selected 21 files and seven recorded translation
  units. The two repaired examples passed fresh full semantic checks with
  no proven findings, errors, or coverage gaps. An unmodified `zverify`
  replay read both freshly generated AST caches and reported the same result.
- The repaired REST examples passed the native interoperability matrix.
  Focused checks passed for child environment inheritance, interval and
  signed expiry boundaries, and failure propagation between paced waves.
- Native benchmark smoke runs passed for the HTTP profiles and for WebSocket
  over cleartext and TLS.
- The rebuilt `ZfixManagedTest` and `ZfixWireTest` passed all 48 TAP subtests.
- MinGW-target Clang checked the JSON-RPC stdio provider and fixture, MCP
  stdio fixture, and FIX workload source. The MCP rerun reports zero proven
  findings and zero analysis gaps. Its review notes include synchronous
  codec visitors and posted test callbacks whose references remain valid
  through the completion semaphore and scheduler stop.
