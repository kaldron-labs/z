# rename zu io uses in zi


## Sessions

- **2026-11-26 16:32:22** — Rename Zu::IO uses in zi. Replaced every `Zu::X` reference in `zi` where `X` is a `Zu::IO` enum value (`OK`, `EndOfFile`, `IOError`, or `NotReady`) with `Zi::X`. The `zi` library and test binaries build successfully. The focused ring and log tests pass. The full `zi` test suite still has failures in `ZiEventLoopTest`, `ZiIPTest`, `ZiMxLoopTest`, and `ZiResolverTest`.
