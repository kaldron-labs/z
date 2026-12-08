# Python and Node.js inventory

The initial scan found 51 Python files with a `.py` suffix, five extensionless
Python entry points, and 29 Node.js files. The [migration plan](plan.md) records
the work on these programs and their callers. The worktree audit checked
tracked and unignored files with existing content, first-line interpreters,
ECMAScript imports and exports, and embedded commands. Source counts exclude
installed dependencies, generated files, submodule contents, and historical
archive material.

The migrated tree has 57 extensionless Node.js entry points and 68
extensionless modules, workers, tests, and runner inputs. Every entry point
has the `#!/usr/bin/env node` shebang, its Linux executable bit, and a
same-name PowerShell wrapper. No live `.js`, `.mjs`, or `.cjs` source or
extensionless Python entry point was found.

## Remaining Python

| Source | Current use |
| --- | --- |
| [Zum rekey TAP fixture](../../../zum/itest/zumdrekey.py), [HTTP support](../../../zum/itest/zumhttp.py), and [residue support](../../../zi/itest/zi_test_residue.py) | Rekey is explicitly deferred to the follow-up after the other migrations merge. Its CTest registration still stages and uses these Python modules. |
| [Python package provisioning](../../../scripts/setup-python-packages.py) | The remaining rekey fixture uses `cryptography`. Linux and Windows setup still select the Python environment and provision the package. Retire this helper and its plumbing once its caller migrates. |
| [Conan dependency recipe](../../../packaging/conan/dependency/conanfile.py), [SDK recipe](../../../packaging/conan/zof/conanfile.py), and [consumer recipe](../../../packaging/conan/zof/test_package/conanfile.py) | Conan loads these Z-authored modules through its Python recipe interface. Maintaining that packaging path under the Node.js standard requires a separate decision about the host integration. |

Python also remains a dependency of selected external tools. The
[dependency resolver](../../../cmake/ResolveBuild.cmake) keeps Python for the
rekey selection, the upstream runner, and the PostgreSQL extension
generator. The migrated TCP, FIX, dashboard, and telemetry paths use Node.js.

## Third-party interoperability

| Program or dependency | Acquisition |
| --- | --- |
| QUIC Interop Runner | [qir-acquire](../../../scripts/qir-acquire) downloads a pinned upstream revision on demand. [qir-run-local](../../../scripts/qir-run-local) runs the fetched Python entry. Local evidence checks, registration, and reporting use Node.js. The recorded upstream commands in QIR tests are fixture data. |
| QuickFIX | The [QuickFIX instructions](../../../zfix/interop/README.md) give the pinned fetch and offline build paths. Z-owned native interoperability drivers and evidence checks use Node.js. |
| Autobahn | The [Autobahn instructions](../../../zws/interop/autobahn/README.md) and [image lock](../../../zws/interop/autobahn/image.lock) select the externally acquired container. Z configuration and launchers remain in the repository. |
| gRPC Go and .NET, MCP Go | The [gRPC](../../../zgrpc/interop/README.md) and [MCP](../../../zmcp/interop/README.md) peers are Z-authored fixtures built against external libraries. Build steps fetch pinned dependencies and generate bindings as needed. The Python and Node.js migration covers the gRPC launchers. |
| PostgreSQL `pguint128` | [CMake](../../../zdb_pq/ext/CMakeLists.txt) invokes `generate.py` from the external [pinned submodule](../../../.gitmodules). The generator is outside the Z-owned source count. |

## Migrated programs and their callers

| Area | Programs and supporting code |
| --- | --- |
| Build, release and installation | [Script index](../../../scripts/README.md), [packaging](../../../packaging/README.md), [clean dispatcher](../../../scripts/clean-build), [packaging dispatcher](../../../scripts/make-pkg), [GNU Global hook](../../../scripts/gtags-hook), [release manifest](../../../packaging/release-manifest), [source archive](../../../packaging/source-archive), [archive verification](../../../packaging/verify-source-archive), [Debian installer verification](../../../packaging/debian/verify-installer), and [dashboard launcher](../../../scripts/zdash-local). |
| Node.js tooling | [Node.js guide](../../../docs/node.md), [zverify package](../../../tools/zverify/package.json), [verifier entry](../../../tools/zverify/cli), [installer](../../../tools/zverify/setup), [lint configuration](../../../tools/zverify/dev/eslint-config), [Vitest configuration](../../../tools/zverify/dev/vitest-config), [Windows build selection test](../../../packaging/tests/windows-build-selection), [zprove installer](../../../scripts/install-zprove), and [zprove lock](../../../packaging/dependencies/zprove/pnpm-lock.yaml). |
| Data and evidence | [TOML converter](../../../scripts/toml-to-json), [TOML interoperability test](../../../zv/interop/zvtomlinterop), [QIR data helper](../../../scripts/qir-data), [QIR preferred-address probes](../../../scripts/qir-probes), [QIR report](../../../scripts/qir-report), and [FlatBuffers allocation tracer](../../../zfb/interop/trace-growth). |
| FIX integration and benchmarks | [Interoperability drivers](../../../zfix/interop/README.md), [native I/O fixture](../../../zfix/itest/native-io-test), [shared pair helper](../../../zfix/util/pair-test), [load benchmark](../../../zfix/bench/load), [wire checker](../../../zfix/bench/check-wire), and [result reducer](../../../zfix/bench/summarize-results). |
| TCP integration and benchmarks | [Kernel interoperability](../../../zutcp/interop/zutcptcp), [shared pcap decoder](../../../zutcp/interop/pcap-tcp), [capture analyzer](../../../zutcp/bench/analyze-wire), [recovery benchmark](../../../zutcp/bench/bench-recovery), [recovery check](../../../zutcp/itest/test-recovery), [options check](../../../zutcp/itest/test-options), [private pair capture](../../../zutcp/itest/capture-evidence), [AF_PACKET evidence](../../../zutcp/itest/zutcp-afp-evidence), [UDP peers](../../../zutcp/itest/zutcp-udp-peers), and [Fast Open check](../../../zutcp/itest/zutcptfo). |
| HTTP and gRPC interoperability | [HTTP app socket probe](../../../zhttp/itest/http-app-probe), [Go peer runner](../../../zgrpc/interop/run-go), [.NET peer runner](../../../zgrpc/interop/run-dotnet), and [shared peer runner](../../../zgrpc/interop/peer-runner). |
| Process residue and telemetry | [Node.js residue module](../../../zi/itest/residue/node-residue), [residue fixture](../../../zi/itest/zi-node-residue-check), [direct telemetry](../../../ztc/itest/ztcdirecttest), [hub telemetry](../../../ztc/itest/ztchubtest), [live dashboard](../../../zdash/itest/zdashlivetest), and [dashboard OAuth](../../../zdash/itest/zdashoauthtest). |
| Identity and management | [Fixture descriptions](../../../zum/itest/README.md), [HTTP management test](../../../zum/itest/zumhttptest), [shared HTTP fixture](../../../zum/itest/zum-fixture), [identity provider](../../../zum/itest/zumidp), [JWT fixture](../../../zum/interop/jwt-fixture), [cluster](../../../zum/itest/zumcluster), [Vault](../../../zum/itest/zumdvault), [federation](../../../zum/itest/zumfederation), [SSF](../../../zum/itest/zumssf), [Zum telemetry](../../../zum/itest/zumdztctest), [telemetry cluster](../../../zum/itest/zumdztccluster), [ring GC](../../../zum/itest/zumdztcgctest), and [ping discovery](../../../zum/itest/zumpingdiscoverytest). |

The [audit workflow](../../../.github/workflows/zverify.yml),
[image export](../../../packaging/images/export), and
[PGXS verification](../../../packaging/verify-pgxs) use Node.js for their
embedded or delegated data processing. Transport shell launchers in
[zutcp](../../../zutcp/itest/README.md) call the same staged Node.js assertions
as CTest. The zverify installer stages its dependency package and creates
the platform-specific launcher.

Native PowerShell smoke checks over `ssh windows` loaded the federation,
SSF, and three Zum telemetry wrappers from a path with spaces. They emitted
TAP and propagated the expected status for unavailable fixture prerequisites.
Full native Windows execution of those fixtures requires their staged
executables and, for the SQLite-backed cases, the SQLite runtime inputs.
The [HTTP app probe](../../../zhttp/itest/http-app-probe.ps1) passed both
socket modes and propagated argument errors on the same host.

## Initial file inventory

The names below identify the files at the start of the migration, including
paths since removed or renamed.

### Python files and entry points

| Area | Original source |
| --- | --- |
| Conan packaging | `packaging/conan/dependency/conanfile.py`, `packaging/conan/zof/conanfile.py`, `packaging/conan/zof/test_package/conanfile.py` |
| Build, release and installation | `packaging/debian/verify-installer.py`, `packaging/release-manifest`, `packaging/source-archive`, `packaging/verify-source-archive`, `scripts/clean-build.py`, `scripts/gtags_hook.py`, `scripts/make-pkg.py`, `scripts/setup-python-packages.py`, `scripts/toml-to-json`, `scripts/zdash-local` |
| Dashboard and FlatBuffers | `zdash/itest/zdashlivetest.py`, `zdash/itest/zdashoauthtest.py`, `zfb/interop/trace-growth.py` |
| FIX benchmarks | `zfix/bench/check-wire.py`, `zfix/bench/load.py`, `zfix/bench/results.py` |
| FIX fixtures | `zfix/interop/dependency-test.py`, `zfix/interop/duplicate-test.py`, `zfix/interop/fault-proxy.py`, `zfix/interop/lifecycle-test.py`, `zfix/interop/matrix.py`, `zfix/interop/probe-test.py`, `zfix/interop/security-test.py`, `zfix/itest/native_io_test.py`, `zfix/util/pair-test.py` |
| gRPC and QUIC | `zgrpc/interop/run-dotnet.py`, `zgrpc/interop/run-go.py`, `zhttp/interop/qir-run.py` |
| Process residue and telemetry | `zi/itest/zi_test_residue.py`, `zi/itest/zi_test_residue_test.py`, `ztc/itest/ztcdirecttest.py`, `ztc/itest/ztchubtest.py` |
| Identity fixtures | `zum/interop/jwt-fixture.py`, `zum/itest/zumcluster.py`, `zum/itest/zumdrekey.py`, `zum/itest/zumdvault.py`, `zum/itest/zumdztccluster.py`, `zum/itest/zumdztcgctest.py`, `zum/itest/zumdztctest.py`, `zum/itest/zumfederation.py`, `zum/itest/zumhttp.py`, `zum/itest/zumidp.py`, `zum/itest/zumpingdiscoverytest.py`, `zum/itest/zumssf.py` |
| TCP benchmarks | `zutcp/bench/analyze-wire-selftest.py`, `zutcp/bench/analyze-wire.py`, `zutcp/bench/bench-recovery-selftest.py`, `zutcp/bench/bench-recovery.py` |
| TCP and TOML fixtures | `zutcp/interop/zutcptcp.py`, `zutcp/itest/zutcpoptions.py`, `zutcp/itest/zutcprecovery.py`, `zutcp/itest/zutcptfo.py`, `zv/interop/zvtomlinterop.py` |

### Node.js files

| Area | Original source |
| --- | --- |
| Build-selection test and installer | `packaging/tests/windows-build-selection.mjs`, `scripts/setup-zprove.mjs` |
| Verifier entry points and workers | `tools/zverify/cli.mjs`, `tools/zverify/setup.mjs`, `tools/zverify/ast-worker.mjs`, `tools/zverify/verify-worker.mjs` |
| Verifier modules | `tools/zverify/ast.mjs`, `tools/zverify/compilation.mjs`, `tools/zverify/context.mjs`, `tools/zverify/cpp.mjs`, `tools/zverify/directives.mjs`, `tools/zverify/discovery.mjs`, `tools/zverify/docs.mjs`, `tools/zverify/links.mjs`, `tools/zverify/markdown.mjs`, `tools/zverify/metadata.mjs`, `tools/zverify/organization.mjs`, `tools/zverify/report.mjs`, `tools/zverify/skills.mjs`, `tools/zverify/source.mjs` |
| Verifier tests and fixture | `tools/zverify/test/ast.test.mjs`, `tools/zverify/test/cli.test.mjs`, `tools/zverify/test/cpp.test.mjs`, `tools/zverify/test/docs.test.mjs`, `tools/zverify/test/fixture.mjs`, `tools/zverify/test/report.test.mjs`, `tools/zverify/test/setup.test.mjs`, `tools/zverify/test/skills.test.mjs`, `tools/zverify/test/source.test.mjs` |

### Embedded interpreter use

| Original host | Migration |
| --- | --- |
| `.github/workflows/zverify.yml`, `packaging/images/export`, `packaging/verify-pgxs` | Node.js handles the path, export, and JUnit data processing. |
| `scripts/qir-report`, `scripts/qir-run-local`, `zhttp/itest/qir-script-test.sh` | Local result and registration code uses Node.js. The external runner keeps its upstream Python interface. |
| `scripts/setup-deps`, `scripts/setup-windows-tools.ps1` | Node version and TOML checks use the Node.js toolchain. Python package setup remains for deferred rekey. |
| `zhttp/itest/zhttpapptest.cc` | The staged Node.js probe checks invalid-method handling and pipelined response order. |
| `zutcp/bench/private-veth.sh`, `zutcp/bench/run-compare.sh` | Host tools and Node.js supply timestamps, CPU affinity, and recovery evidence. |
| `zutcp/interop/zutcpkernelfixture.sh`, `zutcp/itest/zutcpafpfixture.sh`, `zutcp/itest/zutcppairfixture.sh`, `zutcp/itest/zutcpudpfixture.sh` | The fixture launchers use staged Node.js drivers and native helpers for capture, release timing, and socket operations. |
