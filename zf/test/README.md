# Zf unit tests

`make test` runs the format, configuration, and metadata unit tests.
`ZfSkipTest` covers the shared accessor contract across formats. FlatBuffers
codec, reflection, and pooled I/O tests live in `../../zi/test`.

## Tuple schemas

`ZfTupleTest` checks typed tuples and facets, runtime scalar fields, enum and
flags maps, empty schemas and invalid builder calls. It also checks that nested
tuples live inline, own their copied values and release their buffers when the
outer tuple is freed.

Run `cmake --build build/clang-debug --target ZfTupleTest` followed by
`build/clang-debug/bin/ZfTupleTest` for this test alone.

## XML adapter

`ZfXMLTest` exercises the public buffer and sink API, including field
locations and selection, namespace identity, collections, exact fragments,
embedded JSON, and borrowed and owning destinations.

`ZvXMLTest` uses the synthetic [schema fixture](../../zv/test/schema-fixture.xml)
included in the source tree. The test substitutes namespace prefixes,
checks the order of field, group, and data declarations and their qualified
attributes, then saves and reopens the mapped schema using `ZiFile`.
The fixture runs offline.

From the repository root, run `make -C zf test` and `make -C zv test` for the
respective modules. In a configured build directory, build the focused
targets with `cmake --build . --target ZfXMLTest ZvXMLTest` and run
`bin/ZfXMLTest` and `bin/ZvXMLTest`.
