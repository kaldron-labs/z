# Make install

`make install` uses the normal Make build selection and production
configuration. It invokes CMake's Ninja `install` target to build and install
the selected components. CMake uses the configured prefix and honors
`DESTDIR` for staging.
[Makefile](../../../Makefile) · [Make dispatcher](../../../scripts/cmake-make) · [Build guide](../../../docs/build.md)
