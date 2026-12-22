# 013 · Raw string literals

The [C++ guideline](../../../docs/cpp.md#constant-literals) requires regular
string literals. The [source scanner](../../../tools/zverify/source) records
the opening offsets of raw strings before masking their contents. The
[C++ verifier](../../../tools/zverify/cpp) reports `raw_string_literal`
at each offset, including inside macros and inactive branches.

[Regression tests](../../../tools/zverify/test/cpp-test) cover encoding
prefixes, custom delimiters, multiline strings, comments and suppression.
The [price example](../../../zmq/example/prices.hh) escapes the quotes around
the network address.
