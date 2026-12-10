# QUIC connection and client link lifetimes

The [implementation plan](plan.md) gives each QUIC connection its own `Cxn`, keeps client reconnect state on a thin `CliLink`, and renames the CID routing record. It covers shared server UDP endpoints, QUIC streams, path migration, and HTTP/3 consumers.

[Implementation verification](verification.md)
