# Zcomp · Loadable byte compression codecs

- **Author** hrogers-kaldron
- **Date** 2026-12-16
- **Status** Revised after the second implementation readiness review

## Overview

An application passes the name of a plugin to `Zcomp::Codec::load` and
gets a new, initialized codec. The caller supplies the input and output
spans. A successful operation returns the number of bytes written,
including zero. Each instance owns its workspace and serves one thread.
Loading and initialization pay the setup cost once. Sizing, compression
and decompression allocate nothing.

Install `zcomp/src/Zcomp.hh` as `<zof/Zcomp.hh>`. Dependents link the
common library and call the virtual interface. Each plugin contains a
Z C++ implementation ported from the corresponding upstream C library.

| Plugin directory | Representation |
| --- | --- |
| `zcomp/snappy` | One raw Snappy block including its length varint |
| `zcomp/lz4` | One LZ4 frame, including its header and trailer |
| `zcomp/zstd` | One complete Zstandard frame |

## Scope

Zcomp depends only on the Z foundation and the private codec ports.
Dependencies point from applications to Zcomp. Keep consumer-specific
dependencies, APIs, types, names, terminology and calls out of the entire
module, including plugins, examples, tests, documentation and build files.
No consumer changes or consumer test runs are part of this plan.

The caller chooses a codec and supplies the exact input extent. Zcomp
understands only the selected codec's own representation. The caller owns
any surrounding headers, identifiers, offsets, padding, size limits,
storage policy, diagnostics and I/O. Only the caller can decide whether
to keep compressed output or use the original bytes.

## Design goals

- Load only the configured plugins. Multiple workers can use the same
  resident plugin through separate instances.
- Read directly from the input span and write directly into the output
  span. Use no intermediate input, output or history buffers. A decoder
  that needs history reads the bytes already produced in the destination.
- Allocate only the algorithmic workspace and contexts in `init()`.
  Reuse them across calls and release them in `final()`. The ported
  algorithms never allocate.
- Limit each span to `UINT32_MAX` bytes and respect stricter codec limits.
  A caller with its own output capacity can decode without a sizing pass.
- Exchange bytes with independent implementations. Preserve the original
  license and attribution separately for each port. Build production
  components entirely from the checkout.

Implement only the representations above. Streaming, external dictionaries,
concatenated or skippable frames, selectable levels, worker pools, GPU
offload and hot replacement are outside this phase.

## Technical plan

### Installed interface

Follow the destination-first convention of
[ZuBase64](../../../zu/src/ZuBase64.hh) and use
[Z byte spans](../../../zu/src/ZuSpan.hh). These are the declarations
for the common header.

```cpp
namespace Zcomp {

ZtEnumNS(ZcompAPI, Kind, int8_t, Snappy, Lz4, Zstd);

namespace Error {
  enum { Invalid = -1, Capacity = -2, Overflow = -3, Unsupported = -4 };
}

struct ZcompAPI Codec : public ZmPolymorph {
  static ZuUnion<ZmRef<Codec>, ZeException> load(const Zi::Path &name);

  virtual Kind::T kind() const noexcept = 0;
  virtual ZeException init() = 0;
  virtual void final() = 0;

  virtual int64_t compressLen(uint64_t n) const noexcept = 0;
  virtual int64_t decompressLen(ZuBSpan src) const noexcept = 0;
  virtual int64_t compress(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept = 0;
  virtual int64_t decompress(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept = 0;
};

using PluginFn = Codec *(*)();

} // namespace Zcomp

extern "C" { using ZcompPluginFn = Zcomp::PluginFn; }
#define ZcompPluginFnSym "ZcompPlugin"
```

Define `ZtEnumImplNS(Kind)` inside `namespace Zcomp` in `Zcomp.cc`.
Keep the negative errors as signed constants. The ordinal maps in
[ZtEnum](../../../zt/src/ZtEnum.hh) index from zero. There is no
separate success status or result object.

### Sizing and byte counts

`ZuSpan::length()` returns a 64-bit value. Check each span length and
the input to `compressLen` against `UINT32_MAX` before narrowing.
Use the codec's smaller limit where applicable. Keep the signed 64-bit
return type so every supported byte count and negative error fits.

- `compressLen(n)` returns the capacity required to encode `n` bytes.
  Use the same checked calculation in `compress`. Require that capacity
  even for easily compressed input. Return `Overflow` if the required
  capacity cannot fit a supported span. Use only the returned prefix.
- `decompressLen(src)` returns the declared size or a conservative upper
  bound for valid input. It may inspect headers and block lengths. It
  neither decodes the data nor saves state for a later call. Apply the
  application's own size limit before reserving storage.
- `decompress(dst, src)` works without a prior query. It accepts an
  exact-size or larger destination, including one smaller than a
  conservative bound. Always trust the successful decoder's actual count.
  Validate mandatory lengths, optional lengths when present and checksums
  as required by the representation. Success consumes the entire input.
- Borrow disjoint spans synchronously. Allow unaligned byte buffers and
  handle an empty span without dereferencing its data pointer. Leave
  input unchanged. Clear all borrowed pointers on success and failure.
  A fresh call starts a new operation on the same instance.

Check the caller's sizes first, then parse the required header. A malformed
encoded length is `Invalid`. If the destination is smaller than a valid
declared size, return `Capacity`. Once the declared length is reached,
allow the decoder to finish the representation. Any additional output or
a final count below the declaration means `Invalid`, even if the declaration
was zero or the destination has spare capacity. With no declared size,
return `Capacity` when more space is needed. A valid encoding of an empty
payload returns zero. An empty compressed span is `Invalid`.

| Negative return | Meaning |
| --- | --- |
| `Error::Invalid` | Malformed or incomplete input, checksum or length mismatch, or forbidden trailing bytes |
| `Error::Capacity` | Destination below the encoder requirement or insufficient space for decoded output |
| `Error::Overflow` | Unsupported span length, required capacity or codec size limit |
| `Error::Unsupported` | Recognized feature outside the supported representation, including a required external dictionary |

On failure discard the destination contents. Retry a capacity failure with
the original input and a larger buffer. Report ambiguous corruption as
`Invalid` when the engine cannot identify a more specific cause. Never
decode twice to classify an error. Keep logging, formatting, callbacks,
locks and exceptions out of sizing and conversion.

### Loading and lifetime

Follow the [dynamic module contract](../../../docs/framework.md#dynamic-modules),
[Zdb factory declaration](../../../zdb/src/ZdbStore.hh) and
[store loader](../../../zdb/src/Zdb.cc). The packet driver loader used by
Zutcp lives in [Zpkt::Env](../../../zpkt/src/ZpktEnv.cc), with the
[plugin interface](../../../zpkt/src/ZpktPlugin.hh) in the common library.

1. Pass a trusted configured plugin filename, including its directory,
   to `Codec::load`. Match the platform basename to a supported kind.
   Never derive the path from input bytes. Resolve each name once during
   setup and retain its factory in a bounded per-kind slot in `Zcomp.cc`.
   Serialize first binding, reject conflicting paths for an existing
   binding and release the setup lock before creating an instance.
2. Use [ZiModule](../../../zi/src/ZiModule.hh) with flags zero. Resolve
   `ZcompPluginFnSym` on that handle, `reinterpret_cast` to `PluginFn`
   and check the pointer. Unload on resolution failure before invocation.
   Retain a successfully bound module for the process lifetime. Omit
   `ZiModule::GC` and never unload after invoking a factory.
3. Each plugin defines one `extern "C" ZuExport_API Zcomp::Codec *ZcompPlugin()`.
   Each invocation allocates a new concrete object. Immediately adopt it
   in a `ZmRef<Codec>`, check for null, check `kind()` and invoke virtual
   `init()` once. Return the initialized reference or a `ZeException`
   identifying the module and setup error. An empty exception from
   `init()` indicates success. Clean up partial initialization on failure.
4. Put the named `ZmHeap` base first on each concrete class, followed by
   `Codec`. Give the workspace its own heap identity. Allocate it in
   `init()`, initialize all codec state in place, and release it in an
   idempotent `final()`. Call `final()` from the concrete destructor as
   well. Heap exhaustion follows `ZmHeapFail`. Keep allocator failures
   out of the byte operation error codes.
5. Give each worker its own instance. Hold its reference through the last
   synchronous call. Finish all use before finalization. Reuse the
   workspace for every call, including the first call after an error.
   Share only the resident module and immutable factory binding.
6. [ZiModule on Linux](../../../zi/src/ZiModule.cc) uses `RTLD_GLOBAL`.
   Keep the ported routines and concrete classes private to each plugin,
   including each copy of xxHash. Export only `ZcompPlugin` with an ELF
   version script and an explicit Windows export with auto-export disabled.
   Use compatible headers, compiler ABI and runtime across the host and
   plugins. Ship matching versions.

### Source ports and attribution

Start from the canonical C implementations below. Extract the minimal
subset needed for each port during implementation. Adapt the retained
algorithms to Z naming, layout, portability and performance standards.
Compile all production sources as C++ using the normal Z build settings.
Use private `.cc` and `.hh` files in each plugin directory. Only the
plugin factory has C linkage. Install only the common Z headers.

The [port inventory](port_details.md#file-inventory) identifies upstream
inputs. Record the actual source subset and its mapping to the Z files
in each plugin's manifest.

| Directory | Canonical input and revision | Credit and terms to retain |
| --- | --- | --- |
| `snappy` | [zeevt/csnappy](https://github.com/zeevt/csnappy/tree/21b8430e9b22bba68c2e2bb882d45fd80cfe4328) at the revision already in Z | Google Inc. and Zeev Tarantov, BSD 3-Clause. Keep the Sereal and other per-file contributor notices and acknowledge [Google Snappy](https://github.com/google/snappy) as the original algorithm. |
| `lz4` | [lz4/lz4 v1.10.0](https://github.com/lz4/lz4/tree/ebb370ca83af193212df4dcbadcc5d87bc0de2f0/lib) | Yann Collet, library BSD 2-Clause. Copy `lib/LICENSE` and preserve the separate xxHash credit and license text. |
| `zstd` | [facebook/zstd v1.5.7](https://github.com/facebook/zstd/tree/f8745da6ff1ad1e7bab384bd1f9d742439278e99/lib) | Meta Platforms, Inc. and affiliates. Select the BSD alternative from the root `LICENSE`. Preserve the dual-license headers and embedded xxHash and other notices. |

Keep separate `LICENSE`, `NOTICE.txt` and `UPSTREAM.md` files in each
plugin directory. Record canonical URL, full commit, original file paths
and hashes, selected portions, edits and refresh procedure. Preserve the
original copyright, license text and contributor notices in imported
code. Apply the Z MIT header only to original Z files. Track the files
explicitly where Git ignores license names. Install each plugin's license,
notices and provenance under `share/doc/zof/zcomp/<codec>/`.

## Detailed design and implementation plan

Follow the [file inventory](port_details.md#file-inventory) and record
the baseline commit, changes, checks and outstanding platform work in
the [phase index](index.md). Keep each slice buildable. At each handoff
run focused tests and follow the repository's
[change verification](../../../skills/verify-implementation/SKILL.md#change-verification)
and [audit](../../../skills/audit/SKILL.md) guidance.

### 1. Load Snappy and round-trip a byte span

**Common library and build.** Create `zcomp/src/ZcompLib.hh` for exports,
`Zcomp.hh` for the interface above, `Zcomp.cc` for binding and loading,
and `CMakeLists.txt` for `z_add_library(Zcomp ...)`. Install only the two
public headers. Add `zcomp/README.md` with the plugin directory convention,
an example that queries space and checks the result, and the lifetime
rules for synchronous and asynchronous callers.

Use [ZComponents.cmake](../../../cmake/ZComponents.cmake) to register
`comp` with public dependency `i` and `comp_snappy` with private dependency
`comp` and source `zcomp/snappy`. Register `comp_lz4` in slice 2 and
`comp_zstd` in slice 3. Follow the
[packet backend layout](../../../zpkt/src/CMakeLists.txt). Define the
shared CMake function `z_add_comp_plugin` in `cmake/ZTargets.cmake` to
create `Zcomp_snappy`, `Zcomp_lz4` and `Zcomp_zstd` as `MODULE` targets.
Apply `z_target_build_options` to each plugin, including all its ported
C++ sources. Use `zcomp/src/plugin.map` on ELF and an explicit factory
export on Windows. Install shared objects with sibling library lookup
and DLLs in the runtime directory. Use the plugin selector as its
install component.

Use the existing component loop with `Z_SOURCE_comp_<name>`.
Selecting the common library alone builds no plugin. Selecting a plugin
brings in the common library. Register the implemented plugins as role
dependencies of the corresponding Zcomp suites. Preserve disabled-component
errors. Use `add_dependencies` for test programs that load the modules and
pass their paths through `$<TARGET_FILE:...>`. Keep plugin targets off the
common library's link line and out of its pkg-config metadata.

**Snappy port.** Extract the required routines from the private csnappy
copy at repository revision `140a0fffd`. Port them into `zcomp/snappy`.
Keep the existing copy until its owner migrates separately. The new
plugin has no build dependency on that copy.

Implement `zcomp/snappy/ZcompSnappy.cc` for raw blocks with a length
varint. Enforce `CSNAPPY_MAX_INPUT_LENGTH` before computing the encoded
bound. Initialize the fixed 32 KiB hash table on its own named heap.
The upstream work exponent is 15. Compress directly into the destination
and return the actual count.

Use the length parser from `csnappy_get_uncompressed_length` in the
bound query and on direct decode. Validate the encoded lengths and check
capacity before decoding the body. Use the logic of
`csnappy_decompress_noheader` with the declared size as the output limit.
Reject a malformed body or a mismatch between the prefix and the actual
count. Return the actual count on success, even for a larger destination.

**Gate.** Start the unit, loading, interoperability and benchmark drivers
in the [verification plan](#verification-plan). Cover empty blocks,
varint transitions, 32 KiB fragment boundaries, multiple fragments,
truncation and a wrong prefix. Exchange raw blocks with the upstream peer.

### 2. Import LZ4 Frame and exchange complete frames

Create `zcomp/lz4/ZcompLz4.cc`. Port the fast block and frame routines
and the required checksum logic. Follow the
[frame format](https://github.com/lz4/lz4/blob/v1.10.0/doc/lz4_Frame_format.md).
The [upstream frame code](review_sources/lz4frame.html) still allocates
with `LZ4F_HEAPMODE=0`. Replace its allocating and streaming paths with
[fixed instance state](port_details.md#codec-workspaces).

**Encode.** Write one frame with independent 64 KiB blocks at level zero.
Write the mandatory header checksum. Omit optional header fields and
disable the optional block and content checksums. Share the bound
calculation between sizing and compression. For a validated input length
`n`, compute the number of blocks as `(n >> 16) + ((n & 0xffff) != 0)`.
Include the header, per-block fields and end marker in the bound.
Write the frame directly into the destination. Return its actual length.

**Decode.** Validate the header and block-size ID. Preserve the
content-size presence bit so a declared zero is checked. For the bound
use the declared size when present. Otherwise use `uint64_t(n) << 8`
for compressed length `n`, capped at the maximum supported output span.
Each length extension adds at most 255 bytes. The token and offset cover
the fixed part of a match. Stored blocks contribute one byte per input
byte. The bound does not set a minimum destination capacity.

Read each complete block from the input span. Decode directly into the
remaining destination, using already decoded bytes for any linked history.
Check the upstream `LZ4F_decompress` return value for an error first.
A return value of zero signals frame completion. A positive value hints
at further input. Advance by the separate consumed and produced counts.
Process the end marker even when the destination is full. Reject truncation,
stalled decoding, a declared length mismatch or trailing data. Return
the total bytes produced.

**Gate.** Round-trip empty, single-block and multi-block inputs, including
stored blocks. Check the bound against the result and decode into an
exact-size destination.

### 3. Import Zstandard and exchange complete frames

Create `zcomp/zstd/ZcompZstd.cc`. Extract the required single-threaded
one-shot routines from the pinned C implementation. Follow the
[static context API](https://github.com/facebook/zstd/blob/v1.5.7/lib/zstd.h)
for in-place initialization. Exclude dynamic allocation, legacy formats,
training, dictionaries, assembly and multithreading.

- In `init()` use `ZSTD_estimateCCtxSize(ZSTD_CLEVEL_DEFAULT)` and
  `ZSTD_estimateDCtxSize()` to size [one named allocation](port_details.md#codec-workspaces).
  Initialize both 8-byte aligned regions once with `ZSTD_initStaticCCtx`
  and `ZSTD_initStaticDCtx`. Treat an invalid estimate or rejected layout
  as a setup error.
- Size the destination with `ZSTD_compressBound(n)`. Encode one frame
  with `ZSTD_compressCCtx`, passing the same `ZSTD_CLEVEL_DEFAULT` used
  in the encoder workspace estimate.
- For the optional decode bound use the declared content size when present
  or the single-frame bound otherwise. Check the bound's error sentinel
  before limiting a conservative estimate to the supported span size.
- Decode one complete frame directly into the caller's destination.
  Keep the single-frame logic underlying `ZSTD_decompressDCtx` and
  require complete input consumption. Check `ZSTD_isError` before
  converting a result to a count. Apply the common
  [size and error rules](#sizing-and-byte-counts). Return the actual
  decoded byte count.
- On every exit release references to caller buffers and reset per-frame
  state while preserving the initialized contexts and workspace.

**Gate.** Round-trip empty and multi-block frames. Alternate small and
large inputs, check truncation and reuse the instance after a capacity
failure. Load all three plugins in one process.

### 4. Configure and document Zcomp

Install the common library, public headers and selected runtime plugins
using the [installed contract](port_details.md#installed-contract).
Exercise both configuration frontends with the shared component definitions.
Document selectors, plugin paths, initialization, heap identities, bounds,
counts, errors and finalization in `zcomp/README.md`. Update the shared
build, dependency and testing guides listed in the inventory.

**Application dependency.** Remove `zstd` from the unconditional `m`
requirements in [ZDependencies.cmake](../../../cmake/ZDependencies.cmake).
Request it only for existing direct users of `PkgConfig::ZZstd`. Remove
the remaining application probe and package requirements with the last
direct consumer's separate migration. No Zcomp target links that library.
See the [build inventory](port_details.md#application-dependencies).

**Windows tool setup.** Keep `zconfig.ps1` provisioning `zstd` whenever
MinGW BFD is selected, including after the last application migrates.
Preserve that setup requirement in [ResolveBuild.cmake](../../../cmake/ResolveBuild.cmake)
independently of application discovery. Leave the BFD scripts, `-lzstd`
flags, installed-tool checks, package lock and linker debug-section
compression option unchanged.

## Verification plan

Follow [build and test constraints](../../../skills/build-and-test/SKILL.md),
[build instructions](../../../docs/build.md) and
[testing conventions](../../../docs/testing.md). Reuse the active compiler,
flags and build tree. Extend its selection through `zconfig.sh` or
`zconfig.ps1` while retaining existing selections. Batch changes before
building. At slice gates rebuild only the changed targets and their
focused tests. Rebuild the full Zcomp selection at the final gate.
Use existing sanitizer builds where available and reserve Valgrind for
investigating corruption or the final leak check.

Use the [test targets](port_details.md#test-targets) and
[suite commands](port_details.md#running-the-codec-tests) for each codec.

| Check | Evidence |
| --- | --- |
| Capacity | Compress with the required bound and with one byte less. Decode with exact, oversized and one-byte-short destinations for nonempty output. Check `Capacity` and retry with the original input. |
| Counts | Check zero-length results, unaligned buffers, unchanged input, destination guards, malformed data and actual byte counts. Compare each recovered prefix with the original input. |
| Lifetime | Alternate inputs and reuse an instance after failures. Run two independent instances of the same plugin and finalize them separately. |
| Source inspection | Trace initialization, reset, conversion, error and finalization paths. Check named heap ownership, allocation-free operation of the ported algorithms, factory visibility, resolution and setup failures. |
| Loading | Check `Kind::name` and `Kind::lookup` in the loader test. Load each selected plugin through the common API using its build-tree path and round-trip bytes. |
| Interoperability | Exchange empty, repetitive, high-entropy and multi-block data in both directions with standalone peers. Compare decoded lengths and bytes. Encoders may produce different valid representations. |
| Performance | Record setup cost, first and steady-state encode and decode times, capacity, reserved workspace and compression ratio against the pinned C baselines. |

Record commands, platform, results and pending checks in the phase index.
Keep upstream reference libraries confined to the interoperability and
benchmark roles. A skipped required exchange remains pending.
