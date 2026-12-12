# BFBS lifetime during open

[Ordinary tables](../../../zdb/src/Zdb.cc) and the [saga catalog](../../../zdb/src/ZdbSaga.cc)
generate BFBS for each open attempt. Moving the buffer into the completion
callback keeps the borrowed view stable while the store binds its fields.
The [store contract](../../../zdb/src/ZdbStore.hh) ends the borrow when the
callback starts. The callback releases the buffer before forwarding either
a successful result or an error.

The [shared fixture](../../../zdb/test/ZdbRepairTest.hh) overwrites and
releases the BFBS after each open, including reopen, before using the table.
Reviewed ownership and checked the diff. Build and tests deferred by request.
