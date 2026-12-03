# Ztls implementation-readiness review

**Verdict.** The repair plan is ready for implementation. Findings 1, 3, 4 and 9 were withdrawn. The remaining findings have implementation instructions or acceptance checks in the finalized plan. This disposition records document review. Build and runtime verification are implementation work.

**Interface decision.** Certificate chains, ALPN offers and certificate-compression IDs have 16 builtin slots and grow on their named heaps. Cipher-suite lists use the same growable container pattern with their own builtin size. Each owning list tracks its length. Ztls passes typed spans through its exported declarations, handshake properties, callbacks and provider implementations. Zquic, examples and fixtures migrate with those interfaces. Convert a span to raw arguments at the call to a third-party API that requires them. Verify growth by making entry 17 observable to the consumer. [Repair plan](ztls_repair.md#inline-storage-and-growth-for-certificates-and-offers)

**Scope.** Three fresh-context reviewers examined the detailed implementation plan. This report incorporates the author’s subsequent decisions. Code changes and runtime verification belong to implementation. [Detailed implementation plan](ztls_repair.md#detailed-implementation-plan)

## Reassessed findings

Finding 1 · **readiness-1-1 · Step 1 · Fatal event-loop registration failure.** The review originally required an independent way to finish the handshake job after registration failure. That requirement assumed recoverability and is withdrawn. Failure to add a handle to a running event loop is fatal on both Windows and Linux. Process that failure asynchronously in the posted registration operation. Rx must never wait for a boolean result. Preserve the originating diagnostic, including any available native error code. The current Ztls wrapper silently returns false when the loop has not started. The author clarified that calling registration in that state is a fatal application programming error. Report that lifecycle violation at the wrapper. If the configured fatal handler returns, specify the ownership of any pending job during failure handling. The normal readiness and retirement work in finding 2 remains applicable to successful registrations. [Registration](../../../zi/src/ZiEventLoop.cc#L348) · [Failure dispatch](../../../zi/src/ZiEventLoop.cc#L624) · [Ztls handler and wrapper](../../../ztls/src/Ztls.hh#L2049)

Finding 3 · **readiness-1-2 · Withdrawn · Application callback budget.** The review inferred a scheduling problem from repeated calls to `process()`. The audit identified no workload demonstrating a transport dispatch problem that warrants a callback budget. The repair plan drops the budget, continuation and associated test.

Finding 4 · **codebase-1-2 · Withdrawn · Shutdown registry traversal.** The proposed cursor was needed only to split the walk across Rx turns. The server drains accepted-connection notifications before walking the registry once and issuing disconnects. The author rejected batching. [Server stop](../../../ztls/src/Ztls.hh#L2673)

Finding 5 · **codebase-1-3 · Resolved in plan · Structured TLS errors.** The author chose the framework error convention for the transport and bignum callers. Remove the exported formatter and wrapper. Preserve the original code and any operation-local provider detail in the event before posting or deferred rendering. Verify error identity across threads. The former truncation requirements are withdrawn. [Framework guidance](../../docs/FRAMEWORK.md#errors-and-events) · [Repair plan](ztls_repair.md#errors-and-credentials)

**Finding 12 · style-1-2 · Resolved in plan.** Step 1 now specifies a single decrement after all registration and job callbacks for the operation finish.

Finding 7 · **readiness-1-4 · Resolved in plan · Rx and Tx telemetry count application payload.** All four byte and buffer counters are plain `uint64_t`, grouped by writer. Count application plaintext at Rx delivery to the stream and Tx packetization. Control traffic contributes zero. Approximate reads, including count/byte pairs observed at different instants, are sufficient. [Packet sink](../../../ztls/src/Ztls.hh#L794)

Finding 8 · **readiness-1-5 · Resolved in plan · OpenSSL dependency and naming.** Delete the pre-1.1 shim, BoringSSL branches and dead code including obsolete AEAD wrappers. Ztls uses OpenSSL libcrypto and implements TLS in its own engine. Verify the absence of a libssl dependency and apply the repository naming guidelines to owned declarations and callers. [Configure checks](../../configure.ac#L209) · [Naming guidance](../../docs/STYLE.md)

Finding 9 · **style-1-1 · Withdrawn · Benchmark requirement.** The repairs have behavioral acceptance criteria. Verify ALPN selection, age interoperability and application-only telemetry using the checks in the plan. [Verification plan](ztls_repair.md#detailed-implementation-plan)

Finding 10 · **codebase-1-4 · Resolved in plan · Tx error ownership.** The common path carries the producing generation, owned event and origin decision. Rx closes the retained physical connection, notifies the callback and rechecks the generation before disconnecting the link. Verify stale-send and current-connection failures independently. [Detailed repair](ztls_repair.md#detailed-implementation-plan)

Finding 11 · **codebase-1-5 · Resolved in plan · File-vault lookup.** Delete `FilePick` and its mapping. Load `FileData` through the existing `AsMap` mappings for the two unique-key trees. Look up the account, then the credential, with `find()`. Duplicate handling belongs to map population. [Vault maps](../../../ztls/src/ZtlsVault.cc#L95)

## Final dispositions

Finding 2 · **codebase-1-1 · Resolved in plan.** Step 1 specifies priming and readiness ordering across repeated pauses. Step 2 assigns the native repeated-pause test and the existing mock callback migration to the Linux Rx packet integration fixture.

Finding 6 · **readiness-1-3 · Resolved in plan.** Step 5 uses the engine's signing-input and algorithm bounds as builtin sizes for the fixture's owned copies. The array supplies the length on resume. [Engine input bound](../../ztls/src/engine/tls13.cc#L85) · [Algorithm bound](../../../ztls/src/ZtlsEngine.hh#L130)

Finding 13 · **style-1-3 · Resolved in plan.** Step 9 specifies reading each candidate trailing byte once during line trimming.
