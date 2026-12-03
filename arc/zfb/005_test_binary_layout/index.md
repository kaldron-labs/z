# test binary layout


## Sessions

- [2026-12-02 22-19-51](../../../transcripts/rollout-2026-12-02T22-19-51-01a238d7-ba3a-7153-baad-bdaa793a96cf.jsonl) — All 24 are Zfb test executables. I found them in `build/clang-debug/bin`, the shared CMake output directory for executables. The `contributor` build enables the integration and interoperability suites, and `zflatctest` locates its helpers beside itself. The old Automake `noinst` behavior is preserved. CMake builds the tests into `build/clang-debug/bin` because the project sets that as the output directory for executables. Installation is controlled separately by `install()` rules. The generated install scripts have no entries for those 24 binaries.
