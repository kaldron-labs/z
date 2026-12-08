# Zi unit test logging

`make test` already supplies `Z_LOGDIR`. Five Zi unit test programs
explicitly selected stderr and sent expected failure diagnostics and ring
traces to the terminal. They now use
[`ZiTestResidue::logPath()`](../../../zi/test/ZiTestResidue.cc) to write under
`$Z_LOGDIR/<test-name>.log/`. The parent of the multiplexer startup failure
fixture registers the directory, and the child drains its logger before
exiting. Named ring peers use the integration driver's per-case capture.

## Verification

- Interactive `make test` passed all 22 programs and 162 tests in the Clang
  debug build. The terminal transcript contained none of the reported
  diagnostics. A second run with a custom `Z_LOGDIR` containing spaces left
  that directory empty.
- System call tracing confirmed all five programs wrote diagnostics to
  their log files, left stderr empty, and removed the log directories after
  success. Forcing the failure verdict in the residue callback retained the
  receive-framing log. A direct run with `Z_LOGDIR` unset logged to stderr.
- `make -C zi/itest test` passed all seven integration tests, including the
  shared-memory ring matrix.
- All five affected programs passed Valgrind Memcheck with definite leaks
  treated as errors.
- The targeted `zverify` scan reported four existing `zmfn_single_capture`
  findings on unchanged lines of `ZiRx.hh` and `ZiMxLoopTest.cc`.
