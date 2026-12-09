# XML integration verification

The focused XML tests drive the installed-style public header. The
in-memory suite covers mapping cases 1–17, property precedence, filtered
operations, lifetime, scalar formatting, raw fragments, and embedded JSON.
The file-backed suite loads the original synthetic schema through `ZiFile`,
changes its namespace prefixes, checks the mapped message and group
declarations, saves through a file sink, and reopens the emitted bytes.

`xmllint` accepted the file emitted by the synthetic fixture test.
ElementTree independently checked the root namespace URI, the order of its
four messages and the mixed field, group, and data declarations, and the
unqualified `type="reading"` and qualified `fmt:format="celsius"` attributes.
The [writer verification](writer-verification.md) records independent parser
checks for attribute tabs, text carriage returns, CDATA splitting, and
indentation around mixed content.

A separate smoke test exercised `ctor`, `alloc`, and `new_` with
constructor indices in a different order from the facet. The lifetime
example in the module README also compiled and ran against the configured
library.

The change-scoped source verifier returned status 0. Its two review
diagnostics identify existing friend accesses in
[ZmAtomic.hh](../../../zm/src/ZmAtomic.hh:391). It reported no findings in
the changed XML sources or tests. `git diff --check` passed.

## Configured Clang debug build

- `make` completed all 380 production build steps.
- `make -C zf test` passed 14 files and 374 tests, including the final
  configured `ZfXMLTest`.
- `make -C zv test` passed four files and 39 tests with the synthetic
  schema fixture.
- `make test` passed all 31 enabled module suites.
- Direct runs of `bin/ZfXMLTest` and `bin/ZvXMLTest` passed.
- Valgrind Memcheck on the configured `bin/ZfXMLTest` reported zero errors
  and zero definitely, indirectly, or possibly lost bytes.

Ninja repeatedly reported a truncated dependency log and rebuilt unchanged
objects. The first repository-wide run was stopped during that rebuild.
The logs were backed up, and `ninja -t recompact` repaired the active
dependency log before retrying with the same build configuration.
