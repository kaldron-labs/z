# Zrest naming execution

Destinations were searched in all Zrest C++ roles before editing; no existing
declaration collided with the applied targets. Bound uses were updated with
identifier-token edits preserving literals and comments.

| Original | Disposition and owning contract |
| --- | --- |
| `StreamResBuilder_` | Applied `StreamResBuilder` to the itest response builder and queue type arguments. There is no public alias/wrapper of that name; the response queue is `StreamResQ`. |
| `cancelBatch_` | Applied `cancelBatch` to the server's bounded session-cancellation worker and repeat posts. It handles both session disconnects and stop cancellation; it is a reusable scan action, rather than a fixed stage of one stop sequence. |
| `decodeBody_` | Applied `decodeBody` to client and server body decoders. `body`/`finishBody` assemble input and invoke decoding; no separate wrapping decode API. |
| `failLocked_` | Retained. `SSEProducer::fail_` acquires `m_admit` and calls `failLocked_`; `emit` calls it with that lock already held. This is the wrapped locked implementation. |
| `issuePair_` | Applied `issuePair` to example App token-pair construction and its call sites; no wrapper. |
| `lineLengths_` | Applied `lineLengths` to SSEProducer's standalone line-bound calculation. |
| `redirectError_` | Applied `redirectError` to example App redirect response construction; no wrapper. |
| `releaseView_` | No current owning declaration: Input now retains its entity through `ZmRef<ZiIOBuf> m_body`; `reset` clears that owning reference. The former view-release operation is absent from the current storage implementation. |
| `sseDone_` | Applied `sseDone` to the client static SSE completion adapter and bound invocation. |
| `sseEvent_` | Applied `sseEvent` to the client static SSE event adapter and bound invocation. |
| `storageMemory_` | No current owning declaration: Input uses a `Zi::IOBufBuiltin` allocator and the owning `m_body` reference, rather than the former storage-memory operation. |

Renamed `itest/ZrestITestPorts.hh` to `itest/zrestitestports.hh`, including guard,
includes, distribution input and README references. Phase 10 verification pending.
