# Packaging Z

After configuring Z on Linux, run `make pkg` from the checkout. It reads the
host distribution ID and its family from `os-release` and writes the finished
packages to `packages/` in the checkout.

| Linux family | Native recipe | Output |
| --- | --- | --- |
| [Debian and Ubuntu](debian/) | CPack DEB | Per-module runtime packages, tools, bundle metapackages, `zof-dev`, and debug symbols |
| [Arch](arch/) | makepkg with a generated PKGBUILD | `zof` SDK in `.pkg.tar.zst` format with the default makepkg compression |
| [Red Hat, Fedora and derivatives](redhat/) | CPack RPM using rpmbuild | `zof` SDK in RPM format |

`make pkg` uses the same native configuration selection as `make`. Set
`Z_BUILD_DIR` to select another build. Packaging compiles the selected
production components with the configured compiler in a separate Release tree
under `<selected-build>/pkg/<family>`, using the distribution's `/usr`
layout. Run the build on the distribution and architecture where the packages
will be installed. Dependencies used by the SDK must also be available on the
installation host at compatible versions. PostgreSQL server extensions use their
[separate PGXS install component](../zdb_pq/README.md#postgresql-type-extension).

The [Windows SDK ZIP](windows/), [Conan recipe](conan/), and
[contributor images](images/) have separate local build instructions.

## Release utilities

Install the Node.js packaging dependencies with
`pnpm --dir packaging install --frozen-lockfile --ignore-scripts` from the
checkout root. Use `npm --prefix packaging ci --ignore-scripts` when pnpm
is unavailable. [Source archive verification](../docs/build.md#source-archive-verification)
describes the archive commands and their host prerequisites. The PostgreSQL
verification command also uses Node.js and `xmllint` to check its CTest report.
