# Arch Linux packages

Run `make pkg` as an ordinary user in a configured checkout with `base-devel`
and the selected SDK dependencies installed. For components using Zm, install
the `libck` package for Concurrency Kit. [Arch User Repository recipe](https://aur.archlinux.org/packages/libck)

CMake generates a [PKGBUILD](PKGBUILD.in) for the selected production components.
makepkg stages the headers, libraries, build metadata, and any selected programs
and plugins into the `zof` package. The local makepkg configuration controls
compression and debug package generation. Install the resulting package with
`pacman -U packages/zof-<version>-<revision>-<arch>.pkg.tar.zst`.
