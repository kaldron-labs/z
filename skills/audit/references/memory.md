# Storage, capacity, heap allocation, intrusive containers, and copying

## Storage and capacity
- Red Flag: a dependent uses `ZmSingleton<T, ...>` directly or a concrete
  singleton's lookup is defined in a header.
  Repeating the lookup exposes the lifetime policy and can select a different
  singleton specialization. Define one accessor in the owner's `.cc`,
  normally `T::instance()`, and route all callers through it. A file-local
  function can own a singleton whose type is defined in the same `.cc`. Preserve the
  constructor and cleanup policy. See [Storage and lifetime](../../../docs/framework.md#storage-and-lifetime)
  for the rule for template-dependent singleton types.
- Red Flag: `operator new` overload outside `ZmHeap`, except for objects
  managed by `ZmSingleton` or `ZmSpecific`
  Problem: fixed-size allocations outside `ZmSingleton` and `ZmSpecific`
  should be trackable with `ZmHeap`
  Fix: replace other custom overloads with use of `ZmHeap`
- Red Flag: a module-local object allocator/base class which hides `ZmHeap` or
  `ZmVHeap` behind inherited `operator new`.
  Problem: it erases the concrete allocation size and heap identity, permits a
  variable-size heap for fixed-size objects, and makes allocation audits miss
  dependents.
  Fix: each fixed-size concrete type inherits its own `ZmHeap` specialization
  (first base), with the concrete type as its CRTP argument and a
  `friend inline ZuStringT<"..."> ZmHeapID(Type *);` declaration. Do not declare
  `operator new`/`operator delete` merely to forward to a heap, and do not
  introduce generic `Object`, `ObjectAlloc`, or equivalent allocation bases.
- Red Flag: hard-coded capacities such as `16`.
  Problem: unexplained limits may impair scaling when too low, bloat stack/heap when too high, or leave mostly unused capacity.
  Fix: use prominently located, named library-defined compile-time constants with a maintenance comment: RFC/standard mandate, mainstream alignment, or measured scaling/footprint trade-off.
- Red Flag: scanning containers for objects to garbage collect
  Problem: garbage collection should be deterministic and immediate - zombie objects should not linger in containers - their memory should be made available to the recycling block allocator
  Fix: delete such scans and ensure that short-lived objects are deterministically removed from their owners when their state becomes final
- Red Flag: intrusively reference-counted objects as values (including all Z hash tables)
  Problem: intrusively reference-counted objects should only be destroyed by a corresponding smart pointer to prevent multiple destruction / double-free
  Fix: store/pass by reference: replace the object value with the corresponding smart pointer
- Red Flag: disorderly structs
  Problem: disordered members induce unnecessary padding due to alignment
  Fix: strike a balance between organizing members into logical groups and ordering by size from largest-to-smallest; immutable members should still come first, followed by mutable shared members, then groups of thread-exclusive members
  Note: C++ member order is storage layout, while `ZuStruct`/`ZfStruct` metadata is intentionally schema/logical ordering
- Red Flag: cache line contended structs
  Problem: multiple threads contend for data shared in the same cache line
  Fix: begin thread-exclusive groups of data members with `alignas(Zm::CacheLineSize)`
- Amber Flag: fixed-size arrays with arbitrary capacities, especially with separately maintained lengths.
  Problem: capacity is easy to desynchronize, hard to tune, and often either caps scaling or wastes stack/heap.
  Small primitive arrays are appropriate when the prevailing API, ABI, protocol, or test contract guarantees their upper bound (for example, the two FDs returned by `pipe`); do not replace them solely because they are fixed-size.
  Fix: otherwise use `ZuArray`, `ZtArray`, `ZtString`, `ZtScratch`, etc.; enforce any required hard upper limit in code.
- Amber Flag: fixed-size lookup tables.
  Problem: static sizing prevents run-time tuning and often misses required locking/hash-ID integration.
  Fix: use `ZmHash`/`ZmLHash` with appropriate locking and hash IDs.
- Amber Flag: arrays on hot or cold paths without workload-aware storage.
  Problem: the wrong storage choice adds allocation latency, stack pressure, or unused capacity.
  Fix: use `ZtBuiltin` sized for 95-99% of hot-path usage, plain `ZtArray` for cold paths, and `ZtScratch` for scratch hot-path storage with heap fallback.

## Heap allocation
- Red Flag: an unbound `ZmFn` callback allocates a closure for a single
  object pointer or `ZmRef` capture. Bind the object directly and pass a
  captureless lambda. Use `mvFn` when the callback consumes the reference
  in one invocation. See [Callbacks](../../../docs/framework.md#callbacks).
- Red Flag: a static or temporary `ZiMultiplex`, or a multiplexer used solely
  to obtain allocators.
  Problem: the allocator belongs to a different owner from the workload and
  can register unrelated scheduler and connection telemetry.
  Fix: register the allocator on the workload's multiplexer during setup and
  pass its handle to the consumer. Check every buffer's lifetime against that
  multiplexer. See [allocator registration](../../../docs/io.md#allocator-registration).
- Red Flag: buffer or queue-node management bypassing optimized Z heap paths.
  Problem: common data-path allocations miss pooling and telemetry.
  Fix: use `ZmHeap`-optimized buffer and queue-node management.
- Amber Flag: heap allocation in hot paths or for scratch state.
  Problem: allocator latency and contention directly hurt tail latency and throughput.
  Fix: use stack scratch such as `ZtScratch` and pass it through callbacks; I/O buffers are the exception, see [I/O ownership and lifecycle](../../../docs/io.md).
- Red Flag: heap allocation without `ZmHeap`, `ZmVHeap`, or `ZmHeapID`,
  except for objects managed by `ZmSingleton` or `ZmSpecific`.
  Problem: allocation behavior becomes opaque and loses Z heap telemetry/tuning.
  Fix: use `ZmHeap` for fixed-size allocations, `ZmVHeap` for variable-size allocations, and identify allocations with `ZmHeapID`. Objects managed by `ZmSingleton` or `ZmSpecific` are exempt from heap identification.
- Red Flag: a fixed-size object type allocated through `ZmVHeap`.
  Problem: a variable-size heap loses fixed-size allocation telemetry and tuning.
  Fix: use a concrete `ZmHeap`; reserve `ZmVHeap` for allocations whose size
  genuinely varies at run time.
- Amber Flag: separate allocations for object, refcount, and container nodes.
  Problem: fragmented allocation adds memory overhead and pointer chasing.
  Fix: consolidate with intrusive reference counting and container nodes; see
  `ZmPolyCache` nesting a hash node, list node, and refcount in one allocated
  node.

## Containers and intrusion
- Red Flag: a `ZmList`, `ZmQueue`, `ZmHash`, `ZmRBTree`, `ZmPQueue`, or derive
  macro whose value is `ZmRef<T>` for an application-owned,
  reference-counted `T`.
  Problem: the separate container node adds an allocation, an ownership hop,
  and pointer chasing even though the application object can carry its links.
  Fix: make the application object intrusive in every container it owns. For a
  list owned by `Owner`, expose the allocated node as `using T = Owner::Node`;
  do not use `ZmList<ZmRef<T>>`. Stack intrusive nodes when an object belongs
  to more than one container, using a shadow node for every inner container.
  A `ZmRef<T>` container value is allowed only for genuine shared ownership of
  an object that cannot own that node; document that exception at the
  declaration.

## Data movement and initialization
- Red Flag: calling `ZiLOG` with a lambda that captures pointers or by reference.
  Problem: the logger runs lambdas on a dedicated logger thread at a later time
  Fix: capture by copy the specific data needed for the log trace; use `ZeString` for scratch strings
- Amber Flag: copying string/byte data through temporaries.
  Problem: avoidable memory traffic dominates many encode/decode and crypto paths.
  Fix: operate in place on mutable buffers, or write directly into uninitialized destination storage when that elides a copy; copies are not legitimate in almost all other cases.
- Amber Flag: temporary contiguous copies.
  Problem: hidden allocation/copy costs.
  Fix: allow them only for stack scratch passed to CRTP callbacks or for long-lived heap state that must retain data.
- Amber Flag: default/zero initialization or constructor churn before immediate overwrite.
  Problem: it burns cycles and cache bandwidth for data that will not be read.
  Fix: use uninitialized storage and explicit placement new where appropriate; Z array containers are intentionally uninitialized until filled.
