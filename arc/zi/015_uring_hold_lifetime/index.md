# uring hold lifetime


## Sessions

- [2026-11-04 14-58-55](../../../transcripts/rollout-2026-11-04T14-58-55-01a1a711-f802-7001-b26a-4d65e10697ec.jsonl) — Explain uringHold in ZiMultiplex. `uringHold()` is a connection teardown barrier: it increments `m_uringPending` so the connection cannot finish disconnecting while asynchronous work still refers to it. It lives on `ZiConnection` in ZiMultiplex.hh. The counter covers three kinds of outstanding work: - Submitted I/O, including requests queued before reaching the kernel. - Cancellation requests, which have their own completion, separate from the original operation. - Waiters for receive buffers or transmit credits, which retain raw connection pointers even without a kernel request. Those holds last until the work is fully retired.
