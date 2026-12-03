# Zxdp runtime backend plugins

* **Author:** hrogers-kaldron
* **Date:** 2026-11-22
* **Status:** Working hypothesis; Goldfish review pending.

## Overview

Refactor `zxdp` according to `zxdp_plugin.md`, with the clarifications below.
Keep the common packet-device interface in `libZxdp`. Move AF_XDP implementation
to `zxdp/xdp` and DPDK implementation to `zxdp/dpdk`, built as separate runtime
modules. The source proposal names them `libXdp_XDP.so` and `libXdp_DPDK.so`
(one example omits the underscore; settle spelling in the design).

`Zxdp::Env::init(const ZfCf::AnyNode *cf)` loads one configured module with
`ZiModule`, resolves `ZxdpPlugin`, obtains a `Plugin` derived from `ZmPolymorph`,
and calls its `init(cf)`. `Env` holds `ZmRef<Plugin> m_plugin`. The exported
factory uses the `PluginFn` and C-linkage typedef described in `zxdp_plugin.md`.
`Env::final()` calls the plugin's `final()`.

## Analysis

### Confirmed interface and configuration behavior

The plugin owns backend global state, including DPDK EAL. It scans configuration
using `ZfCf` and `ZfStruct`. `Plugin::init(cf)` retains a map from interface name
to typed configuration; it does not create interface objects or open devices.
Interface names are configuration keys under `interfaces`; neither a redundant
`name` field nor an `ifindex` field is specified. Resolve device identity from
the name when creating the interface.

Rename `Zxdp::Instance` to `Zxdp::Nif` and retain its virtual device interface.
The current `Instance` already is a virtual base. The new factory is
`Plugin::nif(ZiMultiplex *mx, ZuCSpan name)`; `Env::nif` forwards both arguments.
This call creates and initializes the device from its retained configuration.
Delete the public `Nif::init` operation. A second creation for the same name
while its prior interface is live returns an error.

Ownership and lifecycle follow current `Zxdp::Instance`: callers hold intrusive
references, TCP takes the device reference and drives its packet service, stop,
and finalization. Do not introduce plugin ownership of interface objects merely
because configurations live in a map. Exact factory failure representation and
name-claim release need to be reconciled with the existing finalization behavior
and the source proposal's raw-pointer return.

### Existing rules to preserve

Preserve separate caller and kernel/driver leases, existing Rx and Tx owners,
registered/native backing across stop/restart, checksum offload behavior,
allocation-free packet service, scheduler-owned sender execution, and graceful
teardown with the scheduler running. Global plugin state must outlive devices,
dependent pools, and callbacks that require it.

Repository module policy requires successful modules to stay resident through
process teardown after a factory is invoked. The plugin's `final()` releases
resources; it must not unload its code. Unload is allowed on resolution failure
before factory invocation. Do not add hot reload or an ABI negotiation system
without an identified requirement.

## Goals vs. Non-Goals

* **In-Scope Goals:** Common Env/Plugin/Nif contracts; backend-specific shared
  libraries and build wiring; typed plugin and interface configuration; lazy
  named interface creation; migration of dependent code and tests; preservation
  of packet-service behavior and ownership.
* **Out-of-Scope Non-Goals:** Legacy API shims; packet-path redesign; new backends;
  module hot reload. Platform expansion, simultaneous backends in one Env, and
  runtime configuration replacement are not requested requirements.

## Alternatives Weighed

* Creating interfaces in `Plugin::init`: rejected by the author. Initialization
  stores typed configurations; `nif` creates devices later.
* Retaining a separate public `Nif::init`: rejected by the author. Pass the
  multiplexer to `Plugin::nif` and initialize during creation.
* Returning an existing live interface for repeated `nif(name)`: rejected by the
  author. Repeated creation while the prior interface is live is an error.
* Keeping caller-selected backend construction and caller-owned DPDK EAL setup:
  displaced by the requested configured runtime plugin boundary.

## Key Decisions & Staging for Next Steps

The author confirmed readiness for Goldfish review of this hypothesis.
Review implementation boundaries and failure cleanup before formal drafting.
Inspect common versus backend-specific headers, configuration representation,
DPDK port-name mapping, partial initialization, interface claims, global state
lifetime, caller migration, and the tests needed to demonstrate preservation of
the existing service contracts. No production code changes are authorized by
this brainstorming artifact alone.
