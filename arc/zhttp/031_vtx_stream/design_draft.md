# Shared HTTP/2 and HTTP/3 DATA writer

- **Author** — hrogers-kaldron
- **Status** — Shelved (partial draft)
- **Date** — 2026-12-21

## Overview

Use one concrete DATA writer backed by [ZiVTxStream](../../../zi/src/ZiTxStream.hh#L309)
for HTTP/2 and HTTP/3 request and response bodies. Both protocols need the same
buffering and byte accounting. Each protocol still controls how it frames and
completes output. Applications continue to write through
[Zhttp::Writer](../../../zhttp/src/ZhttpCore.hh#L288).

## The Problem

Applications select a set of supported profiles when declaring a
[client pool](../../../zhttp/util/zhttp.cc#L671) or
[server](../../../zhttp/util/zhttpd.cc#L463). One set can include all four
profiles. The [request](../../../zhttp/src/ZhttpClient.hh#L392) and
[response](../../../zhttp/src/Zhttp.hh#L664) adapters both pass a
`BodyEmitter` to the builder. Its callback receives `Zhttp::Writer &` for
H1, H2 and H3. A generic callback in an application therefore does not imply
a separate instantiation per protocol.

The duplication targeted here is in libZhttp. Internally, each
[H2](../../../zhttp/src/ZhttpH2Hub.hh#L343) and
[H3](../../../zhttp/src/ZhttpH3.hh#L1308) DATA stream includes its lower
stream type in its template arguments. The compiler therefore specializes
both the buffer engine and the [writer operations](../../../zhttp/src/ZhttpNative.hh#L2012)
for each combination.

The [phase evaluation](index.md) counted four H2 and six H3 specializations
of both `writerOps()` and `Zi::TxStream::flush(bool)` in the Clang debug
library. Optimizers may already eliminate some duplication
in release builds. Moving allocation and send dispatch to callbacks can also
increase latency. The change needs to earn its cost in a release build.

## Goals

- Reduce the ten H2/H3 body `writerOps` specializations to one in a comparable
  debug build. Share the `ZiVTxStream` buffer engine across both protocols.
- Demonstrate a repeatable reduction in clean release compilation time or
  library text size. Measure small-message tail latency and multi-buffer
  throughput against the same baseline. Require no additional heap
  allocations or payload copies and no material tail latency regression.
- Preserve fixed and streaming body output, byte limits, produced counts,
  sticky failure and flush behavior for clients and servers. Preserve H2
  deferred commit and H3 end-of-stream delivery even with an empty final buffer.
- Keep buffer ownership and callback lifetimes on the existing Tx shard.

## Non-Goals

- Leave HTTP/1 fixed and chunked writers unchanged. Their direct forwarding
  of owned payloads warrants a separate evaluation.
- Leave public APIs, native transport streams, H2 control traffic and
  header encoding unchanged. Keep retention and admission decisions with
  their current owners.
- Keep protocol-specific framing and lower-stream adapters where needed.
  Eliminating every transport-specific template is outside this change.
