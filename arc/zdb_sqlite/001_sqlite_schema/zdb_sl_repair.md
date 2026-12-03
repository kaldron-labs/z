# Align SQLite index evolution with PostgreSQL

## Objective and scope

Align `zdb_sqlite` with `zdb_pq` for opening existing application tables after
index declarations change. Preserve row data, encoding validation, asynchronous
store behavior, and transactional schema setup. This repair concerns index
evolution and validation, not general column migration or backend durability.

No implementation changes have been made by this plan.

## Current behavior and reference

- `zdb_pq/src/ZdbPQ.cc`: `mkTable_send` / `mkTable_rcvd` validate columns;
  `mkIndices_rcvd` gathers missing expected indices and `mkIndices_send` creates
  them. Unknown index names are ignored. Existing expected indices must match
  their declared definition.
- `zdb_sqlite/src/ZdbSL.cc`: table opening already creates missing physical
  indices inside a transaction, but the `zdbsl_schema` comparison also requires
  field `keys`, `grp`, and `descend` metadata to match the original declaration.
  Adding a logical index therefore fails even if its physical creation succeeds;
  the transaction rolls back. `PRAGMA index_list` validation also rejects every
  index name outside the expected set.

Both backends reject incompatible existing expected indices. Preserve that
behavior; do not silently drop or rebuild an index with a conflicting definition.

## Required behavior

| Existing database / application change | Required result |
| --- | --- |
| New registered table | Create table and declared indices |
| Missing physical index, unchanged declaration | Recreate index |
| New secondary key on existing compatible columns, unused expected index name | Create index and open successfully |
| Existing expected index has incompatible columns, order, direction, or uniqueness | Fail open |
| Extra index with a name outside the expected set | Ignore for validation; retain it |
| Application stops declaring a secondary index | Retain the physical index as an extra; open if remaining expectations match |
| Removed key ID is reused while its old physical index remains | Validate that expected name; fail if incompatible |
| Incompatible row fields, storage classes, or encoding | Fail without migrating row data |

Index IDs and generated names remain significant. Adding a key must not
accidentally renumber existing keys. Extra constraints can still reject writes;
ignoring an extra index during validation does not disable its SQL semantics.

## Implementation steps

1. **Establish the exact validation boundary.**
   Read applicable repository C++/style guidance before edits. Trace SQLite's
   logical metadata consumers and field/key extraction, and PostgreSQL's
   `matchIndex` checks. Separate row decoding/storage properties from query and
   index declarations. Check whether index-related bits also occur in `props`;
   do not simply stop validating all field properties. Preserve the internal
   recovery index and primary-key uniqueness requirements.

2. **Allow compatible logical index changes.**
   Remove historical key membership, grouping, and direction equality as an
   independent veto on opening an otherwise compatible table. Validate current
   expected physical indices against current declarations instead. Retain
   validation of field identity, type, encoding, and storage representation.
   Keep the existing metadata table shape: reconcile index-related metadata to
   the accepted declaration inside the same open transaction, after validation,
   so inspection reflects the current schema. Do not rewrite row data or add a
   second schema registry. Confirm that no reader relies on the old metadata
   before implementing this reconciliation.

3. **Permit extra physical indices.**
   Skip unknown names in the `PRAGMA index_list` traversal, matching PostgreSQL.
   Continue validating every expected index's presence, uniqueness, key columns,
   and direction through the existing indexed lookup and `index_xinfo` checks.
   Keep SQLite-specific representation checks needed for correct queries; do
   not broaden this task into accepting arbitrary expression or partial indices
   under expected names.

4. **Preserve failure atomicity.**
   Keep missing-index creation, metadata reconciliation, and validation within
   the existing transaction. Any mismatch or creation failure must roll back
   both new indices and metadata changes. Reopening the original valid schema
   after a rejected change must still work.

## Verification

Add persistence scenarios to the SQLite integration suite, using disposable
databases and the existing TAP/lifecycle infrastructure. Inspect the current
schema fixtures before choosing a file; use `itest` for close/reopen and SQL DDL
scenarios rather than adding persistence work to isolated unit tests.

Cover each row of the required-behavior table, including:

- Create rows under schema A, close, reopen with schema B adding a secondary
  key, then verify indexed find/select and insert/update/delete through that key.
- Reopen B again to prove idempotence and metadata consistency.
- Add an unrelated ordinary index and verify it survives open and close.
- Remove a declared secondary key, then reintroduce it unchanged; verify reuse.
- Exercise incompatible expected-index uniqueness, column order, and mixed
  sort direction; retain existing malformed-schema rejection cases.
- Combine a missing index with another incompatible expected index; verify
  failed open leaves neither a newly created index nor rewritten metadata.
- Verify primary-key conflicts, recovery metadata, and stored rows remain
  protected after relaxing logical key metadata checks.

Run equivalent new-index and extra-index scenarios against PostgreSQL to confirm
the reference behavior rather than relying only on source inspection. Reuse its
existing integration setup and disposable database conventions; do not alter
PostgreSQL behavior to accommodate SQLite.

Build libraries before dependents with `make -j8`, then build and run the relevant
`zdb_sqlite/test` and `zdb_sqlite/itest` targets. Build/run affected PostgreSQL
integration targets with their documented module, connection, and extension
setup. Run existing SQLite saga/restart/replication coverage to check that schema
opening changes have not affected recovery. Complete the repository-required
Clang sanitizer/leak and Valgrind checks, using `libtool exec` for source-tree
binaries. Record commands, configurations, results, and any unavailable checks.

## Documentation and acceptance

Update `zdb/README.md` and `zdb_sqlite/README.md` together: distinguish creating a
missing/new index from changing an incompatible existing expected index, document
extra-index handling, and state that column/encoding migrations remain external.
Update relevant integration-test instructions for any added entry points.

The repair is complete when the behavior matrix is verified, rejected changes
leave the database intact, existing recovery tests pass, and both READMEs describe
the demonstrated behavior. Keep all unrelated working-tree edits intact.
