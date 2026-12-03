# Zpkt plugin implementation readiness review

Date: 2026-11-22

Scope: proposed refactor in `zpkt_plugin.md` and `concepts_brief.md`, checked
against the current working tree. This is a readiness review, not a review of
an implemented plugin change: the current source still uses `Instance`, the
backend enum factory, and one combined library.

## Resolved ownership and multiplexer boundary

The application holds Env through intrusive references, initializes it and passes
it to TCP. Last-reference release destroys Env/Plugin/EAL, replacing singleton-
controlled destruction. Env precedes and outlives every Nif, owns them through
a name-keyed ZmRBTree of ZmRef<Nif>. Env has no engine or start/stop.
Children retain raw Env backpointers. The caller stops/drains all children;
Env final asserts that condition and invokes their idempotent final operations.
Per-Nif/native lifecycles remain unchanged (IR-002 resolved).
Init/final are not MT-safe and must not be invoked concurrently; init asserts
pre-initialization; nif requires successful initialization, and final asserts
all retained children are stopped/drained, following existing Z conventions.
Neither backend needs a ZiMultiplex for global initialization. EAL initialization
in `zpkt/src/ZpktDpdk.cc` does not use one. AF_XDP opens the link and stores its
multiplexer only during device initialization (`zpkt/src/Zpkt.cc:260`). Both
device initialization paths require a stopped multiplexer; AF_XDP additionally
checks the configured sender slot against its thread layout.

Use `Env::init(cf)` without `m_mx`. Add a borrowed `Zpkt::Env *xdpEnv` parameter
alongside `ZiMultiplex *` in `Zutcp::Instance::init`. Retain
`Env::nif(mx, name)` for initialized device creation. The core calls `nifQuery`
once on a cache miss and supplies NifInfo to the plugin's named factory.
Remove `Zpkt::Instance::init` entirely; it does not become `Nif::init`.
The factory performs initialization before returning the Nif pointer, and a
failure exposes no partially initialized device. Callers have no second device
initialization step.
This chooses the application's conditional API direction from observed backend
requirements. The application keeps Env initialized until its TCP instances,
standalone devices, dependent pools, and callbacks have retired. TCP continues
to own its device lifecycle. Keep the scheduler running through device stop.

## Findings

### Resolved: DPDK association uses the Linux-name key and `port`

The existing TCP tests construct Linux dummy interfaces for routing and pair
them with separately created DPDK ring ports. They explicitly supply both
identities in `zutcp/itest/zutcpdpdkfixture.cc:111`. Relying only on the PMD's
bound-host interface index cannot preserve that independent pairing.

Confirmed: use the Linux interface name as the configuration key, resolve its
index internally, and select the DPDK packet port through `port X`.
This respects the prohibition on numeric `ifindex` and redundant `name` fields.
This naming decision is settled. Do not implement the earlier suggestion to
reject all TCP ports lacking a PMD-reported host association.

### P1: factory failures must not publish a partially initialized Env

The proposal assigns `m_plugin` before calling a potentially throwing init and
does not check the factory result. Define failure cleanup and keep `nif` from
seeing a partially initialized plugin. A local intrusive reference followed by
publication after successful init is the minimal implementation direction.
Partial native initialization still needs cleanup inside the concrete plugin.
EAL currently allows only one attempt (`zpkt/src/ZpktDpdk.cc:157`); do not
accidentally promise retry by discarding its wrapper after failure.

The user's error-contract rule permits throwing ZeException for startup-only
initialization/configuration; steady-capable calls return a result union.
The plan permits runtime named lookup, so named factories return
ZuUnion<Nif *, ZeException>. Document caller reference acquisition from success.
Keep module code resident after factory invocation,
including factory or init failure, per `docs/FRAMEWORK.md:249`.

### Resolved IR-002: idempotent lookup preserves current device lifecycles

Current DPDK finalization releases its port while the C++ object can remain
referenced (`zpkt/src/ZpktDpdkInstance.cc:248`). Preserve that lifecycle when
adding idempotent named lookup: repeat requests return the existing pointer for
the same multiplexer; failed creation publishes no pointer; finalization and
destruction must not remove a replacement's cached pointer. These setup calls
are caller-serialized and need no added locks, atomics or reservation states.
Do not add packet-path lookup or reference-count churn. Preserve existing
AF_XDP attachment ownership, finalization errors and destructor behavior. No new
parallel lifecycle state machine, quarantine or native retry-owner policy is
part of this refactor. Env uses only its initialized plugin reference and
retained-child finalization traversal; it adds no parent engine or stop logic.

### P2: moving files alone would leave the backend modules coupled

Current DPDK calls `Xdp::queryLink` for duplicate Linux validation
(`zpkt/src/ZpktDpdkInstance.cc:146`). Remove those calls and checks. The core
owns the renamed nifQuery and passes trusted NifInfo to plugins; no plugin
repeats the query. Leave DeviceEngine and the core Nif query in libZpkt. Backend
configuration, EAL, UMEM, native pools, and device implementations belong with
their backend. The common library must load without either backend module.

`zpkt/src/Makefile.am` currently links DPDK into libZpkt. Update it, the module
traversal in `zpkt/Makefile.am`, and generated Makefile registrations in
`configure.ac`. Keep optional DPDK build behavior. New backend directories need
documented layout/build conventions under `docs/BUILD.md`.

### P2: caller and test migration needs to accompany the API change

The removed enum factory, public device init, parameter union, and backend EAL
access occur across zpkt, zutcp, and zfix. Include examples, fixtures, utilities,
interop, and benchmarks. TCP test doubles derive from the current base and
override its init (`zutcp/test/ZutcpTestInstance.hh:53`); adapt their construction
without retaining a legacy public Nif init.

Several tests deliberately use private DPDK pool/slot internals and link native
DPDK libraries. Preserve that deliberate test access without making production
applications link the DPDK plugin directly. Existing cold-factory pool tests
also need a coherent backend-test construction path after creation opens devices.

## Verification required after implementation

* Load each backend independently through Env, from build and installed paths;
  verify the exported symbol and absence of an unwanted other-backend dependency.
* Check load/resolve/null-factory/init failures and native failure cleanup.
* Prove unknown-name errors and idempotent same-name/multiplexer lookup;
  conflicting multiplexers must fail without altering the prior interface.
  Failed creation must permit a
  later valid creation, and successful finalization must follow agreed reuse
  semantics without a stale object releasing another device's claim.
* Preserve TCP ring tests with independent Linux routing and DPDK identities.
* Run existing pool, offload, wake, packet, stop/restart, retained-buffer, and TCP
  handoff tests on the migrated API. Keep scheduler and owner constraints intact.
* Build with DPDK enabled and disabled; rebuild dependent modules before their
  tests. Follow repository sanitizer and leak-check acceptance requirements.

No build or test was run for this document review. The naming association is
settled; the other findings identify remaining implementation obligations.
No production source was changed.
