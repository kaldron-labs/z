# connection structures


## Sessions

- [2026-11-14 14-19-12](../../../transcripts/rollout-2026-11-14T14-19-12-01a1da6d-34f2-74b2-a4e0-42e5dfd9f1b2.jsonl) — Enumerate ztls connection structs. The session and connection types in `ztls` are concentrated in Ztls.hh: | Type | Role | | --- | --- | | `Ztls::Cxn<Link_, LinkRef_>` | Transport connection; derives from `ZiConnection`. | | `Ztls::CliCxn<Link>` / `Ztls::SrvCxn<Link>` | Client and server aliases for `Cxn`, with different link ownership. | | `Ztls::Link<App, Impl, …>` | Shared TLS link implementation; holds the TLS state and connection references. | | `Ztls::CliLink<App, Impl, …>` / `Ztls::SrvLink<App, Impl, …>` | Client and server link classes.
