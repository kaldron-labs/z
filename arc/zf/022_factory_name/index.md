# Runtime tuple factory name

`ZfFactory` builds runtime tuple schemas and owns their registered metadata.
The factory is declared in [ZfTuple.hh](../../../zf/src/ZfTuple.hh).
Tests and documentation use the new name.

`make -C zf test` passed all 421 reported tests, and the production
rebuild passed. Memcheck reported zero errors and zero definite or
indirect leaks for `ZfTupleTest`. The shared library exports
`ZfFactory::finish()`.
