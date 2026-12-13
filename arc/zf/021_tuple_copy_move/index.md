# Tuple copy and move

`ZfAnySchema` dispatches copying and moving through its `CopyFn` and
`MoveFn` callbacks. Compiled schemas use the concrete C++ operations.
Runtime schemas copy owned values and transfer ownership on moves.
Assignment through the erased tuple interface requires matching schemas.
Compiled schema callbacks use Zu traits to select supported construction
and assignment operations. [Zu type traits](../../../zu/src/ZuLib.hh)

The schema's `copy()` and `move()` overloads construct in fresh heap or
caller-provided storage. `ZfScratch`, `ZfScratchCp`, and `ZfScratchMv`
construct in aligned stack storage. Scratch objects use schema finalization
through a guard owned by the scratch handle at scope exit. Concrete schema
types give the handle pointer access to their objects. Inline children
retain their schema-defined offsets. A moved-from tuple retains its schema
and remains valid for assignment and destruction.

[Tuple implementation](../../../zf/src/ZfTuple.cc)

`make -C zf test` passed all 15 executables and 421 reported tests.
`ZfTupleTest` checks heap and stack construction, aligned scratch
storage, scope-exit finalization, ownership transfer, and mismatched
schemas. Memcheck reported zero errors and zero definite or indirect
leaks. The production dependent rebuild passed with `make` after the
schema callback changes.
