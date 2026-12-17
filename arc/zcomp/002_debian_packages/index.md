# 002 · Debian codec packages

The Debian package inventory omitted Zcomp plugin install components.
[Debian.cmake](../../../packaging/debian/Debian.cmake) now registers selected
codec plugins as separate runtime packages. Each package depends on the same
version of `libzof-comp` and contains the module and the codec notices.

## Verification

Configured native Ubuntu x86-64 Release builds with Clang 21.1.8,
`Z_DEBIAN_PACKAGES=ON`, installation prefix `/usr`, and the packaged
original PCRE development dependency. A configuration selecting only
`comp_lz4` listed the LZ4 package and its common runtime dependency.
The three-plugin configuration listed all three packages and their
versioned dependencies.

Built `Zcomp_snappy`, `Zcomp_lz4`, and `Zcomp_zstd`, then ran CPack's
DEB generator. It produced three plugin packages and their debug-symbol
packages. `dpkg-deb` confirmed the versioned `libzof-comp` dependency,
shared module, `LICENSE`, `NOTICE.txt`, and `UPSTREAM.md` in each plugin
package. A CMake consumer built against the extracted SDK loaded all
three installed-path plugins and round-tripped bytes through each.
