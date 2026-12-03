# Errors, framework APIs, and loadable modules

## Error representation

- Red Flag: at `ze` and above, an error is returned, stored, or propagated as a
  plain string, including string return values, mutable string-reference or
  pointer output parameters, error-string members, and string error results in
  callbacks. `ZeString` and named string heaps do not exempt this pattern.
  Problem: formatting discards structured error identity and provenance, and
  callers cannot propagate or inspect the original error.
  Fix: follow [Errors and events](../../../docs/framework.md#errors-and-events). Higher-level
  functions used only for startup initialization/configuration may throw
  `ZeException`. Fallible functions callable during steady operation return
  `ZuUnion<T, ZeException>` (or `ZuUnion<void, ZeException>`) instead of throwing;
  low-level OS wrappers may use a `ZeError`
  output parameter. Preserve typed `ZeEvent`-derived events or type-erased
  `ZeException` through callbacks and retained state. Capture original OS
  errors as `ZeError` instead of transporting `strerror()` output.
- Permitted use: `ZeString` captures owned message text inside a structured
  event or logging lambda, such as
  `ZeLOG(..., ([text = ZeString(message)](auto &s) { s << text; }));`.
  Final logging/presentation may format a structured error. Such text is a
  payload or rendered presentation, not an error contract; do not flag it
  merely because it contains an error message.

## Framework fit
- Red Flag: using `ZuString` or the `_z` suffix for text consumed solely at run time.
  Problem: this introduces a structural compile-time string type into an ordinary
  run-time operation.
  Fix: use a plain literal, such as `name == "_loop"`, or a named character
  array and the appropriate span. Preserve byte lengths for binary data.
  Pass a span when a `ZtString` must copy the bytes into writable storage.
- Red Flag: reimplementing lower-level Z Framework capabilities.
  Problem: duplicate code misses established semantics, optimizations, and maintenance paths.
  Fix: use the existing foundational libraries: `zu`, `zm`, `zt`, `zf`, `ze`, `zi`
- Red Flag: direct use of `__atomic_*` builtins where `ZmAtomic` can represent
  the storage and provide the required atomic operation and memory ordering.
  Problem: direct calls bypass the framework's platform-specific implementations.
  Fix: use `ZmAtomic` and preserve the required memory ordering. Allow direct
  builtins in the `ZmAtomic` implementation or where an external storage layout
  or required atomic semantics prevent using `ZmAtomic`.
- Amber Flag: direct use of `FILE`, `syslog`, etc.
  Problem: it bypasses Z I/O and logging conventions.
  Fix: use `ZiFile`, `ZiLog`, etc.
- Amber Flag: `*printf` varargs formatting.
  Problem: varargs are weakly typed and bypass Z formatting conventions.
  Fix: use Z framework types with `<<`, `ZuBox`, and `ZuFmt`.
- Amber Flag: separate `bool` flags for unset, uninitialized, or null state.
  Problem: extra flags can diverge from the value they describe.
  Fix: use sentinel values.

## Dynamic modules
- Red Flag: a loadable Z component that does not use the canonical `ZiModule`
  factory/interface pattern.
  Fix: use the `ZiModule` contract under “Leveraging Key Z Framework
  Capabilities”.
- Red Flag: unloading a dynamically loaded Z component after its factory has
  returned an object or registered callbacks.
  Fix: leave it resident through process teardown; unload only before invoking
  the factory.
