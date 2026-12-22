# Zrest OAuth interoperability fixtures

## Overview

Native authorization-code/PKCE client and in-memory OAuth server, with authenticated ping workload across HTTP/TLS/QUIC profiles. These are test applications with their own route catalogs and lifecycle.

## Interface

- [zrestoauth.hh](./zrestoauth.hh): URI/JSON schemas for authorization, code exchange, refresh, revocation, discovery, tokens, claims, JWK/JWKS and ping/pong. Issuer paths are `/oauth2/{app}`; endpoints use `/oauth2/{app}/v1/{endpoint}`; discovery uses `/.well-known/oauth-authorization-server/oauth2/{app}`; resource path is `/api/ping`.
- [zrestoauth.cc](./zrestoauth.cc), `Options`: defaults issuer/resource to HTTPS localhost port 8443, application `ping`, client `zrest-native`, scope `ping`, browser `xdg-open`, callback timeout 30 seconds and request timeout 15 seconds. Workload, concurrency, CA, protocol, retry, interval and diagnostic options are declared in its CLI schema; no positional arguments are accepted.
- [zrestoauthd.cc](./zrestoauthd.cc), `Roots`: authorization GET/POST, token/revoke POST, keys/discovery and ping routes. `Options` configures listener/TLS/protocol, credentials, state limits, access/refresh lifetimes, logging and process behavior. `App` manages application activation and suspension; main activates `ping` and `other`.
- [Interop build](../interop/CMakeLists.txt) defines `zrestoauth` and `zrestoauthd` against the framework REST/transport stack.

## Invariants

- Client `validURL` requires HTTPS unless development HTTP explicitly permits literal loopback addresses; issuer/resource share scheme, and discovery endpoints must match issuer origin and expected paths. `loadJSON` requires bounded, complete JSON and the expected content type; discovery/token parsing additionally requires `no-store`. The client validates the keys URL but does not fetch JWKS or verify access-token claims. [zrestoauth.cc](./zrestoauth.cc)
- `CallbackApp::request` rejects unknown/duplicate callback fields and consumes the first syntactically accepted code/error callback; main then verifies state/issuer. PKCE uses independently generated verifier/state material and S256. `tokenResponse` validates Bearer type, token bounds, expiry and scope. [zrestoauth.cc](./zrestoauth.cc)
- Server `AppState::init` retains application state and snapshots active admission. Authorization permits registered explicit-port HTTP loopback `/callback` redirects, supported scopes, and S256. Browser transactions and authorization codes are one-use; POST consumes the transaction before credential/decision checks, and code exchange consumes a valid code before issuance. [zrestoauthd.cc](./zrestoauthd.cc), `App::authorize` and `App::token`.
- Refresh rotation marks the old grant inactive before replacement issuance; replay revokes its family. JWT validation checks canonical segments, claims, issuer/audience/time and ES256 signature; ping requires a live unrevoked access/family record and ping scope. Revocation succeeds for unknown tokens belonging to a known client. [zrestoauthd.cc](./zrestoauthd.cc), `App::token`, `jwtVerify`, `App::ping`, and `App::revoke`.
- Client workload sends bounded waves, refreshes near expiry, and retries a wave's 401 responses once after refresh. Cleanup accepts revocation status zero as well as 200; success still requires all requested pongs and no interrupt. Server completion follows a qualifying revocation response after enough pongs; pongs alone do not terminate it. [zrestoauth.cc](./zrestoauth.cc), `main`; [zrestoauthd.cc](./zrestoauthd.cc), `App::responseComplete`.

## Side Effects

- Client main starts network/scheduler/logging facilities and a loopback callback server. `openBrowser` starts the configured browser with the authorization URL and an optional child-specific CA setting; browser wait has no timeout or exit-status validation. The client exchanges code/refresh/revocation forms, sends Bearer requests, and clears token/state storage during shutdown. [zrestoauth.cc](./zrestoauth.cc)
- `Application::init` generates P-256 keys and random key IDs. Server handlers allocate/mutate browser/code/refresh/family/access records and ordered expiry indexes; `Application::expire` removes expired entries. Authorization renders HTML and secure HttpOnly SameSite cookies; token issuance signs JWTs; revocation mutates family/access flags. [zrestoauthd.cc](./zrestoauthd.cc)
- Server `prepareProcess` may initialize daemon/PID state. Main opens selected listeners/logs and optional QUIC key logs, installs signal handling and can print diagnostics; event-FD hooks write listener/result bytes. Shutdown waits for server stop and finalizes the multiplexer; exit checks errors and completed pongs. [zrestoauthd.cc](./zrestoauthd.cc)

## Verification

See the [interop matrix](README.md) for build and test instructions.
