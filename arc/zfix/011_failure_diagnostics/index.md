# 011 Failure diagnostics

The repository scan found eight Zfix fixture failure utility functions and
one native load utility function using compiler builtins for caller location.
The fixture and native load paths now share
[the I/O diagnostic message](../../../zfix/util/io_failure.hh) and capture
location through existing Ze and Zi macros. The message includes the caller
location because event streaming writes the payload and the file sink's
standard Error prefix omits it. The
[TAP fixtures](../../../zfix/itest/test_failure.hh) emit diagnostics through
`ZuTestUtil` on stderr and report failures through their existing `ZuTest`
assertions. The JSON demo and native load driver use `ZiLOG` on stderr.

Fixture-specific error counters and semaphore notifications remain part of
the fixture state. `ZuTestMgr` is single-threaded, so worker callbacks record
failures for the owning thread to report after cleanup. The failed I/O checks
can continue through cleanup. Z's runtime assertions are for internal
invariants and may abort.

The [framework assertion guide](../../../docs/framework.md#assertions)
distinguishes compile-time `ZuAssert` from runtime `ZmAssert` and `ZiAssert`.
`ZiLOGBT` adds a backtrace for diagnostics that need one. `ZeError` carries
an OS error, and higher-level failures can use `ZeEXCEPT` at startup or a
`ZuUnion` result that carries `ZeException` during steady operation.
The fixture failures already have an owner-thread result and need a
diagnostic and a wakeup.

The [caller source-location rule](../../zverify/002_caller_source_location/index.md)
covers the original builtin uses.

The Linux Clang debug build passed all 16 Zfix integration tests and all 12
AF_XDP tests. A deliberate failure probe verified the TAP verdict on stdout,
the exact caller location on stderr, and exit status 1. The probe also passed
AddressSanitizer with leak detection and Valgrind Memcheck. A separate probe
verified caller location in the standard `ZiLOG` stderr output.
