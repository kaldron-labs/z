# Phase 014 · Initial zoom out

Stage 5 reviewed the entire [plan](plan.md) with its 23 linked workspace files.
Two independent reviewers found related gaps in the lifetime of direct values.

## Architecture and reuse

### Z1 · Major · A retained tail can change under a reader

[Read ownership](plan.md#read-ownership) allows a raw read to borrow the
original block. [Tail resume](plan.md#tail-resume-and-offline-edits) separates
the working buffer, but the save still updates a
[mutable payload](../../../zdf_db/src/ZdfDBColumn.hh#L1529). A strong reference
keeps an object alive while its bytes can change. Give readers stable raw
storage independent of the mutable persistence record. Keep a result through
a compressing append and writer stop and check the old bytes.

### Z2 · Major · Restrict the generic series API

[Step 2](plan.md#2-deliver-standalone-direct-series-with-optional-compression)
exposes direct aliases. [Series::readVec](../../../zdf_db/src/ZdfDBColumn.hh#L726)
accumulates values, stops the reader and passes only the vector. A span can
outlive the decoded block it references. Exclude this adapter for direct
types and use the owner-bearing bulk read. Constrain numeric search at the
same boundary.

### Z3 · Nit · Keep one owned copy per insertion

[Step 2](plan.md#2-deliver-standalone-direct-series-with-optional-compression)
and [step 3](plan.md#3-bind-direct-fields-to-dataframe-tuples) both request
owned input. The [frame edit callback](../../../zdf_db/src/ZdfDBTable.cc#L828)
already retains the edit. Let a component use that storage through completion.
Copy at standalone entry when the caller cannot supply the lifetime.

## Inventive catalyst

### I1 · Major · Decoder and writer can point into different buffers

[Tail resume](plan.md#tail-resume-and-offline-edits) permits a separate
working buffer. [Reader::drain](../../../zdf_db/src/ZdfDBColumn.hh#L2044)
extends the current decoder to an end pointer obtained from the active
encoder. Check that both refer to the same allocation. On replacement,
bind the decoder to the new backing at the next logical offset. Preserve
the old backing for existing results. This adds an identity check, a
bounded rescan and temporary retention of two buffers. Test a follower
caught up before writer acquisition, then append, seal and resume.

### I2 · Major · Bulk adapters can outlive borrowed callbacks

[Read ownership](plan.md#read-ownership) retains blocks per result.
[readVec](../../../zdf_db/src/ZdfDBColumn.hh#L726) has no such result. Exclude
the adapter on both direct types and verify the restriction at compile time.
Callers then supply span slots and keep the returned range alive. This
costs some convenience and avoids copying each value.

### I3 · Nit · Prepare replacement blocks before moving successors

[Offline insertion](plan.md#offline-insertion) moves successors tail first.
The [existing edit path](../../../zdf_db/src/ZdfDBColumn.hh#L1115) moves them
before replacement. Encode the at-most-three ordinary splice outputs before
moving the first successor so a conversion error can exit without mutation.
This retains up to three payloads and can waste work if a move fails.
Storage failures still need the existing invalidation policy.
