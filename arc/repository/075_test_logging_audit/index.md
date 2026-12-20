# Test logging audit

Check for the same behavior corrected in the [Zi unit tests](../../zi/032_unit_test_logging/index.md). Make and CTest set `Z_LOGDIR`, and test programs own placement and cleanup of their logs. Plain Make suites stream stderr through zprove. Suites that use CTest can emit the same stderr into the runner's capture while showing only a passing summary on the terminal. See [test logging rules](../../../docs/testing.md#logs-and-cleanup) and [Make suite dispatch](../../../scripts/cmake-make).

## Source findings before repair

The source inventory at `4a4c83ee` covered 501 tracked C++ translation units in other modules' `test`, `itest` and `interop` trees. It found 25 unit-test sources in 11 modules with an explicit `&2` file sink. Counts include helper functions or compile-time variants sharing a source file. Each entry below points to an example.

| Module | Sources | Example |
| --- | ---: | --- |
| `zdash` | 1 | [ZdashTest.cc](../../../zdash/test/ZdashTest.cc#L50) |
| `zdb` | 3 | [ZdbSagaTest.cc](../../../zdb/test/ZdbSagaTest.cc#L2721) |
| `zdf` | 3 | [ZdfStoreTest.cc](../../../zdf_db/test/ZdfDBStoreTest.cc#L102) |
| `zhttp` | 6 | [ZhttpH1HubTest.cc](../../../zhttp/test/ZhttpH1HubTest.cc#L17) |
| `zquic` | 1 | [ZquicAPITest.cc](../../../zquic/test/ZquicAPITest.cc#L2770) |
| `ztc` | 4 | [ZtcAgentTest.cc](../../../ztc/test/ZtcAgentTest.cc#L207) |
| `ztcp` | 2 | [ZtcpInitTest.cc](../../../ztcp/test/ZtcpInitTest.cc#L106) |
| `ztls` | 2 | [ZtlsPKTest.cc](../../../ztls/test/ZtlsPKTest.cc#L391) |
| `zum` | 1 | [ZumOIDCHTTPTest.cc](../../../zum/test/ZumOIDCHTTPTest.cc#L170) |
| `zutcp` | 1 | [ZutcpAPITest.cc](../../../zutcp/test/ZutcpAPITest.cc#L400) |
| `zws` | 1 | [ZwsH1HubTest.cc](../../../zws/test/ZwsH1HubTest.cc#L653) |

- Raw stderr also bypasses the logger. `ZutcpAPITest` and `ZutcpRuntimeTest` print exceptions from expected rejections. `ZdfStatsTest` always dumps its tree to stderr. `ZpktDpdkInstanceTest` prints caught exceptions in some negative cases. [API test](../../../zutcp/test/ZutcpAPITest.cc#L196), [runtime test](../../../zutcp/test/ZutcpRuntimeTest.cc#L869), [statistics test](../../../zdf_db/test/ZdfStatsTest.cc#L15), [DPDK test](../../../zpkt/test/ZpktDpdkInstanceTest.cc#L109)
- Six Zum runtime tests use `ZiLog::debugSink()` with no path. `ZiDebugSink` opens a working-directory `<program>.log.<pid>` file whenever the sink can be created. [Runtime identity test](../../../zum/test/ZumRuntimeIdentityTest.cc#L100), [sink initialization](../../../zi/src/ZiLog.cc#L407)
- Another 27 integration and interop sources explicitly select `&2`. Their status depends on the invoking fixture. The telemetry direct driver writes the peer's diagnostics to `client.log` in its residue directory and then also forwards them to stderr. The gRPC interop runner pipes peer stderr to the runner. [Telemetry direct driver](../../../ztc/itest/ztcdirecttest#L101), [gRPC peer runner](../../../zgrpc/interop/peer-runner#L45)
- Some wrappers already capture diagnostics and relay them only on failure but put the saved file in the test working directory. Examples include `go-suite.log` in MCP and `fixture.log` in FIX. [MCP Go runner](../../../zmcp/interop/run-go-tap.sh#L3), [FIX peer runner](../../../zfix/interop/run-peer-test.sh#L28)

## Runtime checks

- Interactive `make -C zdb test` passed all five programs and 110 TAP tests and printed hundreds of logger lines. The supplied `Z_LOGDIR` was empty after the run. The three tests with explicit stderr sinks also emitted diagnostics during successful direct runs.
- `make -C ztc test` passed all nine programs. CTest captured ring `INFO` messages, the expected unusable-partition errors from `ZtcAlertTest`, and the TLS Rx allocator error from `ZtcAgentTest` in `Testing/Temporary/LastTest.log`. The explicitly selected `Z_LOGDIR` was empty after the run.
- `make -C zdf test` passed all five programs. CTest captured the `ZdfStatsTest` tree dumps and the diagnostics from the three tests with explicit stderr sinks.
- `make -C ztls test` passed all 21 programs. CTest captured ten expected `ERROR` lines from `ZtlsAsyncTest`, including invalid thread assignments and missing TLS certificate settings.
- `make -C zws test` passed all five programs. CTest's capture contained no logger diagnostics during the run, including from the H1 hub suite with the explicit sink.
- `make -C ztcp test` passed all three programs and eight TAP tests. Both binaries with hard-coded stderr sinks passed direct runs without writing to stderr.
- The `zutcp` Make manifest passed all 23 programs and 347 TAP tests under interactive zprove and printed expected TCP configuration errors. `ZutcpAPITest` and `ZutcpRuntimeTest` emitted six and fifteen stderr lines respectively in passing direct runs. `zdbsmoketest` passed its direct integration run and emitted 98 stderr lines.
- A controlled peer run of `ztcdirecttest` passed and confirmed that the driver forwards a successful client's stderr to the terminal even though it also captures the output and cleans up its own residue.
- Direct harnessed runs of 114 locally built TAP executables listed in the `zu`, `zm`, `zt`, `ze` and `zf` Make suite manifests all exited successfully with empty stderr.

## Repairs

- Unit test programs that selected stderr now use a residue-owned `ZiLog`
  sink under `Z_LOGDIR`. Dashboard uses the shell driver's existing residue
  directory. Zum runtime tests clear their diagnostic capture without
  creating a PID-suffixed file at shutdown.
- Database, dataframe, HTTP, identity and native TCP integration tests with
  standalone loggers use the same residue sink. The database crash fixtures
  capture both streams from their child programs. Expected assertion and
  DPDK backend output from subprocesses is captured by the owning test.
- The FIX, MCP and QIR shell wrappers keep captured logs in residue, and
  gRPC peers and the direct telemetry driver keep successful subprocess
  diagnostics off the terminal under `Z_LOGDIR`.
- Peer programs that already send their diagnostics to a fixture-owned file
  continue to use stderr so the fixture can capture it. This includes named
  native TCP peers, and the QIR container's external runner has its own output
  contract.

## Verification after repair

- Interactive checks for `zdb` and `zquic` passed with empty test residue
  directories and no logger diagnostics in their terminal transcripts.
- The rebuilt `zutcp` Make suite passed all 23 programs with no logger lines,
  expected configuration errors or assertion messages on the terminal. The
  Zi unit and integration suites and all seven SQLite integration tests passed.
- The `zdb` integration suite and the `zdf`, `zhttp`, `ztc`, `ztls` and `zws`
  unit suites passed. CTest's captured output had none of the logger diagnostics
  or tree dumps found by the audit.
- The dashboard suite and all 28 Zum unit tests passed. Zum left no
  PID-suffixed log files in its test working directories.
- The HTTP lifecycle and DPDK instance tests passed. The two native TCP
  integration binaries compiled and skipped execution without their privileged
  packet fixture. The Zum OIDC HTTP integration test failed its saturation
  assertion with either sink and with a separately compiled pre-repair source.
- `zdffptest` passed against a disposable SQLite database, and `zdbpqtest`
  and `zdbpqsagatest` passed against a private PostgreSQL 18 instance with the
  `uint` and `zof` extensions. These runs verified that the dataframe statistics,
  libpq notices and saga child diagnostics stayed off stderr and left no logs
  after a pass.
- Forcing the failure verdict at the native residue callback retained the
  `ZdbTelTest` log under `Z_LOGDIR`. Controlled peer runs exercised forwarding,
  success cleanup, and failure retention for the affected shell and Node
  wrappers. `ZdbTelTest` also passed Valgrind Memcheck.
