# Stage 5 · Initial architecture review

Two independent reviewers examined the [draft](design_draft.md), its
eight linked workspace files and three Arrow specifications. The
architecture reviewer also searched the checkout for reuse and found
no equivalent standalone Arrow library. No inputs were missing.

## Architecture

### Z1 · Major · Separate two kinds of backpressure

[Live follow](design_draft.md#live-follow), lines 114–116 and 134–139,
applies the same pause rule to both outputs. Pause a subscription when
its own queue fills. If a slow network peer exhausts transmit capacity,
[Z's slow receiver policy](../../../docs/io.md#slow-receivers) calls for
closing that connection. [Zi allocation](../../../zi/README.md#buffers-and-streams)
can fail immediately. A stalled peer must leave other exports running.

### Z2 · Major · Identify who receives the failure

[Live follow](design_draft.md#live-follow), lines 132–146, requires a
clean end and a report of both offsets. [Arrow IPC](https://arrow.apache.org/docs/format/Columnar.html#ipc-streaming-format)
allows an ordinary close to end a stream. A remote reader can accept the
last complete batch as the end. Define a local completion channel and
state what the transport promises the peer.

### Z3 · Nit · Identify the observable event

[Live follow](design_draft.md#live-follow), lines 140–146, observes
offsets after the first callback. Link to
[`DataFrame::inserted`](../../../zdf_db/src/ZdfDBRead.cc#L612). Indexed
followers may search again. Limit the claim to what a callback can reveal.

## Inventive catalyst

### I1 · Major advisory · A disconnect can look successful

[Live follow](design_draft.md#live-follow), steps 2 and 4. If the peer
must distinguish failure from completion, use a transport status with
the two offsets. A missing status leaves the outcome indeterminate.
Test disconnect between batches. This costs shutdown coordination and
requires a cooperating transport or wrapper.

### I2 · Major advisory · A rewind and a purge can cancel out

[Live follow](design_draft.md#live-follow), step 4. Suppose the next
expected offset is N. Pause and insert before the last delivered trade.
If a [purge](../../../zdf_db/README.md#retention-and-purge) then advances
the retained head to N, the [rewind](../../../zdf_db/src/ZdfDBRead.cc#L612)
and subsequent [clamp](../../../zdf_db/src/ZdfDBRead.cc#L575) can yield
exactly N, now containing the old row N − 1. A consecutive offset can
repeat a trade. This is a design scenario. A test must choose N at an
attainable block boundary after insertion.

Limit the guarantee to observable jumps if Zdf stays unchanged. A stronger
guarantee needs independent evidence of edits, such as the generation
discussed in the [goal](goal.md#6-asynchronous-api). That requires Zdf
cooperation and can trigger conservative restarts.
