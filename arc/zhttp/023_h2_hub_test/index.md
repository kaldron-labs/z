# h2 hub test


## Sessions

- **2026-10-18 09:08:27** — Fix zhttp/test/ZhttpH2HubTest. The failure was caused by the earlier environment’s socket restrictions. `ZhttpH2HubTest` returned “port allocation failed” while probing loopback ports; with the granted access, TCP and UDP binds succeed and all 10 subtests pass under `prove`. The build targets are up to date. No source change was needed.
