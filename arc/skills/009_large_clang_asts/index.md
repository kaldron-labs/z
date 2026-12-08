# Handle large Clang ASTs

Large Zf test translation units hit Node's string-size limit while encoding the
filtered AST for the cache. Re-encoding the recovered ZfCfTest AST with the
former JSON encoder reproduced the error. The verifier projects the Clang
dump as it reads each declaration and its children, resolving elided file
locations in Clang's traversal order.
The projected tree is serialized as binary before compression, avoiding a
single JSON string for the cache entry. The cache key includes the Node
serialization version. [AST reader and cache](https://github.com/kaldron-labs/z/blob/4a4c83eef7eb8287135e5d58ce49385c681ef3de/tools/zverify/ast)

The span check recognizes the declared type at the start of Clang's type
spelling. Span arguments in member-function pointer types no longer trigger
the constexpr span finding exposed by the larger Zf test scans.
[C++ checks](../../../tools/zverify/cpp)

All 56 verifier tests passed, including nested AST projection and cache reuse.
