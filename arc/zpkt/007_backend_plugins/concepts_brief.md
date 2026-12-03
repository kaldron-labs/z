# Zpkt runtime backend plugins

* **Author:** hrogers-kaldron
* **Date:** 2026-11-22
* **Status:** Seven-lens brainstorm completed; author review pending.

## Overview

Keep the common packet-device interface in `libZpkt` and move the AF_XDP and
DPDK implementations into runtime modules under `zpkt/xdp` and `zpkt/dpdk`.
Applications select one configured backend through `Zpkt::Env`. This brief
records the clarified contract; it supersedes conflicting examples in the
[source proposal](zpkt_plugin.md).

`Env::init(const ZfCf::AnyNode *cf)` uses `ZiModule` to load the configured
module and resolves its `ZpktPlugin` initialization entry point. It calls that
function with cf and receives an initialized ZmPolymorph-derived Plugin whose
DPDK implementation contains its initialized EAL member. There is no second
Plugin::init call. Env holds `ZmRef<Plugin> m_plugin`; Env::final calls the
plugin's final. Keep the C-linkage alias and fixed symbol, with the entry-point
typedef taking cf. This expresses the explained startup sequence rather than
introducing another initialization stage. EALParams and its existing ZfStruct
metadata remain unchanged.

The application holds Env through intrusive ZmRef ownership, initializes it,
then passes a borrowed
`Zpkt::Env *xdpEnv` to `Zutcp::Instance::init`. Global backend initialization
does not need a ZiMultiplex: DPDK EAL uses no ZiMultiplex and AF_XDP device
opening remains deferred to `nif`. Keep `Env::init(cf)` without `m_mx` and add
`xdpEnv` alongside the existing `ZiMultiplex *` parameter in TCP initialization.
Both backend device initialization paths require a stopped multiplexer;
`Plugin::nif(mx, name)` supplies it when creating the device. A running scheduler
is needed for packet service and stop, not for global initialization.

## Analysis

### Confirmed author decisions and existing contracts

Plugin initialization owns backend globals, including DPDK EAL, and uses
`ZfCf`/`ZfStruct` to retain owned typed configurations keyed by interface name.
It does not create interface objects or open devices. Names are the keys under
`interfaces`; there is no redundant `name` or configured `ifindex` field.
Resolve device identity when creating the named interface.

Rename `Zpkt::Instance` to `Zpkt::Nif`, retaining its existing virtual device
interface. Env owns its ZmRef<Plugin> m_plugin and a name-keyed ZmRBTree mapping
to ZmRef<Nif>. Env performs idempotent lookup, then calls
`nifQuery` on a miss and passes `const NifInfo &` to the concrete nif factory along
with mx and name. The plugin trusts that information and initializes the device
before returning it. Both named factories return `ZuUnion<Nif *, ZeException>`
because lookup may occur during steady operation. This varies from the initial
raw-pointer example in accordance with the user's error-contract rule.
Remove `Instance::init` rather than renaming it: there is no `Nif::init` method
and no separate caller initialization step. A failed factory call returns no
partially initialized device.
`nif` is idempotent: a repeat for the same name and multiplexer returns the
existing interface. A different multiplexer conflicts with the existing binding.
Init/final must not be invoked concurrently and need no MT-safety machinery.
Init asserts pre-initialization; nif requires successful module initialization.
Env has no ZmEngine dependency or start/stop. The application stops/drains Nifs;
Env final asserts that condition and calls each retained Nif's idempotent final.

Env precedes and outlives every Nif. Its tree owns references to instantiated
children; each Nif holds a raw Env backpointer. Preserve current intrusive
caller ownership too. TCP receives an initialized,
unallocated, never-started device and takes its reference on successful TCP
initialization. TCP drives packet service, stop, and finalization; standalone
callers drive the same lifecycle themselves. Configurations residing in the
plugin's map do not imply plugin ownership of interface objects.

Preserve caller and kernel/driver leases, Rx and Tx owners, native backing
across stop/restart, checksum offload behavior, preallocated packet bookkeeping,
and allocation-free service. The caller configures AF_XDP's sender slot before
multiplexer construction. Keep the scheduler running through device stop;
return dependent buffers and finalize devices before releasing backend globals.

Module code stays resident through process teardown **after factory invocation**,
including a null result, a throwing factory, or failed plugin initialization.
Load without `ZiModule::GC`. Unload is allowed only before invoking the factory,
for example on symbol-resolution failure. Resource finalization does not unload
code. See [framework module rules](../../docs/FRAMEWORK.md) and
[audit module rules](../../zfix/000_session_repair/audit.md).

### Confirmed DPDK interface and port naming

Existing DPDK code separately resolves its Ethernet-port name and verifies an
optional Linux link (`zpkt/src/ZpktDpdkInstance.cc:118–150`). This distinction is
used today: `zfix/bench/zfixbench.cc:1333–1350` constructs `net_af_packet0` over a
separately named Linux interface. TCP requires a nonzero Linux interface index
(`zutcp/src/Zutcp.cc:645`), while ring fixtures legitimately have no Linux link.
Simply treating the configuration key as both names would break current usage.

**Confirmed decision:** the configuration key is the Linux interface name.
Each DPDK interface configuration selects its DPDK Ethernet port with `port X`.
Resolve the Linux index from the key and resolve the native port from `port`;
neither numeric `ifindex` nor a redundant `name` is configured. This explicit
association does not depend on a PMD-reported host index or name matching.

The existing TCP ring fixtures create Linux dummy links for routing and neighbor
state, then explicitly pair each link's index with a separately created ring
port (`zutcp/itest/zutcpdpdkfixture.cc:60–116`). A PMD's bound-host `if_index`
alone cannot preserve this deliberately independent association. The suggestion
to use only native DPDK names and PMD-reported host indices is therefore
incomplete. The confirmed Linux-name key plus `port` field preserves this
independent association and adds neither a redundant `name` nor a configured
numeric `ifindex`.

### Resolved lifecycle boundary — IR-002

Keeping module code resident does not keep finalized EAL resources usable.
Current devices borrow `EAL &`; EAL cleanup aborts when ports remain claimed
(`zpkt/src/ZpktDpdk.cc:46–73`). Carry the existing cleanup order into the Env
integration, covering devices, native pools, and callbacks. Document who owns
Env in TCP applications and standalone use, including TCP-init failure cleanup.

**Confirmed ownership:** the application explicitly manages Env through
intrusive references. The last Env reference releases Env and its Plugin;
the DPDK plugin contains EAL, whose destruction is no longer scheduled by
ZmSingleton. Env retains children in an owning name-keyed ZmRBTree but implements
no engine or start/stop. The caller stops/drains all children before Env final;
Env asserts that precondition and idempotently finalizes them before Plugin.
Per-Nif/native lifecycles remain unchanged; add no parent state machine,
quarantine or changed native retry ownership. Init/final are nonconcurrent
application control operations with assertions, consistent with existing Z code.

### Idempotent lookup must agree with device cleanup

DPDK currently releases its native port at `final()` even if the C++ object
remains referenced (`zpkt/src/ZpktDpdkInstance.cc:248–282`). AF_XDP can retain a
detach failure for retry (`zpkt/src/Zpkt.cc:191–197,227`). Retain owning Nif
references in Env's name-keyed ZmRBTree; lookup returns the same Nif for the same
multiplexer. Successful finalization clears the association, preserving current
reopen behavior. An old finalized object must not clear a replacement's pointer.
Failed construction publishes no pointer. Caller serialization replaces the
previously proposed reservation states, locks and atomic admission. Preserve
physical-port exclusivity and existing native cleanup/retirement behavior.
Cache bookkeeping must not introduce a new cleanup owner or change TCP shutdown.

### Major: initialization failure and factory errors need one clear contract

EAL currently permits one initialization attempt per process; it advances state
before option validation and can fail after native initialization
(`zpkt/src/ZpktDpdk.cc:157–224`). Moving it behind Plugin does not make retries
or independent EAL instances safe. Define failed Env state, partial cleanup,
and repeated-Env behavior; validate retained configuration before irreversible
global work where possible. Publish operational access only after success.
Preserving one-attempt semantics with a clear original error is a minimal option.

The source loader must check both symbol resolution and the factory result.
Startup-only initialization/configuration may throw ZeException; functions
callable during steady operation return ZuUnion<..., ZeException> instead.
Named lookup uses the latter; the caller acquires its intrusive Nif reference
from the successful result. Distinguish unknown config,
conflicting multiplexer, identity-resolution failure, and OS/driver failure; include
the requested name and preserve backend causes using existing `ZeException`
and `ZiLogEvent` facilities.

The user's startup/steady-operation rule supersedes the earlier reviewers'
competing error-contract preferences. No parallel throwing/result APIs are needed.
Unloading/reloading is never a recovery option after factory invocation.

### Major: the source split must remove hidden backend dependencies

Current DPDK includes `ZpktBPF.hh` and calls `Xdp::queryLink` to validate Linux
MTU/MAC during initialization and restart. The user explicitly removed that
double validation: rename the core query to `nifQuery`, use Nif/NifInfo names
for kernel network interfaces, and pass queried information to plugins. Plugins
must not repeat the core query or Linux/DPDK agreement checks. Keep common
DeviceEngine, Env's owning Nif tree and kernel-query implementation in
libZpkt; native backend configuration and operations remain in their modules.

Assign sources, exported symbols, installed headers, and native link dependencies
once. Common `libZpkt` should not retain backend-specific dependencies merely
because the current single library combines them (`zpkt/src/Makefile.am`).

### Major: migrate consumers and deployed artifacts together

Propagate the intentional API break through TCP, `zpkt` fixtures/utilities,
`zutcp` tests/helpers/examples, and `zfix` integration/interop/bench callers.
Adapt test doubles without public compatibility initialization. Replace obsolete
cold-factory/repeated-init tests with creation failure, idempotent lookup,
failed-creation cleanup, and recreation at the agreed release event.

Host and modules share compatible Z headers, compiler, and C++ runtime ABI.
Build/install the application, common libraries, modules, and configuration as
one compatible revision; restart the process for rollout or rollback. Rollback
restores that whole set. Verify build-tree and installed module paths, optional
DPDK builds, and each backend loading without the other backend's module.

### Lower-severity clarity and observability work

Settle module filenames consistently: the proposal uses `libZpkt_xdp.so` and
`libZpkt_dpdk.so`, with one inconsistent spelling. Define or remove its undeclared
`pluginCf.preload` access. Replace stale `nif(name)` examples and the claim that
Instance newly becomes virtual. Preserve current `status()`, `allQueues()`, EAL
logging controls, and backend error detail; associate diagnostics with the
configured name. No new tracing or metrics infrastructure is demonstrated.
Show AF_XDP's `txSid` beside caller scheduler setup and the stopped-multiplexer
creation prerequisite in the migration example.

### Inventive assessment and tradeoffs

**No false compromise detected.** The concept already applies segmentation:
move native implementations behind the existing virtual boundary. Its costs
are more build/install artifacts, cold-path loading, and compatible C++ ABI
requirements. Preliminary action means parsing owned typed configuration before
lazy opening and preserving preallocation before packet service. Its costs are
retained configuration memory and device-availability errors occurring at `nif`
rather than plugin initialization. Neither pattern justifies eager devices or
another packet-path dispatch layer.

The ideal result is one configured resident module, backend globals initialized
under their process rules, named initialized interfaces on stopped multiplexers,
and the existing TCP handoff and allocation-free packet service. Device cleanup
precedes backend-global cleanup; failed creation leaves no enduring name claim.

## Goals vs. Non-Goals

* **In-Scope Goals:** Env/Plugin/Nif contracts; runtime backend modules and build
  wiring; owned typed configuration; lazy named creation; dependent migration;
  preserved packet service, lifecycle, diagnostics, and ownership.
* **Out-of-Scope Non-Goals:** Legacy shims, packet-path redesign, new backends,
  hot reload, ABI negotiation, generic plugin management, platform expansion,
  simultaneous backends in one Env, and runtime configuration replacement.

## Alternatives Weighed

* **Rejected by author:** creating interfaces during plugin initialization; retain typed
  configurations and open lazily through `nif(mx, name)` instead.
* **Rejected by author:** separate public `Nif::init`; creation initializes using
  the supplied multiplexer.
* **Revised by author:** return the existing interface on repeated lookup for
  the same name/multiplexer. This supersedes the earlier duplicate-error choice.
  Initialization functions need no MT-safety machinery.
* Existing caller-selected construction and caller-owned EAL initialization are
  displaced by the requested runtime plugin boundary. They have fewer deployment
  artifacts but do not provide configured runtime backend separation.
* **Decided by author:** Linux interface names are the configuration keys; DPDK
  port selection is explicit through `port X`. Native-name-only lookup and
  automatic inference of the Linux association do not implement this contract.
* Reviewer alternatives for claim release, EAL lifetime, factory
  errors, and shared link support remain open as described above; none is silently
  adopted or attributed to the author.

## Key Decisions & Staging for Next Steps

The author confirmed readiness for this review. Carry the confirmed contract
and current lifecycle into drafting, including Linux-name keys and DPDK `port`.
Settle the narrow failure/claim/resource-lifetime contracts and record the
source/dependency split, caller migration, lifecycle examples, and verification
needed to demonstrate preserved behavior.

All seven fresh-context reviewers completed; none failed or required retry.
Reports and actual tool-read evidence are indexed in
[reviewer status](/tmp/zpkt-plugin-brainstorm/reviewer_status.md). Review covered
the checkout as supplied, including uncommitted work; no builds or tests ran.
