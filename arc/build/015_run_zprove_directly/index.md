# Run zprove directly

Make passes each plain TAP suite to zprove in one invocation. zprove chooses
its scheduling and display using its own configuration and the caller's
terminal. CTest invokes zprove directly for individual tests and uses CTest
fixtures to stage required files. Test programs write logs under `Z_LOGDIR`.
[Make entry point](../../../scripts/cmake-make) · [CTest registration](../../../cmake/ZTests.cmake) · [Testing guide](../../../docs/testing.md)

Linux verification covered all 42 Zu executables in one Make-driven zprove
run with terminal output and again with redirected output. All 42 also
passed through CTest. A staged CTest fixture using the pinned zprove release
exercised pass, skip, and failure. The three PostgreSQL integration tests
built and reported skips with `ZDB_CONNECT` unset.
