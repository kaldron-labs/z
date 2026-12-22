# Zhttp utility programs

## Client requests

`zhttp` sends one GET by default. These examples use the JSON echo route in
[the Zrest example](../../zrest/README.md#json-echo-example).

```sh
zhttp -H 'X-Trace: local' --json '{"text":"hello"}' -o reply.json http://127.0.0.1:8080/echo
printf '{"text":"again"}' | zhttp -X POST -H 'Content-Type: application/json' \
  --data-binary @- -n 5 --rate 2/s --discard-response http://127.0.0.1:8080/echo
```

Use `-X` or `--request` to override the inferred method with GET, HEAD, POST,
PUT, PATCH, DELETE, OPTIONS or TRACE. Separate short options from their
arguments with a space. Repeat `-H` or `--header` to add fields. A supplied
field replaces a matching default. Use `-H 'Accept:'` to omit the default,
or `-H 'X-Empty;'` to send an empty field. Zhttp controls the authority,
framing and connection headers.

Choose one body option. The client reads up to 100 MiB once and shares
the bytes across requests. Use `@file` or `@-` for file or stdin input
with data and JSON options, except for literal `--data-raw`.

| Option | Default method | Body |
| --- | --- | --- |
| `-d`, `--data` | POST | Form data. File input drops CR, LF and NUL. |
| `--data-raw` | POST | Form data with literal leading `@`. |
| `--data-binary` | POST | Exact bytes with form content type by default. |
| `--json` | POST | Exact bytes with JSON Accept and Content-Type defaults. |
| `-T`, `--upload-file` | PUT | File path or `-` for stdin. |

Repeated data arguments of the same kind join with `&`. Repeated JSON
arguments concatenate. The separate `--put` workload generates a typed
record for each request and checks the echoed response.

Use `--rate 5/s` to start up to five requests per second or `--rate 3/10m`
for three per ten minutes. Units are `s`, `m`, `h` and `d`. A bare count
means requests per hour. The first request starts immediately. The client
paces submissions across all jobs, leaving retries to Zhttp. Rates above
1,000 per second run unrestricted. The overall `--timeout` includes the
wait between requests and defaults to 15 seconds.

## Zhttp executable boundary manifest

This manifest covers the complete program-only source closure:
`zhttp.cc` plus `zhttpput.hh` for `zhttp`, and `zhttpd.cc`,
`zhttpdutil.cc`, `zhttpd.hh`, and `zhttpput.hh` for `zhttpd`. Both programs
use the adjacent, non-installed `runtime.hh` semaphore bridge.
All reusable HTTP mechanism is provided by installed `Zhttp` headers.

The utilities configure scheduler and socket parameters before constructing the
multiplexer. The transport hubs own their receive allocators and register them
with the multiplexer before network use. Native allocation types and transport
headers stay in libZhttp.

### `zhttp.cc`

| Category | Top-level declarations | Application responsibility |
| --- | --- | --- |
| CLI parsing | `Http3Mode`, timeout defaults, `Options`, `usage`, `parseDrop`, `parseRate`, `prepare`, `validateOptions` | Declare, parse, validate, and document command-line workload and configuration choices. |
| Protocol-specific configuration | `Http2Mode`, `Http3Mode`, `parseMigrationLocal`, `migrationMode`, `migrationConfigured`, `migrationOnOpen`, `quicHeartbeat`, `mxParams` | Convert CLI values into multiplex, TLS, and QUIC configuration. Authority syntax is parsed by the shared `ZhttpURL` facility. |
| Workload selection | `RequestHeaders`, `ResponseHeaders`, `URL`, `MaxRedirects`, `BodyMax`, `ReqBuilder_`, `ReqBuilderQ`, `ReqBuilder`, `TxQ`, `Client`, `initReq` | Prepare custom requests or typed JSON PUT records, own the intrusive transmit queue, incrementally generate a bounded workload, and immediately retire responses without persistent archival. |
| Workload-specific request/response handling | `redirectStatus`, `resetResponse` | Interpret response status for output policy and reset application response state after a library-managed redirect. |
| Output-file handling | `HdrString`, `outputPath`, `closeBody`, `truncateOutputPath` | Select, open, truncate, write, and close response output files. |
| Reporting | `printMemDiag`, `hotLog`, `ReqLogCtx`, `reqLogCtx`, `reqLogPrefix`, `logFraming`, `logConnected_`, `logConnected` | Format application, framing, connection, memory, hash, and heap diagnostics. |
| CLI parsing | `main` | Wire logging and multiplex setup, construct public protocol configuration, start the bounded client workload, report completion, and select exit status. |

`Client` owns only application request intent, response consumption, the
Tx-owned request queue, incremental generation, and non-persistent archival.
It delegates output operations and reporting to the separately classified
helpers above; it owns no routing, attempt, transport, parser, pool, redirect,
fallback, or protocol lifecycle mechanism.

### `zhttpput.hh`

| Category | Top-level declarations | Application responsibility |
| --- | --- | --- |
| Workload-specific request/response handling | `String`, `Record`, `Record::JSON`, `equals`, `load` | Define the shared typed JSON PUT record and its `ZfJSON` encode/decode validation. |

### `zhttpd.cc`

| Category | Top-level declarations | Application responsibility |
| --- | --- | --- |
| CLI parsing | `usage`, `loadOptions` | Validate and document command-line choices. |
| Protocol-specific configuration | `parseDrop`, `migrationMode`, `quicHeartbeat`, `mxParams`, `ReqBodyMax`, `ReqHeaders`, `FixedRespHeaders`, `Server` | Convert CLI values into multiplex, TCP, TLS, QUIC, and public server configuration. |
| Workload-specific request/response handling | `ResBuilder_`, `ResBuilderQ`, `ResBuilder`, `Parser`, `App` | Copy callback-scoped request data, preserve request order through the application WorkQ, plan responses, and submit intrusive response Builders with `Route::send()`. |
| Reporting | `printMemDiag` | Format memory, hash, and heap diagnostics. |
| Workload selection | `prepareProcess` | Apply the selected foreground/daemon process policy. |
| CLI parsing | `main` | Make trap registration, logging, workload state, public `Zhttp::Server`, wait policy, teardown, and process exit status explicit. |

`App::listening`, `App::listenFailed`, `App::connected`, and
`App::disconnected` are reporting callbacks; the `App` type does
not own listener state or lifecycle decisions.

### `zhttpdutil.cc`

| Category | Top-level declarations | Application responsibility |
| --- | --- | --- |
| Protocol-specific configuration | `ZtEnumImplNS(Http2Mode)` | Materialize the static server's CLI HTTP/2 mode mapping out of line. |

### `zhttpd.hh`

| Category | Top-level declarations | Application responsibility |
| --- | --- | --- |
| CLI parsing | `CLI`, `Http2Mode`, `Forward`, `Options`, `parseForward`, `parseAuth`, `loadOptions`, `validate` | Define and validate static-server workload options. |
| Workload selection | `FileChunk`, `MimeFileMax`, `DateBufSize`, `DirEntriesBuiltin`, `DirNameBuiltin`, `HdrString`, `PathOffsets`, `State`, `initFileState` | Own bounded static-workload configuration and state. |
| Workload-specific request/response handling | `ResponsePlan`, `MimeMap`, `StaticPlanner`, `isspace__`, `lower__`, `lower`, `ieq`, `httpDate`, `parseHTTPDate`, `pathComponent`, `decodeNormalizePath`, `staticPath`, `htmlEsc`, `hostName`, `constTimeEqual`, `basicAuthValue` | Plan authorization, redirects, normalized static paths, MIME, conditional and range responses, directory listings, and response metadata. URL and request-target splitting is reusable Zhttp mechanism. |
| Output-file handling | `fileChunks`, `sendSpanChunks` | Bound response-file and generated-body chunks presented to the public server body sink. |
| Reporting | `LogSink` | Format and emit workload access records. |
| Workload selection | `Application` | Share static-file workload/configuration mechanics with QIR without owning signal, wait, logging, or process lifecycle policy. |

### `runtime.hh`

| Category | Top-level declarations | Application responsibility |
| --- | --- | --- |
| Process mechanics | `ZhttpUtil::Runtime` | Provide only the local semaphore post/wait bridge; each `main` visibly owns trap registration, timeout/diagnostic policy, and teardown. |

The automated `ZhttpBoundaryTest` rejects native transport headers, internal
link calls, parser/builder selection, HPACK/H2 frame/session/wire code,
application-local ALPN manipulation, discovery/cache/pool machinery, blocking
coordination, old borrowed-span body callbacks, and program-local
hub/runtime coordinators in this closure.
It also derives executable sources from `Makefile.am` and quoted local-header
edges from the reviewed files, rejecting any unreviewed addition to the
program-only closure.

Both HTTP utilities intentionally select `Zhttp::AllProfiles`. Their public
headers contain typed catalog, parser, builder and queue adapters. Private wire,
compression, transport and request coordination implementations belong to
libZhttp. Async response work retains `Route<ResBuilder>` with the request
sequence; it does not retain a typed native link.
