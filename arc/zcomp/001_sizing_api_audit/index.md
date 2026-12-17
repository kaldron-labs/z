# 001 · Sizing API and source audit

`Zcomp::Codec` exposes `compressLen()` for the required encoder capacity
and `decompressLen()` for the declared size or a conservative decoded
capacity. The methods retain the sizing and error semantics described in
[phase 000](../000_init/index.md). The three plugins, test drivers,
benchmark and module example use the new spelling.

The audit covered production sources, tests, interoperability and
benchmarks. The verifier now recognizes the three plugin directories as
library code and has a regression test for reaching their private
headers. The port's long identifiers, header guards, function pointer
aliases, member alignment and wide lines were repaired. The Zstandard
port drops unused upstream declarations and disabled logging paths.
Its private declarations live in `ZcompZsCodec.hh`, with shared
definitions in `ZcompZsCommon.hh` and compressor internals in
`ZcompZsInternal.hh`. Snappy and LZ4 share their unaligned reads and
match kernels in a private header. The reference executable continues
to call the original upstream symbols.

## Verification

Run from the checkout root.

```sh
node tools/zverify/cli --json --module zcomp
pnpm --dir tools/zverify lint
pnpm --dir tools/zverify test
cmake --build build/clang-debug --target zcomp-unit-tests zcomp-integration-tests zcomp-interop-tests
ctest --test-dir build/clang-debug -R '^zcomp-(unit|integration|interop)$' --no-tests=error --output-on-failure
```

- The verifier selected 72 files and returned zero findings and errors.
  Grammar recovery diagnostics in macro-heavy source were checked against
  the native build. The verifier suite passed 141 tests with one skip.
- All three Zcomp suites passed under Clang Debug and AddressSanitizer
  with leak detection enabled. The Release benchmark emitted 36 valid
  measurement rows on the same compiler.
- Native Windows qualification remains pending as recorded in phase 000.
