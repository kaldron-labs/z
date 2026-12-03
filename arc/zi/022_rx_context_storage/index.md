# rx context storage

## Artifacts

- [zirx_repair.md](zirx_repair.md) — ZiRx receive-context and message-storage separation (formerly `arc/zirx_repair.md`)

## Recovered documents

- [REBUILD.md](recovered_rebuild.md) — document snapshot from the [session](../../../transcripts/rollout-2026-11-21T19-17-53-01a1ff8b-2cfd-72e1-aa23-f9ff114b1378.jsonl).

## Sessions

- [2026-11-21 19-17-53](../../../transcripts/rollout-2026-11-21T19-17-53-01a1ff8b-2cfd-72e1-aa23-f9ff114b1378.jsonl) — Scrutinize zquic RX flow. The Rx path preserves the original packet backing through STREAM reassembly and delivery. It still has one full plaintext copy for every successfully decrypted 1-RTT packet, with or without an mx plugin. Saved under `/home/ubuntu/rebuild-evidence/zquic-tx-20261121/final-quiche-rebind/`: - `report.txt` - `analyze.py` - `evidence.json` - `SHA256SUMS` Both cells remain failed. Root and QIR agent received the archive paths. No production changes, builds, or retries.
