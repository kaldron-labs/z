# GNU Global directory exclusions

The [tag hook](../../../scripts/gtags-hook) skips the directory names listed
in the [scripts guide](../../../scripts/README.md) at every depth. It retains
the existing exclusions for `build` and `review_context`.

A temporary tree confirmed that both root and nested exclusions work and
that `builder` remains searchable. The checkout scan returned 1,826 paths
with no excluded directories.
