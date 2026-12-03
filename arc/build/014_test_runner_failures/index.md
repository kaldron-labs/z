# Diagnose test runner failures

The [CTest adapter](../../../scripts/run-zprove.mjs) reports the original
zprove diagnostics and retains both output streams alongside the TAP archive
on failure. A reported test failure exits 1. Harness errors exit 2. CTest
marks either outcome failed and uses 77 for a skipped test.

The [residue fixture](../../../packaging/tests/test-residue.mjs) exercises
assertion failure, process exit and signal, malformed TAP, bailout, setup and
launch errors, and skip handling. See the [runner contract](../../../docs/testing.md#logs-and-cleanup).
