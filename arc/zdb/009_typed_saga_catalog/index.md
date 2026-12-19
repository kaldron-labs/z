# Typed saga catalog

2026-12-19

[Startup reconciliation](../../../zdb/src/ZdbSaga.cc) uses a private
`SagaTypeTable` for `saga_type`. [SagaCatalog](../../../zdb/src/ZdbSaga.hh)
tracks validation and pagination without owning a store handle or assigning
update numbers.

The [table lifecycle](../../../zdb/src/Zdb.cc) opens and closes the catalog
on shard zero. The catalog stays outside the replicated table registry.
[Typed scans and local inserts](../../../zdb/src/Zdb.hh) report errors to
startup and wait for each write acknowledgement before advancing. Ordinary
scans keep their existing failover behavior.

[Startup tests](../../../zdb/test/ZdbSagaTest.cc) inject a failed catalog
scan and a failed first write. Both must prevent activation and allow a
subsequent start on the same database.
