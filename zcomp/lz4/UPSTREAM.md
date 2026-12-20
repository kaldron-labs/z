# LZ4 port provenance

The source is [LZ4 v1.10.0](https://github.com/lz4/lz4/tree/ebb370ca83af193212df4dcbadcc5d87bc0de2f0)
at commit `ebb370ca83af193212df4dcbadcc5d87bc0de2f0`. The LZ4 library
license is in [LICENSE](LICENSE) and the embedded xxHash license is in
[NOTICE.txt](NOTICE.txt). SHA-256 values below identify the unmodified
upstream files.

| Upstream file | SHA-256 | Local use |
| --- | --- | --- |
| `lib/LICENSE` | `8b58c446121a109ccf32edc094bba3010a3d85e4ee3702950db55e4d3e87736c` | Copied verbatim |
| `lib/lz4.c` | `9396f7de527bc8435de9c7569fb7998e56545a84b4f3c2d808c0235c01774539` | Fast compression and safe whole-block decode in `ZcompLz4Block.cc` |
| `lib/lz4.h` | `26b82efc53d1570f3b54eef02e9c4764c1ad374ff03cac04e2ced5ea4d4c552f` | Fast hash table sizing and block limits |
| `lib/lz4frame.c` | `44f421bea199c7f11da263c717f063228cd2c8c05a8384d327b49cc81ccfbac4` | Frame header, block and footer processing in `ZcompLz4.cc` |
| `lib/lz4frame.h` | `b845db4b7ee1bfa64b8f641a94f62e7f636a8b5d673cc61766413782283aaad1` | Descriptor settings and block size IDs |
| `lib/xxhash.c` | `b667033dc735fb5ea5648e0a61a2e065e5ef5bbda53669730063bd856c643c48` | Seed-zero, one-shot XXH32 in `ZcompLz4.cc` |
| `lib/xxhash.h` | `aefdd236f35130495c18764cabed3f7b216906855fc5e6a9025cd2040bc84444` | XXH32 API and attribution reference |
| `doc/lz4_Block_format.md` | `dce3c34a8738c44ed1dffb48c73e30297fca98ba7881408dc228865912c9a42e` | Block validity and terminal sequences |
| `doc/lz4_Frame_format.md` | `8c2a10c4b99be177b874020cf4839d374d7a895b3c4d5292623edf948a13cc8f` | Frame validity and checksum coverage |

## Local source selection

The block port specializes the upstream fast hash search for independent
64 KiB input blocks. It bounds each sequence write by the stored block size
and uses exact writes. The decoder keeps all history in the caller's
contiguous destination. The frame port uses a whole-input parser and writes
each block at its final destination. The XXH32 port uses unaligned
little-endian loads and one-shot checksums, including the content checksum
over the decoded destination. The C++ port uses Z heap ownership and the
Zcomp error and plugin contracts.

To refresh, check out the new upstream revision, review the changes to these
files and port applicable algorithm, format and safety updates into the
listed C++ files. Update the source hashes, license and attribution, then
run the Zcomp unit, loader, interoperability and benchmark checks with the
new pinned upstream peer.
