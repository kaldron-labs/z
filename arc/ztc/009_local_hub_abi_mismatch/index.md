# Local hub ABI mismatch

The existing `build/clang-debug` tree loaded an older `ztchub` executable
against a newer `libZhttp-10.0.0.so`. GDB reproduced a segmentation fault on
the hub's Rx thread while the HTTP client formatted its first request to
`zumd`. The library stack reached `TargetOutput::operator<<` and failed when
accessing the request target string.

The executable's disassembly showed its inline `Zhttp::Writer::operator<<`
clearing a 16-byte `m_span` at offset 32. The library's debug information
showed `m_span` at offset 24 and a total writer size of 40 bytes. The old
code therefore wrote eight bytes beyond the writer constructed by the
library. Commit `17fedc4a` moved allocator access to the workload owner and
removed the pointer that accounted for the layout difference.
[Writer definition](../../../zhttp/src/ZhttpCore.hh)

Rebuilding the launcher's target set in the affected CMake tree recompiled
consumers against the headers used by the shared libraries. The rebuilt
hub clears `m_span` at offset 24, matching the library.
[Build and launch commands](../../../scripts/README.md#local-dashboard)

The rebuilt stack passed an Xvfb smoke test in `build/clang-debug`. The hub
became ready and admitted the agent. The dashboard signed in and displayed
live `zumd` telemetry. SIGTERM removed all four processes, the SQLite
database, and the shared-memory rings.
