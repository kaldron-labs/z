# precompute timeout nanoseconds


## Sessions

- **2026-11-26 16:39:43** — Precompute timeout nanoseconds. Moved the `ZiRing` timeout conversion to blocker open, so each wait uses a cached value. The cache is set again if the ring is reopened; it is not a `const` member because rings support reinitialization. I also cached the fixed burst interval per `zutcp` benchmark connection and the probe interval per `zpkt` service thread. I audited the requested modules for similar repeated time conversions. The remaining matches I found use values that change at runtime, so I left them as they are. The `zi` library, `zutcp` benchmark, and `zpkt` utility build. `ZiRingTest` passes, and `git diff --check` is clean.
