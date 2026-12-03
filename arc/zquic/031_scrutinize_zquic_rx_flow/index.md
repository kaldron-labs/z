# scrutinize zquic rx flow


## Recovered documents

- [REBUILD.md](recovered_rebuild.md) — document snapshot from the [session](../../../transcripts/rollout-2026-11-21T18-22-45-01a1ff58-b46d-7db2-bb9a-271d339f2baa.jsonl).

## Sessions

- [2026-11-21 18-22-45](../../../transcripts/rollout-2026-11-21T18-22-45-01a1ff58-b46d-7db2-bb9a-271d339f2baa.jsonl) — Scrutinize zquic RX flow. The Rx path preserves the original packet backing through STREAM reassembly and delivery. It still has one full plaintext copy for every successfully decrypted 1-RTT packet, with or without an mx plugin. Fixed the authenticated Handshake validation gap. Validation now reaches the Tx owner with runtime and peer-address checks, then wakes retained recovery before fresh output. Added a regression covering blocked CRYPTO, tampered Handshake, valid Initial, and valid Handshake ACK-only traffic.
- [2026-11-21 18-52-06](../../../transcripts/rollout-2026-11-21T18-52-06-01a1ff73-9225-7210-8c4f-a4b9017b3e35.jsonl) — Scrutinize zquic RX flow. The Rx path preserves the original packet backing through STREAM reassembly and delivery. It still has one full plaintext copy for every successfully decrypted 1-RTT packet, with or without an mx plugin. Stopped. Owned test containers/networks removed; runner registration restored exactly. Logs preserved in place.
