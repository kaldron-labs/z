# Zi verifier repairs

- Marked synchronous callbacks with `@z{nr}` and scoped lifetime suppressions to asynchronous operations whose completion or shutdown is ordered by their callers. See [ZiCSV](../../../zi/src/ZiCSV.hh), [ZiResolver](../../../zi/src/ZiResolver.cc), and the [event-loop tests](../../../zi/test/ZiEventLoopTest.cc).
- Migrated template constraints to integral SFINAE and corrected field order and visibility. See [ZiTxStream](../../../zi/src/ZiTxStream.hh) and [ZiFile](../../../zi/src/ZiFile.cc).
- Preserved the implementations of member lambdas by correcting the verifier's class ownership check. See [ZiEventLoop](../../../zi/src/ZiEventLoop.cc) and [ZiMxIOCP](../../../zi/src/ZiMxIOCP.cc).
- Made the integration fixture includes explicit so the module scan can resolve them using its default Clang arguments. The [test README](../../../zi/test/README.md) documents the common test harness.

## Verification

- Built `zi-unit-tests`, `zi-integration-tests`, and `zi-examples` in the Clang debug build. All 22 Zi unit tests and seven integration tests passed.
- The default module scan selected 110 files and reported zero findings or coverage gaps.
- Verified the IOCP source and header with Clang targeting 64-bit Windows. There were no findings or coverage gaps in either file.
