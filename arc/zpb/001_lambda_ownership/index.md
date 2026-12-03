# lambda ownership


## Sessions

- **2026-11-10 13:32:45** — Audit protocol lambdas for owner. Repaired redundant captures across TCP, TLS, QUIC, HTTP, D-Bus, FIX, telemetry, and associated fixtures. `zpb`/`zfb` had no applicable findings. Preserved necessary lifetime and connection-identity captures, including QUIC stream admission, and documented that exception. Stopped the running build and tests. All changes remain in the workspace.
