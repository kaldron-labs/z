# 077 Global prefix cleanup

The [naming guideline](../../../docs/style.md#casing-and-member-prefixes)
prohibits the `g_` prefix for Z-owned C and C++ identifiers. The
`global_prefix` check reports authored declarations recognized by
Tree-sitter and macro names in source. References to external APIs such as
GLib keep their upstream spelling.

The cleanup renamed 39 declarations and their uses across 18 test sources.
For example, [ZiLogTest](../../../zi/test/ZiLogTest.cc) uses `logPath` for
the path of its primary log file.

Verification covered zverify lint and Vitest, a checkout-wide scan with zero
`global_prefix` findings, and all 18 affected tests in a Linux Clang debug
build. `ZtcAlertTest` failed once in `crossDateReplay` and passed on both
the isolated rerun and the full rerun.
