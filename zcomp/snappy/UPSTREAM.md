# csnappy port

The canonical source is [zeevt/csnappy at
21b8430e9b22bba68c2e2bb882d45fd80cfe4328](https://github.com/zeevt/csnappy/tree/21b8430e9b22bba68c2e2bb882d45fd80cfe4328).
The initial port uses the existing Z snapshot at commit
`140a0fffd0661e85116c558f4a56131de046d858`. Paths below are
relative to the directory containing that snapshot.

| Source path | SHA-256 of Z snapshot | Selected material |
| --- | --- | --- |
| `LICENSE` | `e1573e401533f6a7f4920f79b6c9b937128560d13b1efbd97bbfcdd8d787e5b4` | Copied verbatim |
| `csnappy_compress.c` | `4f7b477caa9593772106cdf435400c8d7a2d173ab70096bc13b56bcb299c1b6b` | Varint writer, 32 KiB fragmenting, hash, match scanning and tag writers in `ZcompSnappyBlock.cc`, capacity formula in `ZcompSnappy.cc` |
| `csnappy_decompress.c` | `fac3238648e68f55a6a3eff52b6a484967b8aba90a569089a7a8382896d5d755` | Varint parser and direct literal and copy decoding in `ZcompSnappyBlock.cc` |
| `csnappy.h` | `8914e697b521b8cb8bf7406b5272906938d2eb9d392119f13ef922719a3701b6` | Encoder input limit in `ZcompSnappyBlock.hh` |
| `csnappy_internal.h` | `1689050d27a7c2e572ee92bda8fbf8e606cfb41191958e3a530ef0f43e7611d4` | Tag values in `ZcompSnappyBlock.cc` |
| `csnappy_internal_userspace.h` | `64388a552dd7c1d8b7b308b12a588d55d0514db4c466a73e4a5eed1ee3637c16` | Endian, unaligned word and bit-scan idioms replaced by Z and fixed-size copies |

The canonical hashes match the Z snapshot for the license and the headers
listed above. The canonical implementation files have these SHA-256 hashes.

| Canonical path | SHA-256 |
| --- | --- |
| `csnappy_compress.c` | `01cc3302267dbde90537b81dd020f0401b57687930eef36fa7e2961bfa1926c6` |
| `csnappy_decompress.c` | `80d6f41fcd34e1bc5ca4fbb57994a2932be5491df208cc6bc5018678ae9beb5a` |

The port uses a fixed-size match table, with an explicit reset between
fragments. The decoder checks the width of the size prefix and reads each
tag from the supplied span with its exact field widths. It handles copy
overlap in the destination and rejects a mismatch with the size prefix.
The port omits the kernel wrappers, alternate architecture branches,
decode scratch buffer and public C API. The plugin adapter owns the
match table and translates the operation results to Zcomp counts and errors.

To refresh, compare the listed source paths at a new canonical commit
against the pinned canonical revision and the recorded Z snapshot. Apply
changes to the corresponding port routines, preserve upstream notices,
and record the new revision, hashes and changes here. Run the Zcomp unit,
integration and independent raw-block exchanges before updating the pin.
