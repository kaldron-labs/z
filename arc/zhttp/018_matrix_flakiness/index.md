# matrix flakiness


## Sessions

- [2026-10-17 17-58-07](../../../transcripts/rollout-2026-10-17T17-58-07-01a14b03-8fe1-7f42-a648-ad4137447ccb.jsonl) — Diagnose zhttp/itest/zhttpmatrix. Ran ten full repetitions: 9 passed, 1 failed. Run 4 failed in `zhttp-zhttpd/h3/j1n1/mig-drop`, hitting the 15-second timeout. All other cases passed. Committed and pushed to `origin/main`: `d58a16f5` — `zquic: fix crypto retransmission` Only the three QUIC repair files were included.
