# SQLite field metadata

Moved the reflected field view, type, storage, fixed size and alignment from
`FieldInfo` directly into [XField](../../../zdb_sl/src/ZdbSL.hh).
[SQLite binding and reconstruction](../../../zdb_sl/src/ZdbSL.cc) now use
the same descriptor. Key and update references still point into the row array.

Reviewed the diff and checked for stale member accesses. Build and tests deferred.
