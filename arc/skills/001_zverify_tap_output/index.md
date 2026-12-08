# TAP output and file scheduling for zverify

`zverify` uses the `zprove` formatter, TAP parser, and scheduler. It uses the
console formatter for a terminal and the file formatter for redirected output.
The same timing palette, progress controls, and formatter options apply.
[Verifier usage](../../../docs/dependencies.md#repository-verification)

Each file emits one assertion for every rule in its catalog. C++ files plan
27 assertions, documentation files plan 7, and skill files plan 16. The
standalone TAP stream groups these plans into file subtests. A suggestion for
manual review is a `TODO` and an uncovered check is a `SKIP`.
[Check catalog](../000_new_environment/plan.md#check-catalog)

The run plan is written before preparation. It reserves one result for
related paths whose findings may surface during verification. The terminal
shows each file's catalog count from the moment that file starts.

GNU Global indexing and Clang AST preparation complete before the file
workers begin. `--jobs` sets the maximum number of concurrent file workers.
`--rules` controls which file sets can overlap. Cross-file findings are
collected before the final reports so each assertion reflects all evidence
for its file. [Regression tests](../../../tools/zverify/test/report-test)

Valid cached ASTs provide dependency and lookup data during preparation.
Workers decode each AST once for verification. The progress display reserves
space for the full `AST` label when Clang runs. A compatible tag database is
updated with `global -u`. [Cache and tag update tests](https://github.com/kaldron-labs/z/blob/4a4c83eef7eb8287135e5d58ce49385c681ef3de/tools/zverify/test/ast-test)

AST generation uses the same job limit and scheduling rules as verification.
Each AST worker reads Clang's output directly and caches the compressed
projection. A cold run for `zi/src/ZiEventLoop.cc` produced 1.78 GB of raw JSON
and a 23 MB compressed cache entry on Linux.

C++ verification starts with the selected files and follows their forward
dependencies in Z. A selected translation unit supplies its included headers'
ASTs. Selected headers left uncovered are parsed directly in a second batch.
Concurrent preparation shows completed AST jobs over the current batch's
generation jobs. Cache hits do not enter the batch count.
