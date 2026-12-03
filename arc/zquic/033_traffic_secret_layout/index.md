# traffic secret layout


## Sessions

- **2026-11-26 12:50:05** — Alias traffic secrets, align members. Updated ZquicCrypto.hh with local array aliases and aligned member declarations. Traffic secrets and packet-protection states use brace initialization with the packet-space count. Scalar arrays retain `fixedArray` to preserve zero initialization. Committed the `ZquicCrypto.hh` cleanup as `7ab28192d` and pushed it to `origin/main`. No rebuild was run.
