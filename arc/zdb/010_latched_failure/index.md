# Latched failure

2026-12-20 · Implemented

The [approved plan](plan.md) covers Zdb core, SQLite, PostgreSQL and the
memory store. Each store stops writes when it detects failure. Successful
stop completion clears the latches so the same handles can restart.

## Implementation and verification

### Core and memory store

The DB and memory store latch failure on their owning threads. The DB fences
replication, recovery, and startup write dispatch. The memory store rejects
queued and later writes across tables. Successful stop clears both latches
after draining pending callbacks. The application down callback runs once
and releases retained rows before a restart.

`build/zdb-saga-debug` passed `zdb-unit` and `zdb-integration`, including
`ZdbSagaTest` and `zdbsagareptest`. The focused change audit found no issues.
The multi-host election unit fixture drives the election callback with two
registered hosts and the listener disabled. The late-success unit fixture
checks that the DB latch prevents reactivation. It has no live next peer
for a wire-level acknowledgement assertion.

### SQLite

The store rejects writes before duplicate handling whenever its latch is set.
The commit-veto fixture verifies one error per request, rejection across a
second table and shard, one durable row after reopening, and a successful
write on the reopened handles.

`build/zdb-sl-debug` passed `zdb_sl-unit` and `zdb_sl-integration` on fresh
fixture files, including `ZdbSLTest`, `zdbsltest`, `zdbsagatest` and
`zdbslrepltest`. The first run used old fixture schemas, which were moved
aside. The crash fixture now checks the rollback it actually interrupts.
The close-error lifecycle check uses the core mock. A native SQLite
`sqlite3_close` error was not induced.

### PostgreSQL

Paired loop setup errors complete startup with the original diagnostic.
Runtime failures latch on the store thread. Terminal loss retires queued and
sent requests after result dispatch unwinds, so stop completes without
another server reply. The store discards queued notifications from older
runs. Metadata and table-open size queries require a valid binary result
before publishing a new observation.

`build/db-pq-native` passed `zdb_pq-unit` and `zdb_pq-integration` against an
isolated PostgreSQL 18.6 instance with the native extensions. The tests
covered the permission denial, retryable and terminal send outcomes,
unsent, sent, and journal-position writes, and same-handle restart.
The frontend libpq trace captured one Execute before loss and none after
detection. The trace measures emitted protocol commands. The shared
parameter-limit fixture separately checks rejection on a usable connection.
The wake fixture resumes the owner to drain the posted callback. A permanently
broken scheduler wake still has no delivery guarantee.
Five private PostgreSQL methods have visibility annotations for direct fixture
linkage. Store and application callers continue to use the existing interfaces.

### Final checks

| Existing build tree | Unit suite | Integration suite |
| --- | --- | --- |
| `build/zdb-saga-debug` | `zdb-unit` passed | `zdb-integration` passed |
| `build/zdb-sl-debug` | `zdb_sl-unit` passed | `zdb_sl-integration` passed |
| `build/db-pq-native` | `zdb_pq-unit` passed | `zdb_pq-integration` passed |

The final CTest run used `--output-on-failure` and recorded zero failed or
skipped suites. The Zdb example and the configured SQLite tree's `Zdf`
dependent rebuilt successfully. Both SQL saga suites checked the two independent
parameter-size errors, one callback for the subsequent rejection in each run,
and a successful saga after reopen.

`git diff --check` passed. The scoped `zverify --json --change HEAD` run
reported 93 findings in unchanged source and included headers. None overlapped
changed lines and there were no verifier errors.

Valgrind 3.26 Memcheck reported zero errors and zero definitely, indirectly,
or possibly lost bytes in `ZdbSagaTest`, `zdbsltest`, the SQLite
`zdbsagatest`, `zdbpqtest`, and `zdbpqsagatest`. The first
`zdbpqsagatest` Memcheck run hit its 200-second outer timeout during batch
recovery. The successful rerun used a fresh database and a longer deadline.

## Review record

The [plan review](verify_plan.md) covers thread ownership and test coverage.
The [backend reopen evaluation](reopen.md) explains when stop completion
allows the same handles to restart.

[Final plan verification](final_verification.md) covers startup notification,
close errors and rejected writes. Replication position changes are out of scope.

[Implementation readiness review](implementation_readiness_report.md)
records the independent findings. The [annotated report](goldfish_review_report.md)
records the final disposition of all 13 findings. No review decisions remain open.
