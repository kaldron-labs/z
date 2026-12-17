# Zcomp benchmarks

Select `--benchmark-modules zcomp` in a Release build. CMake fetches the
pinned reference codec sources for this role. Build and run from that tree.

```sh
cmake --build "$Z_BUILD_DIR" --target zcomp-benchmark
"$Z_BUILD_DIR/bin/zcompbench"
```

The executable finds the plugins at their build-tree paths. It reports
CSV rows for the port and the independent upstream codec on the same
repeated-byte and pseudorandom inputs at 4 KiB, 64 KiB, and 1 MiB.
The pseudorandom bytes use a fixed seed. Each row measures context setup,
the first encode and decode calls, and average steady-state nanoseconds
per operation over 64 MiB in each direction. The first port setup time
for a codec includes module binding. The timed operations use
preallocated destination spans, and every case verifies the decoded bytes.

The output includes the encoder bound, bytes written, and encoded size
divided by input size. The port workspace column reports active named
heap bytes including size-class rounding. A zero workspace means the
implementation's reservation was unavailable. Compare measurements with
the same Release flags and CPU affinity. Record the compiler, build
flags, processor, affinity, and heap configuration alongside the CSV.
