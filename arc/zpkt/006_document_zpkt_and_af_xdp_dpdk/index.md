# document zpkt and af xdp dpdk


## Sessions

- **2026-11-25 01:04:49** — Document zpkt and AF_XDP DPDK. Committed and pushed `989f0a205` to `origin/main`. The comparison guide now documents the shared `Zpkt::Env` and `Zpkt::Nif` API and compares AF_XDP and DPDK side by side. It corrects the obsolete selective-steering description and explains interface selection, buffer ownership, queues, scheduling, and build requirements. I also updated the module README and the dependency and testing guides. Verified 18 local links and anchors, the comparison table structure, and `git diff --check`. Runtime tests were not run for this documentation-only change.
