# Codec and transport audit

The audit covers `zv`, `zfb`, `zpb`, `zgrpc`, and `zdbus`. Module-level
`zverify` runs include the repository-owned test, tool, example, and peer
sources. The audit follows the [repair procedure](../../../skills/audit/SKILL.md).

The Linux checks use recorded Clang Debug compile commands where available.
FlatBuffers fixture sources compiled into multiple targets need separate
database entries for each distinct command. Windows-target checks exercise
the MinGW branches of the portable fixtures. Zdbus is Linux-only.

The original `ZgrpcHTTPTest.cc` AST projected more than 3 GiB before
deserialization. The gRPC rerun used the same target flags with the authored
gRPC source headers visible inside the checkout and the build's framework
dependency headers outside it. This reduced the AST retained by the verifier
while still compiling the whole translation unit.

## Findings and repairs

- Zv uses the declared `ZiThreadP` metadata names in the configuration test.
  Its MinGW tests convert native paths before passing them to narrow output
  streams or comparing them with parsed UTF-8 text. Its TOML fixtures retain
  their input strings and use a shorter authored identifier where needed.
- Zfb and Zpb use named lambda captures and non-type template constraints.
  Zfb also enforces the object's read-only trait when a caller supplies an
  explicit template argument. Canonical reflection field names are preserved.
- Zgrpc ties call and builder constraints to the endpoint role and verifies
  that an explicit template argument cannot bypass the constraint. Its Go
  interoperability server still flushes the readiness line before signaling
  that startup has completed.
- Zdbus wraps its frame allocator declaration at the repository column limit.
- The verifier points default-argument allocations at the call that evaluates
  them and keeps the declaration as a related location. It treats a `do`
  statement with a literal false condition as a single execution and keeps
  the enclosing loop when one exists. The identifier-length rule checks the
  spelling of authored names, including macro arguments and macro bodies.
  Clang's token-pasted identifiers have no authored spelling to measure.

## Verifier results

Zv passed across 15 selected files with no proven findings or coverage gaps.
The Linux run used seven recorded translation units and four standalone
headers. The MinGW-target run checked all seven translation units. Linux
reported three callback review notes from the synchronous configuration
reader and enum traversal. The copied build header and the expanded enum
macros obscured the non-retention annotations.

The combined Zfb and Zpb audit selected 75 files. The broad run and
current-source rechecks of the two reflection headers and seven changed
translation units cover the final source with no proven findings or coverage
gaps. Recorded FlatBuffers wire and custom-reference targets and MinGW fixture
parses supplement the default Linux context. Remaining callback diagnostics
concern dependent bindings that the verifier cannot resolve, including
synchronous codec visitors and builder fills.

The gRPC module scan selected 39 files and used 20 recorded C++ translation
units. It covered all 14 module headers, including the HTTP fixture, without
analysis errors or coverage gaps. The final fixture recheck found no proven
findings after documenting the two per-case allocations for independent
receive state. The compiler include scan also reported 20 pre-existing
findings in Zhttp dependencies outside the five-module scope.

`scripts/zverify --module zdbus --compile-commands build/clang-debug --jobs 2`
checked 47 files with no proven findings, analysis errors, or coverage gaps.
The example and a header without a matching compile command used standalone
analysis. The recorded commands supplied the unit and fixture flags, including
the reference peer's libdbus headers. The 126 review diagnostics concern
callback borrows. The connection and client drain their queues and timers
before finalization. The test callbacks' storage lives through the scheduler
stop or the event-loop removal barrier.

## Runtime checks

The Clang Debug CTest run passed all 47 cases across the five modules,
including the canonical Protobuf peer and both gRPC Go peers. The installed
Abseil libraries use the Clang 17 template mangling, so the canonical peer
used `-fclang-abi-compat=17` on its C++ compile command in a build-local
Ninja manifest. A rebuild against the same libraries needs the same flag.
All 24 Clang AddressSanitizer and LeakSanitizer unit cases passed. Valgrind
Memcheck reported zero errors and zero definite, indirect, or possible leaks
in `ZvTOMLTest`, `ZfbTest`, `ZpbTest`, `ZgrpcCallTest`, and `ZdbusAdapterTest`.

All 64 `zverify` package tests passed, including the regression cases for
authored identifiers, default arguments, and one-shot `do` statements.
