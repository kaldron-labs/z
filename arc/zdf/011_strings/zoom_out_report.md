# Stage 5 · Initial architecture review

All six findings from the initial review of the [plan](plan.md) are closed.
The author closed the original recovery blocker (Z1) by confirming the
Zdb ordering guarantee. The integer codec, block splicing, grouped queries
and projection path already fit the stated goal.

Two independent reviewers read the full plan and inspected the 19 linked
files. Both also consulted the [phase goal](goal.md) and searched the
checkout to check the proposed reuse and storage guarantees. The cases
below are design checks. No fault injection or runtime tests were run.

## Z1 · Closed · Dictionary recovery order

The architecture reviewer rated this a blocker and the inventive catalyst
rated it a major advisory finding. Both assumed a later block could
survive recovery after the final dictionary entry it references was lost.
On that assumption, a new append could reuse the missing code and change
the meaning of a historical row.

The author confirmed that Zdb replicates and stores serially, ruling out
that recovery sequence. Zdf submits each new entry before any block that
references it. Keep the [storage boundary](plan.md#storage-boundary-and-rollout)
and the planned submission-order checks. Z1 requires no extra recovery
scan, watermark or change to the plan.

## Z2 · Closed · Individual label size

The author confirmed that write failures for oversized, invalid or
corrupt fields follow the usual error handling, logging and callbacks.
Zdf checks the [configured dictionary limits](plan.md#application-configuration).
It needs no separate per-label ceiling, message sizing check or Zdb API
change. A locally rejected dictionary insert never publishes a code.

## Z3 · Closed · Duplicate series instances

Each series owns its dictionary. A [component reference](../../../zdf_db/src/ZdfDBTable.hh#L105)
can outlive the dataframe. The reported conflict requires reopening the
frame in a way that creates a second live instance of the same series.
The author confirmed that this violates the [Zdf caller contract](../../../zdf_db/README.md#opening-a-table).
Sharing the active frame remains valid. No additional guard is required.

## Z4 · Closed as out of scope · Decimal validation

The author excluded changes to decimal validation. Mixed frames keep
the [existing write contract](../../../zdf_db/README.md#writing-rows).
A decimal write can fail after an earlier column advances. String support
adds no decimal staging or preflight check.

## Z5 · Closed · Remove the pending-open queue

The author confirmed that racing creation of the same name violates
the [standalone series contract](../../../zdf_db/README.md#standalone-columns).
[Handoff 1](plan.md#1-write-and-reopen-a-bounded-standalone-series)
uses the existing standalone find or create path. Callers share the
returned series reference and release it before reopening the series.

## Z6 · Closed · Hash ownership and borrowed views

The [dictionary](plan.md#persisted-representation-and-ownership) uses an
intrusive `ZmHash`. Each node owns the label and holds its code. A
`ZtArray<ZuCSpan>` indexed by code borrows the text directly. This lets
the decoder copy a view without following a node pointer. The hash
[relinks nodes on resize](../../../zm/src/ZmHash.hh#L1213), so views of
short inline strings remain valid as both indexes grow.
