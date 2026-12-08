# Add make distclean

`make distclean` removes the selected native Ninja build tree and clears its
recorded selection. The target uses the same build selection as `make clean`
and validates the configured source and build paths before removing the tree.
[Build guide](../../../docs/build.md)

An isolated CMake/Ninja fixture verified that `make clean` retained the
configuration, `distclean` removed a selected or explicitly named build,
and repeated cleanup succeeded after the last build was gone. The fixture
also verified that cleanup rejected a copied cache and a source-tree
directory outside the build paths.
