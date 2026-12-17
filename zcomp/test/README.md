# Zcomp unit tests

Select `Z_TEST_MODULES=zcomp`. Build `zcomp-unit-tests` and run
`ctest -R '^zcomp-unit$' --output-on-failure` from the configured build
directory. Each test builds the corresponding plugin sources with the
plugin's compiler definitions and calls its factory directly.

The suites check bounds, exact and oversized destinations, capacity
failures and retry, input preservation, unaligned spans, destination
guards, empty and multi-block payloads, malformed lengths, truncation
and complete input consumption. The Snappy vectors also check raw
representations at the length and fragment boundaries.
