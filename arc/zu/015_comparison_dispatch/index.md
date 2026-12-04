# Comparison dispatch simplification

[`ZuCmp_NonPrimitive::cmp`](../../../zu/src/ZuCmp.hh) uses two template
parameters. The old third parameter default resolved to `void` for both
true and false detector results. The function still prefers `cmp()`, then
`<=>`, then the `>` and `<` fallback.

Four focused tests passed in debug and under AddressSanitizer. A compile-time
probe exercised all three branches, including precedence when both `cmp()`
and `<=>` are available. The verifier cleared the header's line-width finding.
Valgrind reproduced the existing ZuCmpTest uninitialized-value warnings and
the same four ZuBoxTest long-double assertion failures as the baseline.
