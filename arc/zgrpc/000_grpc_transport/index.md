# grpc transport

## Artifacts

- [grpc.md](grpc.md) — Zgrpc: native gRPC over Zhttp with Zpb (formerly `arc/zgrpc/grpc.md`)

## Recovered documents

- [zhttp.md](recovered_zhttp.md)
- [zhttp.md](recovered_zhttp_f9f03ea1.md)

## Sessions

- **2026-10-17 19:37:47** — Update grpc.md for Zpb migration. Updated grpc.md for the migrated `zpb` module: includes, linkage, buffer limits, verification and ownership. Removed all `zprotoc` references. Checked local links and whitespace. Documentation only; no build needed. Committed and pushed to `origin/main`: `c1ce9398` — `zpb: use varint framing and add Go interop` Unrelated workspace changes remain uncommitted.
- **2026-10-17 19:54:53** — Clarify gRPC metadata catalogs. Yes—gRPC metadata travels as HTTP/2 headers and trailers. gRPC metadata documentation “Metadata name catalogs” in grpc.md:402 means compile-time collections of recognized header names for matching and dispatch. The intent is to reuse Zhttp’s existing header catalogs. Aligned `zrest`, `zjrpc`, `zmcp` and `grpc.md`: - Detected malformed protocol input terminates the affected stream/session without an error reply. - Malformed batches stop dispatch and cancel pending work. - Well-formed unknown methods/tools and application errors retain normal responses. Added regression cases.
- **2026-10-17 20:10:17** — Assess zhttp requirements for gRPC. No—the capabilities are mostly justified, but the prescribed implementation is broader than gRPC requires. zhttp.md mixes transport gaps, architectural refactoring, performance work and qualification into one prerequisite. Reviewed and repaired zhttp.md. Clarified: - Trailer command lifetime versus producer close and response retirement. - Body-turn results versus trailer admission. - Client replay-policy enforcement and per-attempt close. - Completed responses versus initial headers. - Receive limits versus existing fixed-output limits.
- **2026-10-17 20:33:44** — Update grpc.md for zhttp precursor. Updated grpc.md to assume the full Zhttp precursor is complete. It now specifies adapter contracts, removes transport work from delivery milestones, and resolves transport questions while preserving RPC-specific open issues. Checked whitespace, local links, code fences and question IDs. Only `grpc.md` was edited.
- **2026-10-17 22:06:21** — Add zgrpc interop/itest. Implemented the `zgrpc` foundation: build integration, catalogs, framing, verified protobuf decoding, and metadata utilities. All three new test binaries pass; Valgrind reports zero errors. The top-level build is still running. Implemented the H2 GOAWAY retirement fix and added an H3-failure no-replay regression. H3’s drain/replacement case passes ASan. Fresh GCC, Clang, sanitizer and interop runs are underway. Full qualification remains pending.
- **2026-10-18 08:49:48** — Show current directory. The existing implementation passes the expanded 31-group client integration fixture, including H2/H3 GOAWAY drain, replacement connections, and the H3 trust-failure transition. The same binary passes Valgrind Memcheck with zero errors or lost bytes. Stopped. The `grpc.md` goal is paused.
