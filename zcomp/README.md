# Zcomp

Zcomp compresses and decompresses complete byte spans. Choose a codec at
setup and reuse its instance for synchronous operations on one worker.
The caller owns the buffers, the encoded byte count, and any surrounding
record format or I/O.

## Build and install

Select `comp` for the common library or any of the plugin components
below. Selecting a plugin also selects the common library. For example,
configure a build with all three plugins using the command for your platform.

```sh
./zconfig.sh --components 'comp_snappy;comp_lz4;comp_zstd'
```

```powershell
.\zconfig.ps1 --components 'comp_snappy;comp_lz4;comp_zstd'
```

Include `<zof/Zcomp.hh>` and link `Z::comp` (CMake) or `Zcomp`
(pkg-config). Pass the full configured plugin filename to
`Zcomp::Codec::load`. On Linux, the installer puts the plugins in the
library directory alongside the common library. On Windows it places
them under `bin`. Install the plugins from the same release as the
common library and use a compatible compiler ABI and C++ runtime.
Pass a full module path or a codec kind and an explicit plugin directory.

| Component | Linux filename | Windows filename | Representation |
| --- | --- | --- | --- |
| `comp_snappy` | `libZcomp_snappy.so` | `Zcomp_snappy.dll` | One raw Snappy block with a length varint |
| `comp_lz4` | `libZcomp_lz4.so` | `Zcomp_lz4.dll` | One complete LZ4 frame or a raw LZ4 block |
| `comp_zstd` | `libZcomp_zstd.so` | `Zcomp_zstd.dll` | One complete Zstandard frame |

Each plugin installs its license, attribution, and upstream source
manifest under `share/doc/zof/zcomp/<codec>/`.

## Use a codec

Load once per worker. The return value holds an initialized
`ZmRef<Zcomp::Codec>` or a `ZeException` with setup details. Use a trusted
path from configuration. A successful binding stays resident for the
life of the process. Later loads for that kind must use the same path
and return independent instances.

```cpp
#include <zof/Zcomp.hh>

ZmRef<Zcomp::Codec> openCodec(const Zi::Path &path) {
  auto result = Zcomp::Codec::load(path);
  if (result.is<ZeException>()) throw result.p<ZeException>();
  return ZuMv(result.p<ZmRef<Zcomp::Codec>>());
}

int64_t encode(Zcomp::Codec &codec, ZuSpan<uint8_t> dst, ZuBSpan src) {
  auto bound = codec.compressLen(src.length());
  if (bound < 0) return bound;
  if (dst.length() > UINT32_MAX) return Zcomp::Error::Overflow;
  if (dst.length() < uint64_t(bound)) return Zcomp::Error::Capacity;
  return codec.compress(dst, src);
}
```

The caller supplies a destination at least as large as `compressLen()`.
After calling `encode`, check for a negative return before using the
returned prefix of `dst`. Pass exactly that prefix to `decompress`
with a separate destination. With an unknown output size, query
`decompressLen()` and apply your own allocation limit before reserving
space. The query can overestimate. A destination sized for the actual
output works, and a caller that knows its capacity can skip the query.

Use `compressBlockLen`, `compressBlock` and `decompressBlock` for
unframed LZ4 blocks, such as Parquet LZ4_RAW pages. The surrounding format
supplies the expected decoded length. The framed methods continue to
produce and consume complete LZ4 frames.

A nonnegative conversion result is the number of bytes written, including
zero for a decoded empty payload. A successful decode consumes the
entire input and validates the lengths and checksums carried by the
representation. The decoder rejects an empty compressed span.
Both spans must fit in `UINT32_MAX` bytes and in any stricter codec limit.
Supply disjoint spans. Byte buffers may be unaligned.

| Error | Meaning |
| --- | --- |
| `Invalid` | Malformed or incomplete representation, length or checksum mismatch, or trailing bytes |
| `Capacity` | Destination below the encoder's bound or too small for the decoded output |
| `Overflow` | Span length, required capacity or codec size above the supported limit |
| `Unsupported` | Recognized feature outside the supported representation, such as an external dictionary |

Discard the destination contents on a conversion error. To retry a
capacity error, use the original input and a larger destination.
Sizing and conversion allocate nothing. The instance owns its algorithm
workspace from `init()` to `final()`.

| Instance heap | Workspace heap |
| --- | --- |
| `Zcomp.Snappy` | `Zcomp.Snappy.Work` |
| `Zcomp.Lz4` | `Zcomp.Lz4.Work` |
| `Zcomp.Zstd` | `Zcomp.Zstd.Work` |

Keep the reference and both buffers alive until a call returns. For work
scheduled asynchronously, retain the reference and buffer owners through
completion and keep calls on the instance's worker. Finish queued and
active work before finalizing the instance. `final()` is idempotent
and releases the workspace immediately. The concrete destructor also
calls it when the last reference is released.

See [Testing Z](../docs/testing.md#zcomp-codec-tests) for suite selection.
