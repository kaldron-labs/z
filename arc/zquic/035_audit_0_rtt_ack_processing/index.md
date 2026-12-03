# audit 0 rtt ack processing


## Sessions

- **2026-11-26 22:04:39** — Audit 0-RTT ACK processing. 0-RTT and 1-RTT already share the Application Data ACK ranges, delayed-ACK timer, batched Rx-to-Tx handoff, and sender recovery. Reviewing the 1-RTT commit history exposed two gaps at the handshake boundary. Committed and pushed the five zquic files to `origin/main` as `f0a979e6a` — `zquic: preserve 0-RTT ACKs and STREAM recovery across handshake`.
