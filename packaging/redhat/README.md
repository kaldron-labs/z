# Red Hat family RPMs

Run `make pkg` in a configured checkout with `rpm-build`, CPack, and the
selected SDK dependencies installed. The [RPM recipe](RedHat.cmake) generates
a native spec and invokes rpmbuild. The `zof` RPM contains the selected
libraries, headers, CMake and pkg-config metadata, programs, and plugins.
RPM records shared-library requirements and the recipe adds the development
dependencies needed by consumers. Install it with
`dnf install ./packages/zof-<version>-<release>.<arch>.rpm`.
