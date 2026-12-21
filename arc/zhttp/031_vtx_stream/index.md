# Evaluating ZiVTxStream for HTTP bodies

**Shelved on 2026-12-21.** Keep the existing CRTP implementation.
Applications already share one writer interface across protocols. Release
build savings remain unmeasured, and the proposed callbacks would add
indirect calls on allocation and send. Revisit only if profiling shows
that these specializations materially affect build time or binary size.

The [partial draft](design_draft.md) records the scope considered.

## Evidence

[BodyWrite](../../../zhttp/src/ZhttpCore.hh#L587) already takes a
[Writer](../../../zhttp/src/ZhttpCore.hh#L269). The specialization occurs
behind that interface in [writerOps](../../../zhttp/src/ZhttpNative.hh#L2012)
and in the [ZiTxLayer](../../../zi/src/ZiTxStream.hh#L341) base whose type
includes both the framing class and its lower stream.

The existing Linux Clang debug libZhttp-0.1.0.so yielded these counts.
Each column counts distinct emitted functions, with one of each per body
type in this binary.

| Body type | writerOps | Zi::TxStream flush(bool) |
| --- | ---: | ---: |
| [H1 fixed](../../../zhttp/src/ZhttpH1.hh#L647) | 6 | 6 |
| [H1 chunked](../../../zhttp/src/ZhttpH1.hh#L701) | 6 | 6 |
| [H2 DATA](../../../zhttp/src/ZhttpH2Hub.hh#L343) | 4 | 4 |
| [H3 DATA](../../../zhttp/src/ZhttpH3.hh#L1308) | 6 | 6 |
| Total | 22 | 22 |

To reproduce, run the following on an unstripped debug library and group by
the first HTTP stream type. These counts exclude raw transport writers and
control streams. They do not measure release size or compilation time.

```sh
nm -SC build/clang-debug/zhttp/src/libZhttp-0.1.0.so |
  grep -E ' (t|W) .*((writerOps<Zhttp::H[123]_?::.*Stream<.*>\(\)$)|(Zi::TxStream<Zi::TxLayer<Zhttp::H[123]_?::.*Stream<.*::flush\(bool\)$))'
```

## Candidate boundary

Use a concrete HTTP DATA writer containing a
[ZiVTxStream](../../../zi/src/ZiTxStream.hh#L309) in place of the current
buffering layer. Bind allocation and send to borrowed, stable Tx-local state
using pointer-bound ZmFn callbacks. Keep the lower-specific code small.
Share the byte limit, produced count, validity and WriterOps implementation.
Keep H2's nine-byte header and stream ID and H3's variable header and frame
limit in the send paths. A single concrete DATA writer could take ten
writerOps specializations down to one. A templated wrapper around the new
stream would keep the writerOps duplication.

- Preserve lower failure on construction and explicit lower flush even with
  no pending bytes. An empty ordinary ZiVTxStream flush never calls send.
  Rollover must not flush the lower stream. Preserve sticky rejection and
  explicit completion before callback state expires.
- Preserve [H3 finish on End](../../../zhttp/src/ZhttpNative.hh#L2051),
  including an empty final send. Keep [H2 deferred commit and H1/H3
  retention](../../../zhttp/src/ZhttpWire.hh#L492) with their owners.
- Leave H1 for a separate decision. Its owned-buffer paths can forward a
  payload directly or surround it with separate chunk framing. Generic
  [buffer insertion](../../../zi/src/ZiTxStream.hh#L219) can copy when
  geometry differs. Keep [TCP allocation provenance](../../../zhttp/src/ZhttpNative.hh#L301)
  and [H2 control admission](../../../zhttp/src/ZhttpH2Hub.hh#L833) intact.

Compare clean Clang release builds for compiler time, text size and emitted
specializations. Check fixed and streaming output, rollover, empty flush and
finish, retained limits and lower rejection. Measure small-message tail
latency, multi-buffer throughput, copies and allocations. The new indirect
calls occur on allocation and send, while Writer dispatch remains. Require
a measurable build or size benefit without added allocations, copies or
material latency regression.
