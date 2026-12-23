# Zf unit tests

`make test` runs the format, configuration, and metadata unit tests.
`ZfSkipTest` covers the shared accessor contract across formats. FlatBuffers
codec, reflection, and pooled I/O tests live in `../../zi/test`.

## Reflection, tuple ownership and record round trips

The native table cases run in the [Zdf unit suite](../../zdf/test/README.md).

`ZfVectorTest` and `ZfTupleTest` check nullable Boolean vectors alongside
numeric bytes, including typed access, runtime copies and schema defaults.
`ZfTupleTest` checks typed and runtime tuples, metadata reuse, inline nested
tuples and owned runtime vector elements. Counting heaps track allocations for
root and nested tuples separately through copy, clearing and teardown.
Invalid metadata and invalid vector element pointers are exercised in isolated
subprocesses. Each expected abort must be observed by the parent test.

`ZfVectorTest` exercises indexed assignment, append, gaps, read-only views,
whole-vector replacement and partial scans. Native and typed UDT fixtures
exercise contiguous element addresses and owned copies. `ZfStructTest`
checks whole-record round trips with default, compile-time and runtime
format settings, including nested values, delimiter matching and byte counts.
`ZtFmtTest` covers format projection and `ZfCSVTest` covers CSV syntax.

`ZfStructTest` also checks single and multiple inheritance, writes through
secondary-base descriptors, JSON round trips, tuple and key access, and
facet lookup with complete lists and selected Core fields. `ZfSkipTest`
checks inherited and supplied skipped metadata, dense active ordinals,
matcher misses and all-skipped facets. `ZfCBORTest` checks rendered field
lookup when CBOR and Core orders differ.

Run the focused checks from the checkout root, using the current configured
build directory in place of `build/clang-debug` as needed. Regenerate the
default target selection after using a Make entry point that selects a
subset of targets.

```sh
cmake -S . -B build/clang-debug
cmake --build build/clang-debug --target \
  ZuMArrayIterTest ZtFmtTest ZfStructTest ZfSkipTest ZfCBORTest ZfTupleTest ZfVectorTest ZfCSVTest
for test in ZuMArrayIterTest ZtFmtTest ZfStructTest ZfSkipTest ZfCBORTest ZfTupleTest ZfVectorTest ZfCSVTest; do
  zprove -- "build/clang-debug/bin/$test" || exit
done
make -C zf test
```

Run Memcheck on the three reflection executables with full leak checking.
The tuple test checks the expected abort subprocesses in the parent.
Keep Memcheck output in per-process logs and let the abort subprocesses
run natively after exec.

```sh
for test in ZfStructTest ZfTupleTest ZfVectorTest; do
  valgrind --error-exitcode=99 --leak-check=full --trace-children=no \
    --errors-for-leak-kinds=definite,indirect \
    --log-file="$test.%p.memcheck.log" "build/clang-debug/bin/$test" || exit
done
```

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
