# Verify blocking callback lifetimes

The [network protocol audit](../063_network_protocol_audit/index.md) reverted
pointer captures in five Zpkt and Zutcp fixtures. Their wait already kept
the callable alive through its invocation.

The [C++ verifier](../../../tools/zverify/cpp.mjs) resolves one-shot
`ZmBlock` handoffs queued by `ZiMultiplex`. For the recognized straight-line
form, it tracks the captured completion and the borrowed callable. Invoking
the callable in the completion argument is safe. A use of automatic storage
after signaling is reported at the use with the completion as evidence.
Handoffs outside the recognized form keep the usual borrow analysis.

The verifier also reports direct framework `ZuAddr` calls in evident runtime
contexts. It exempts unevaluated calls and uses that may run in constant
evaluation. The [regressions](../../../tools/zverify/test/cpp.test.mjs)
cover both checks.

The five fixtures passed the new handoff check without their suppressions.
The comparison retained the same three unrelated findings in their recorded
compile contexts. A smoke test using the real framework headers reported
both the late borrow and the runtime address call at their use sites.
