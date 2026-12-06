# Callback parameter contracts

`ZmPolyHash::update`, `Ztc::HashMgr::capture`, and `Ztc::HeapMgr::all`
invoke their visitor before returning. Their callback parameters carry
`@z{nr}`. The same contract covers `Ztc::HashMgr::all`.
`ZmPolyCache::allSync` supplies a node and a wake callback, then waits
for one signal per invocation. Its visitor parameter carries `@z{nr}`.

The verifier follows the closure through construction of a temporary `ZmFn`.
For a dependent member call through a field whose type aliases a class
template, it considers the visible specializations and overloads.
[Verifier](../../../tools/zverify/cpp.mjs) and
[regression tests](../../../tools/zverify/test/cpp.test.mjs).

The module audit cleared all five library findings and four test callers.
At that point the 51 remaining test findings covered engine transitions (31), scheduler
dispatch (12), watch registrations (6), and pending cache loads (2).
These APIs can keep the callback after the registering call returns.

Two [engine test cases](../../../zm/test/ZmEngineTest.cc) were removed because
they expected a pending stop callback to run after engine destruction.

The default contract for instance methods bounds retention by the receiver's
lifetime. The verifier compares each borrow with the underlying object using
declaration order, enclosing scopes, temporaries, and subobjects. It also
checks named closures at the calls where they are passed. Both
[`ZmCache::allSync` overloads](../../../zm/src/ZmCache.hh) and
[`ZmPolyCache::all`](../../../zm/src/ZmPolyCache.hh) use `nr` for their
visitors. [ZmBlock](../../../zm/src/ZmBlock.hh) disables
`escaping_callback_borrow` around its implementation because it waits for
every wake callback to signal. Its `push` and `pop` preserve the check state
across that region.

The receiver lifetime check initially reported 4 library findings, 41 test
findings, and 7 benchmark findings. Suppressions at the cache load, scheduler
worker and timeout dispatch sites cleared the library findings. The cache
suppression also covers the overload taking an eviction callback.
`ZmHeapTest.cc` passed with its target's compiler flags.
