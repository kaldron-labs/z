# Ztcp transport library

## Overview

Header-defined CRTP TCP client/server transport over `ZiMultiplex`, with application Rx/Tx dispatch, allocator-backed streams, telemetry, reconnect/rebind hooks, and ordered connection teardown.

## Interface

- [Ztcp.hh](./Ztcp.hh): `Ztcp::HubParams`, `ClientParams`, and `ServerParams` configure the multiplexer, threads, callbacks, and TCP allocators. `RxBufAlloc` and `TxBufAlloc` provide allocator aliases.
- [Ztcp.hh](./Ztcp.hh): `Cxn<App, Link>` owns a physical TCP connection. `CliLink` and `SrvLink` own their current connection and expose sending, transmit streams, telemetry and disconnect. `Hub`, `Client`, and `Server` supply lifecycle and scheduling. Server applications provide `localIP`, `localPort`, `accepted` and `Link`.
- [ZtcpLib.hh](./ZtcpLib.hh): repeatable `Ztcp::lib_init()`; its implementation is empty. [CMakeLists.txt](./CMakeLists.txt) builds `Ztcp` and lists the two public headers.

## Invariants

- `Hub::validate_` requires a multiplexer, valid distinct Rx/Tx thread IDs and a `TxTCP` allocator from that multiplexer. `Hub::init_` retains a supplied `Rx` allocator or acquires the link's typed Rx policy from the same multiplexer. `Hub::final` requires a stopped engine. [Ztcp.hh](./Ztcp.hh)
- `Link` allocator buffers must derive from their respective queue node types. `txStream_` and `send_` require the application Tx thread; `txStream` must run outside it. `disconnect_` and client `connect_` require the application Rx thread. [Ztcp.hh](./Ztcp.hh)
- Configure `Link::m_txErrorFn` before link use and keep it stable. The hub and multiplexer must remain alive while submitted DNS/socket operations drain through completion (`CliLink::stopConnect_`). [Ztcp.hh](./Ztcp.hh)
- `Cxn::drainRx_` interprets `processPending` and `process` results as zero to await further input, negative to disconnect, and positive to continue while data remains. The connection keeps one stream through admission and transfer.
- `Cxn::bind_` reserves a binding on application Rx. Application Tx orders binding changes against final sends. Ready callbacks run after publication, and connection identity plus generation guards link-directed work. [Ztcp.hh](./Ztcp.hh)

## Side Effects

- `Hub::init_`/`final` register/unregister telemetry management; link construction/destruction changes hub membership and state counts. `defaultErrorFn` logs exceptions. [Ztcp.hh](./Ztcp.hh)
- `Cxn::recvBuf_` allocates receive buffers and posts application Rx work. Link `send` posts Tx work and `Cxn::sendBuf_` schedules physical output. Allocation failure or a full transmit queue can disconnect. `TxStream_` destruction flushes pending output to its recorded binding. [Ztcp.hh](./Ztcp.hh)
- `CliLink::connect_` starts asynchronous host resolution and socket setup; `retryConnect_` schedules retries. `Server::listen` submits listener/accept callbacks; `stopListening` cancels rebind timing and stops listening. [Ztcp.hh](./Ztcp.hh)
- `Cxn::retireClosed_` chains application Rx, application Tx and I/O Tx cleanup. `Server::stop_` waits for logical loss notifications and native retirement, including pending and displaced connections. [Ztcp.hh](./Ztcp.hh)

## Verification

Run `make -C ztcp test` from the configured repository to check `ZtcpInitTest`, `ZtcpLoopTest`, and `ZtcpStreamTest`. The [refactor verification record](../../arc/ztcp/000_refactor/verification.md) covers native ownership and handoff cases.
