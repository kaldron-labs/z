# Codex conversation

## User

`zdf` now supports strings, bytes, dictionary strings, 128bit decimals (38,18), and 64bit doubles. it also supports bulk operations. `zarrow` has been implemented for Arrow interoperability. read `arc/zdf/002_compat` for context. evaluate the following questions:
1. should `zdf` depend on `zarrow` and use Arrow format for bulk operations?
2. considering the answer to 1., how should `zdf` and `zarrow` be integrated?

## Assistant

I’ll use the Z development skill index and the compatibility archive to trace how `zdf` handles bulk data today, then compare that with what `zarrow` can share or convert.

## Activity

    $ git status --short; cat skills/z-skills/SKILL.md docs/guidelines.md; ls arc/zdf/002_compat; ls zdf zarrow; ls {zdf,zarrow}/{,docs/}GUIDELINES.md; cat arc/index.md | head -110; wc -l docs/{cpp,style,framework,build}.md
     M TODO.md
     M zcomp/lz4/UPSTREAM.md
    ?? arc/zcomp/001_sizing_api_audit/2026-12-17_DRIFT_REPORT.md
    ?? arc/zdf/013_zcomp/
    ?? arc/zdf_cuda/
    ---
    name: z-skills
    description: Select a repository development skill when a user asks which Z workflow fits a task or where to find its instructions.
    ---
    
    # Find a Z development skill
    
    Match the requested outcome to a row and open that skill’s `SKILL.md`. Follow
    its links as the work requires them. For a question about which skill to use,
    give the matching file and explain when to use it. For a request to do the
    work, follow the selected skill within the requested scope.
    
    | When the user wants to… | Read |
    | --- | --- |
    | Trace current behavior or establish an EGM directory contract | [discovery](../discovery/SKILL.md) |
    | Turn a goal into agreed requirements | [requirements](../requirements/SKILL.md) |
    | Draft a plan or run a design review | [planning](../planning/SKILL.md) |
    | Define slice boundaries, dependencies, and acceptance criteria | [project-constraints](../project-constraints/SKILL.md) |
    | Resolve open questions or simplify an existing plan | [planning-clarification](../planning-clarification/SKILL.md) |
    | Decide which protocol validations and interoperability checks belong in a plan | [protocol-validation](../protocol-validation/SKILL.md) |
    | Implement an approved plan | [implementation](../implementation/SKILL.md) |
    | Review a diff for API consistency, scope and runtime cost or audit an implementation against its plan | [verification](../verification/SKILL.md) |
    | Run a task autonomously with authorized system and network access, out-of-sandbox execution, and `sudo` | [yolo](../yolo/SKILL.md) |
    | Choose build and test milestones | [build-and-test](../build-and-test/SKILL.md) |
    | Check code against repository policy or investigate a flagged violation | [audit](../audit/SKILL.md) |
    | Simplify a completed implementation and correct regressions | [optimization](../optimization/SKILL.md) |
    | Check for design drift or resume work after a goal changes | [maintenance](../maintenance/SKILL.md) |
    
    If a sibling skill is missing from this table, check its frontmatter description.
    
    When editing this index or adding a workflow, run
    `scripts/zverify skills` to check maintained links and agent
    discovery routes. On native Windows use `scripts/zverify.ps1`.
    # Z framework engineering principles
    
    Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).
    Read before code changes; consult the map for task-specific rules.
    
    **Act as a principal software engineer who is a leading global expert
    in performance-oriented low-latency C++ systems and network programming.**
    
    ## Target systems
    - compilers: current gcc, clang
    - CPU: x64 intel/amd, ARM
    - OS: linux, windows
    
    ## General principles
    - time-to-market / engineering velocity is less important than:
      - design/implementation integrity
      - run-time performance
    - latency is more important than throughput
    - copying and heap memory allocations are minimized
      - where heap allocations are necessary, they use tunable heaps, except for
        objects managed by `ZmSingleton` or `ZmSpecific`
    - dependent compatibility is a non-goal unless otherwise directed
      - propagate breaking API changes to dependent code
      - do not use shims, forwarders or other such techniques for legacy compatibility purposes
    - software must be capable of running 24x7 indefinitely without process kill
      - prohibit monotonically growing memory consumption
      - all long-lived containers must be actively garbage collected
    - shutdown/teardown must be graceful and clean of leaks
    - no background garbage collection or scanning for GC
      - garbage collection must be deterministic, timely and not timer-based
    - intrusive reference counting and container nodes
    - sharding:
      - controlled thread creation
      - threads dedicated to specific work and thread-affined data
      - fast inter-thread communication with ring buffers
    - asynchronous continuation-based functional style
    - Each I/O workload owns its `ZiMultiplex` for the lifetime of that workload.
      Register its buffer allocators on that multiplexer at startup. The owning
      hub retains the registrations and exposes accessors to its callers.
      Static multiplexers, temporary multiplexers, and multiplexers created
      solely to obtain allocators are prohibited. The restriction also applies
      when another object owns the multiplexer.
    
    ### No dogma
    - immutability
      - pervasive immutability is a non-goal
      - mutability is encouraged if it benefits performance
        - example: in-place encrypt plaintext, decrypt ciphertext for TLS
        - example: in-place decoding of strings in JSON parsing
    - type punning and undefined behavior
      - avoiding UB that is purely theoretical or limited to non-targeted systems is a non-goal
      - UB type punning is endorsed unless it actually creates a **tangible correctness or security risk** for targeted systems
    - not header-only
      - **intentionally** not header-only
      - Z libraries are traditional hybrid builds
        - headers with accompanying binary versioned shared libraries / DLLs
    - intrusive + intrinsic
      - non-intrusive or extrinsic storage is a non-goal (no STL containers)
    - sentinel values
      - sentinel values for logical null or false, not extrinsic booleans
    - Postel's Law, unabashedly
      - “Be conservative in what you send, be liberal in what you accept.”
      - conformance policing is a non-goal
      - elide all excessive correctness and validation in favor of performance
      - this principle applied to all protocols and formats for maximum resilience
    clickhouse.md
    feed_inputs.md
    index.md
    influxdb.md
    kdb.md
    questdb.md
    research.md
    timescaledb.md
    victoriametrics.md
    zarrow:
    README.md
    interop
    itest
    src
    test
    
    zdf:
    EGM.md
    Makefile
    README.md
    TODO
    example
    itest
    src
    test
    ls: cannot access 'zdf/GUIDELINES.md': No such file or directory
    ls: cannot access 'zdf/docs/GUIDELINES.md': No such file or directory
    ls: cannot access 'zarrow/GUIDELINES.md': No such file or directory
    ls: cannot access 'zarrow/docs/GUIDELINES.md': No such file or directory
    # Z work archive
    
    Each module index lists numbered iterations. Dates mark the earliest evidence of work or its addition to the archive. Iteration indexes summarize the work and link to supporting artifacts. The build and repository sections cover work shared across modules.
    
    - [arc](arc/index.md)
    - [build](build/index.md)
    - [repository](repository/index.md)
    - [skills](skills/index.md)
    - [zarrow](zarrow/index.md)
    - [zcomp](zcomp/index.md)
    - [zdash](zdash/index.md)
    - [zdb](zdb/index.md)
    - [zdb_pq](zdb_pq/index.md)
    - [zdb_sl](zdb_sl/index.md)
    - [zdbus](zdbus/index.md)
    - [zdf](zdf/index.md)
    - [ze](ze/index.md)
    - [zf](zf/index.md)
    - [zfb](zfb/index.md)
    - [zfix](zfix/index.md)
    - [zgrpc](zgrpc/index.md)
    - [zhttp](zhttp/index.md)
    - [zi](zi/index.md)
    - [zjrpc](zjrpc/index.md)
    - [zm](zm/index.md)
    - [zmcp](zmcp/index.md)
    - [zmqp](zmqp/index.md)
    - [zpb](zpb/index.md)
    - [zpkt](zpkt/index.md)
    - [zquic](zquic/index.md)
    - [zrest](zrest/index.md)
    - [zrl](zrl/index.md)
    - [zt](zt/index.md)
    - [ztc](ztc/index.md)
    - [ztcp](ztcp/index.md)
    - [ztls](ztls/index.md)
    - [zu](zu/index.md)
    - [zum](zum/index.md)
    - [zutcp](zutcp/index.md)
    - [zv](zv/index.md)
    - [zverify](zverify/index.md)
    - [zws](zws/index.md)
      201 docs/cpp.md
      315 docs/style.md
      459 docs/framework.md
      277 docs/build.md
     1252 total
    ✓ • 0ms

## Activity

    $ cat skills/{discovery,planning}/SKILL.md; cat arc/zdf/002_compat/index.md arc/{zdf,zarrow}/index.md; wc -l arc/zdf/002_compat/*.md {zdf,zarrow}/README.md; rg '^#' docs/{cpp,style,framework,build,io}.md
    ---
    name: discovery
    description: Understand existing Z code, dependencies, and directory contracts before proposing a change.
    ---
    
    # Discovery and research
    
    Follow the [shared EGM guidance](../EGM.md).
    
    Research the existing code and dependencies before making claims about them.
    Document what exists, how components interact, and actual file/line references;
    keep observed behavior separate from proposed changes. Refresh evidence instead
    of relying on remembered code or stale documentation. Exclude ignored files.
    
    When directory documentation needs to be established, use:
    
    ```text
    $egm-bootstrap <target-subtree>
    ```
    
    Use EGM's directory contract workflow with `target_filename=EGM.md` to preserve
    existing READMEs and documentation. Consult the relevant EGM contracts and verify
    them against current source code.
    
    ## C++ source navigation
    
    Use `global -p` to locate the checkout's tag database and `global -P` to list
    indexed files. Use `global -dx SYMBOL` for definitions and
    `global -rx SYMBOL` for references. From the root, build a missing database with
    `gtags --gtagsconf "$PWD/gtags.conf"` or update it with
    `global --gtagsconf "$PWD/gtags.conf" -u`. Read the original source at a macro
    invocation and search the checkout for relevant sites missing from the index.
    ---
    name: planning
    description: Draft, revise, or review plan.md from a Z concepts brief and resolve EGM design findings.
    ---
    
    # EGM drafting, review, and resolution
    
    Follow the [shared EGM guidance](../EGM.md).
    
    ```text
    $egm-draft concepts_brief.md
    ```
    
    Use EGM's design template and section-by-section drafting workflow. Supply the
    [project constraints](../project-constraints/SKILL.md), `goal.md`, relevant code, and any existing plan and
    feedback as context. EGM normally writes `design_draft.md`. Once drafted, move
    that document to `plan.md` before review and keep `plan.md` as the single working
    design and implementation plan thereafter. When revising an existing `plan.md`,
    target it explicitly rather than creating a competing draft. Do not overwrite an
    existing plan without incorporating its decisions and details.
    
    ```text
    $egm-review plan.md
    $egm-resolve
    ```
    
    Run EGM's software design review: initial zoom-out, comprehension, design critique,
    intermediate zoom-out, and implementation readiness. Resolve the resulting
    reports in the drafting conversation with `$egm-resolve`, identifying `plan.md`
    and the actual report paths. Apply the author's resolutions, then re-review as
    needed. Read `plan.feedback.md` if present. Preserve stable question numbers and
    resolved answers through every revision.
    
    For a focused review against selected standards, use:
    
    ```text
    $egm-review-loop Review plan.md against the applicable repository guidelines and the project constraints in skills/project-constraints/SKILL.md; select the relevant reviewers and standards.
    ```
    
    Use the installed skill's convergence and approval rules. Before implementation,
    obtain approval of `plan.md`, with requirements, design, phased work, tests,
    acceptance criteria, and resolved blocking questions all recorded in the
    document. [Verify the implementation](../verification/SKILL.md) separately.
    
    Apply the [planning and clarification workflow](../planning-clarification/SKILL.md) and, for protocol work, the [protocol requirements](../protocol-validation/SKILL.md).
    
    Run `scripts/zverify PATH_TO_DOCUMENT` on the plan or requirements
    document before handing it back. On native Windows use `scripts/zverify.ps1`.
    # Time-series server API compatibility
    
    `codex resume 01a26576-7f4d-7400-86c0-d251b8be757e`
    
    The [feasibility comparison](research.md) evaluates six client-facing APIs against the Z framework and Zdf. It compares prototype feasibility, customer-facing feeds, pull and push queries, and migration tooling. Each report identifies the work and interoperability checks needed for a customer cutover.
    
    [Feed input matrix and Zdf implementation priorities](feed_inputs.md) compares recurring formats, connectors and server protocols.
    
    - [InfluxDB](influxdb.md)
    - [TimescaleDB](timescaledb.md)
    - [ClickHouse](clickhouse.md)
    - [QuestDB](questdb.md)
    - [VictoriaMetrics](victoriametrics.md)
    - [kdb+](kdb.md)
    # zdf
    
    - [000 · Test backends](000_test_backends/index.md) · 2026-12-10
    - [001 · Zdf overhaul](001_overhaul/index.md) · 2026-12-11
    - [002 · Time-series server API compatibility](002_compat/index.md) · 2026-12-11
    - [003 · Typed CSV import](003_csv_import/index.md) · 2026-12-11
    - [004 · Runtime dataframe schemas](004_runtime/index.md) · 2026-12-14
    - [005 · Native integer series and codec histograms](005_int/index.md) · 2026-12-16
    - [006 · Parquet import and export](006_parquet/index.md) · 2026-12-15
    - [007 · Zdf use of the Zdb storage contract](007_zdb_boundary_audit/index.md) · 2026-12-16
    - [008 · Performance audit against December 10](008_dec10_performance/index.md) · 2026-12-16
    - [009 · cuDF and Zdf](009_cudf/index.md) · 2026-12-16
    - [010 · Snappy support and Parquet writer compression](010_snappy/index.md) · 2026-12-16
    - [011 · Dictionary-compressed string series](011_strings/index.md) · 2026-12-16
    - [012 · Parquet compression with csnappy](012_csnappy/index.md) · 2026-12-16
    - [014 · Direct String and Bytes series with optional compression](014_bytes/index.md) · 2026-12-16
    - [015 · Projected dataframe tuples](015_projected_tuples/index.md) · 2026-12-16
    - [016 · Zdf terminology audit](016_terminology/index.md) · 2026-12-16
    - [017 · Zdf public API review](017_api_review/index.md) · 2026-12-17
    - [018 · Parquet compression through Zcomp](018_parquet_zcomp/index.md) · 2026-12-17
    # zarrow
    
    - [000 · Native Arrow interchange](000_init/index.md) · 2026-12-16
        25 arc/zdf/002_compat/clickhouse.md
        69 arc/zdf/002_compat/feed_inputs.md
        14 arc/zdf/002_compat/index.md
        26 arc/zdf/002_compat/influxdb.md
        39 arc/zdf/002_compat/kdb.md
        27 arc/zdf/002_compat/questdb.md
        49 arc/zdf/002_compat/research.md
        35 arc/zdf/002_compat/timescaledb.md
        27 arc/zdf/002_compat/victoriametrics.md
       870 zdf/README.md
        98 zarrow/README.md
      1279 total
    docs/io.md:# I/O ownership and lifecycle
    docs/io.md:## I/O errors
    docs/io.md:## I/O sharding
    docs/io.md:### Allocator registration
    docs/io.md:### I/O Function Organization
    docs/io.md:### Cross-Shard Handoffs
    docs/io.md:### Lifetime
    docs/io.md:### Teardown
    docs/io.md:### Slow Receivers
    docs/style.md:# Code layout and naming
    docs/style.md:## Code style
    docs/style.md:### Header layout
    docs/style.md:### Indentation
    docs/style.md:### Multiline layout
    docs/style.md:### Compact layout and alignment
    docs/style.md:#### Members guarded by a lock
    docs/style.md:#### Nested data members
    docs/style.md:### Class and struct shape
    docs/style.md:## Naming
    docs/style.md:### Length and abbreviations
    docs/style.md:### Casing and member prefixes
    docs/style.md:### Accessors
    docs/style.md:### Trailing underscores
    docs/style.md:### Vocabulary
    docs/style.md:### Standard function name vocabulary
    docs/cpp.md:# C++ language and portability
    docs/cpp.md:## Use of C++ language
    docs/cpp.md:### Core language
    docs/cpp.md:### Base class order
    docs/cpp.md:### Function pointer aliases
    docs/cpp.md:### Primitive integer types
    docs/cpp.md:### Static polymorphism and constraints
    docs/cpp.md:#### SFINAE parameter constraints
    docs/cpp.md:### ADL tagging
    docs/cpp.md:### Style
    docs/cpp.md:### Portability and compiler features
    docs/cpp.md:### Caller source location
    docs/cpp.md:### Enums
    docs/cpp.md:### Constant literals
    docs/cpp.md:## Use of STL and other dependencies
    docs/cpp.md:### Exceptions and Error Returns
    docs/cpp.md:## Windows
    docs/build.md:# Build, test, and development
    docs/build.md:## Build system
    docs/build.md:### CMake migration
    docs/build.md:### Source archive verification
    docs/build.md:### Module layout
    docs/build.md:### Build configuration
    docs/build.md:## Acceptance
    docs/build.md:## Debugging
    docs/build.md:## First checkout and configuration
    docs/build.md:## Linux-to-Windows CMake configuration
    docs/build.md:## Testing Guidelines
    docs/build.md:## Commit & Pull Request Guidelines
    docs/build.md:## Dependencies & Configuration Notes
    docs/framework.md:# Z framework facilities
    docs/framework.md:## Non-C++ scripts and programs
    docs/framework.md:### Third-party interoperability programs
    docs/framework.md:## Leveraging Key Z Framework Capabilities
    docs/framework.md:### Assertions
    docs/framework.md:### Type mechanics
    docs/framework.md:### Strings
    docs/framework.md:### Errors and events
    docs/framework.md:### Fixed and floating point
    docs/framework.md:### Compile-time data and matching
    docs/framework.md:### Storage and lifetime
    docs/framework.md:### Formatting
    docs/framework.md:### Metadata
    docs/framework.md:#### Reflection
    docs/framework.md:#### Native schemas and writable tuples
    docs/framework.md:#### Format adapters
    docs/framework.md:### Concurrency and sharding
    docs/framework.md:### Timers
    docs/framework.md:#### Timer Teardown
    docs/framework.md:### I/O and system integration
    docs/framework.md:### Tx streams
    docs/framework.md:### Dynamic modules
    docs/framework.md:### Containers and intrusion
    docs/framework.md:### Callbacks
    docs/framework.md:### Tests
    docs/framework.md:### Tracing and debug logging
    docs/framework.md:### Persistence
    docs/framework.md:#### Embedded time-series database
    ✓ • 0ms

## Assistant

I’m using the repository’s discovery workflow to check the archive’s assumptions against the current APIs and build dependencies.

## Activity

    $ cat skills/EGM.md; cat arc/zdf/002_compat/{research,feed_inputs}.md; cat arc/zarrow/000_init/index.md; global -p; global -P | grep -E '^ *(zdf|zarrow)/src/' | head -100
    # EGM guidance for Z
    
    Use the installed Elephant-Goldfish Model (EGM) plugin for requirements, design,
    planning, and document review. The Elephant keeps the project context and drafts;
    Goldfish reviewers receive the document and selected evidence in fresh conversation
    contexts. The author resolves trade-offs and approves the plan. This library adds
    Z-specific constraints and [implementation verification](verification/SKILL.md).
    Use EGM's workflows, templates, and review standards for the rest.
    
    Invoke skills in Codex with `$egm-...` as shown in the individual prompts (or select the corresponding
    skill in the skill picker). These are chat invocations, not shell commands.
    Read the installed skill's `SKILL.md` and its `docs/codex.md` integration guidance;
    discover their locations from the skill inventory rather than hard-coding a cache
    version. Preserve EGM's readiness, section approval, and resolution gates.
    
    Goldfish reviews must use fresh subagents: in Codex, set `fork_turns: "none"`
    (or `fork_context: false` where that is the available schema). Give reviewers
    explicit persona, standard, target, and supporting-source paths. Do not supply
    the drafting conversation or simulate independent reviewers in the parent context.
    Wait for completed reviews; report unavailable isolation or incomplete reviews.
    
    Paths in prompts are relative to the repository root. Read `AGENTS.md` and the relevant
    repository and module guidance before work. Planning is research and document
    editing only; implementation begins after the plan is approved.
    
    Sources: the installed EGM skill instructions and
    [upstream EGM](https://github.com/google/elephant-goldfish-model), especially its
    [Codex integration](https://github.com/google/elephant-goldfish-model/blob/main/docs/codex.md).
    # Feasibility of Zdf-backed time-series servers
    
    **Start with InfluxDB if the goal is to replace a telemetry writer's destination. Start with QuestDB if the demonstration must also query the stored data through a small HTTP API.** Both can use a text line-protocol decoder. InfluxDB gives a Telegraf writer a useful endpoint immediately. QuestDB lets an HTTP reader retrieve a typed result from a predeclared table without first implementing a general query language. VictoriaMetrics is a strong first choice specifically for an existing Prometheus pipeline.
    
    ## Comparison
    
    The unit of comparison is an unchanged client using documented configuration, writing to a single node and retrieving the data through a named upstream interface. Each row also identifies where that claim ends. **High** means the main new work for that workload is a codec and a bounded storage mapping. **Medium** means it also needs a protocol-specific index, evaluator or consistency mechanism. **Low** means a substantial database subsystem or a second database server stands between Zdf and the client. The ratings assume a preconfigured schema or tenant, one persistent Zdb backend, and the client settings in the linked report. None of the six has a rapid path to broad drop-in compatibility in this checkout. The ratings estimate relative implementation effort. No schedule or throughput was measured.
    
    | Target and report | Smallest useful client workflow | Feasibility for that workflow | Main obstacle to broad client compatibility |
    | --- | --- | --- | --- |
    | [InfluxDB OSS 2.x](influxdb.md) | Telegraf v2 line-protocol writes to one bucket, then a bounded InfluxQL read via the v1-compatible API | High for numeric appends, medium with duplicate-field merging and reads | Runtime field types, late point updates, Flux, and the distinct 3.x query APIs |
    | [TimescaleDB 2.x](timescaledb.md) | A PostgreSQL client runs a bounded UTC `time_bucket` aggregate on a predeclared table | Low for a standalone server. A PostgreSQL-hosted read-only adapter is a smaller, conditional option | PostgreSQL sessions, SQL, catalogs, MVCC and extension behavior are visible to clients |
    | [ClickHouse](clickhouse.md) | An HTTP client inserts `JSONEachRow` into one fixed table and queries a time range in the same format | Medium for the HTTP workload | Native TCP clients, binary types, SQL execution and MergeTree insert semantics |
    | [QuestDB](questdb.md) | Official sender writes text ILP over HTTP, then an HTTP SQL client reads trades by designated timestamp | High for fixed-schema appends and small scan-and-sort queries, including late trades | Efficient designated-time queries over large histories, schema changes, time-series SQL and PGWire clients |
    | [VictoriaMetrics](victoriametrics.md) | Prometheus Remote Write 1.0 sends scalar samples, then a client exports raw samples for an exact selector | Medium. The sample model fits, but the label catalog, Snappy decoder integration and raw export are additional work | Label discovery, MetricsQL evaluation, and cluster tenant routing |
    | [kdb+ 4.x](kdb.md) | A q client inserts a typed trade batch over TCP IPC and reads it with a bounded qSQL query | Medium for a fixed-schema IPC endpoint. Late trades append at the next offset | General q evaluation, keyed tables and joins, tickerplant subscriptions and replay |
    
    ## Shared feed inputs
    
    Kafka and CSV each reach all six products through different ingestion paths. RabbitMQ has five documented queue-ingestion paths through the ClickHouse RabbitMQ engine and four Telegraf-based routes. ClickHouse and QuestDB accept Parquet directly. Text InfluxDB Line Protocol gives Zdf three direct server endpoints with one reusable parser. The [feed input matrix](feed_inputs.md) counts built-in support, optional modules and external conversions separately and ranks the implementation work.
    
    ## Customer-facing drop-in compatibility
    
    A drop-in replacement has to serve the producers and consumers a customer already runs. **Feed** interfaces carry data into the database. **Query** interfaces return data or analysis, either on demand or by pushing results to subscribers. Both can use RPC, messages or streams. For each query stream, establish whether it ends with the current result set or continues delivering future events. The prototype ratings above cover only the named workload. The following table identifies additional contracts to inventory for a replacement.
    
    | Database | Feed interfaces | Pull queries and direct reads | Pushed or streamed query output | Migration tool or source format |
    | --- | --- | --- | --- | --- |
    | [InfluxDB OSS 2.x](influxdb.md#customer-interfaces-and-migration) | HTTP line-protocol batches | Flux and InfluxQL query endpoints | Streamed Flux results. Configured checks can push alert notifications to HTTP endpoints. | Per-bucket `export-lp` importer plus mappings, tasks and rules |
    | [TimescaleDB](timescaledb.md#customer-interfaces-and-migration) | SQL inserts and PGWire COPY data | PostgreSQL simple and prepared queries | COPY OUT streams a finite result. LISTEN/NOTIFY pushes channel events on commit. | Logical schema inventory and typed COPY of hypertable rows |
    | [ClickHouse](clickhouse.md#customer-interfaces-and-migration) | HTTP/native insert blocks, configured Kafka feeds | SQL over native/HTTP interfaces, named HTTP query handlers | Native result blocks or HTTP streaming. A configured materialized view can push results to Kafka. | Native or Parquet export plus DDL and any broker offsets |
    | [QuestDB](questdb.md#customer-interfaces-and-migration) | ILP over HTTP/TCP, version-specific QWP ingress | SQL over REST or PGWire | QWP WebSocket egress streams a submitted query's result. | CSV or Parquet export plus timestamp, symbol and deduplication metadata |
    | [VictoriaMetrics](victoriametrics.md#customer-interfaces-and-migration) | Remote Write and bulk import | MetricsQL, label/series discovery and raw export | Raw export streams stored samples. Deployments with vmalert can push evaluated alerts. | `vmctl vm-native` compatibility or a JSON-lines importer |
    | [kdb+](kdb.md#customer-interfaces-and-migration) | Typed IPC inserts or tickerplant updates | q/qSQL or named IPC functions. Insights also exposes structured HTTP retrieval. | Tickerplant subscriptions push future table/symbol updates. | Typed history export with symbol resolution, then tickerplant log replay |
    
    **Acceptance at cutover.** Replay an unchanged producer, pull reader and any push subscriber against both endpoints. Check wire types, timestamps, accepted/retried batches, result ordering, and the first observable event after reconnect. For a finite query stream, verify the final batch and completion. For a standing subscription, subscribe before writing a new matching and nonmatching row, then verify filtering and the reference delivery or replay guarantees. Include the management calls those clients actually make.
    
    **Migration acceptance.** Record the source snapshot boundary, import history with restartable checkpoints, and capture intervening writes up to cutover. Use a log position or broker offset when available. An event-time cutoff alone can miss late records. Where the source offers no suitable cursor, use a coordinated write pause or a reconciled overlap with source-specific duplicate handling. Preserve source event time and assign the Zdf primary write time locally. Verify counts per partition or series, representative queries, and the transition from imported history to live updates before switching endpoints.
    
    ## What the checkout provides
    
    - **HTTP and execution.** Zhttp provides server endpoints and streamed message bodies. Dispatch a decoded batch to the shard owning its series, serialize appends there, and cancel pending result reads when the HTTP request closes. Bound queued bytes and active series handles. The transport cannot supply a database's query language, authentication policy, or response format. [Zhttp server](../../../zhttp/src/ZhttpServer.hh#L172) · [HTTP interfaces](../../../zhttp/README.md) · [I/O ownership](../../../docs/io.md)
    - **Storage and range reads.** Zdf offers compressed fixed/integer, double and time columns. A typed dataframe can project fields by row offset or seek a nondecreasing time index and then read a bounded span. Standalone series can be opened by name at runtime. A reflected frame's field list is compiled in. External names, labels, types and nullability therefore need either a predeclared schema or a persistent catalog mapping them to short internal IDs. Frame-plus-field names have a 48-byte budget. Time offsets are signed, nonnegative nanoseconds from a persisted epoch. Choose an epoch covering the advertised range, or partition time. [Series creation](../../../zdf_db/src/ZdfDBStore.hh#L298) · [Time projection](../../../zdf_db/src/ZdfDBTable.hh#L814) · [Field types and limits](../../../zdf_db/README.md#field-and-codec-mapping) · [ID budget](../../../zdb/src/ZdbTypes.hh#L53)
    - **Visibility and recovery.** One writer owns a series at a time. A dataframe appends its columns sequentially. Failure can leave unequal lengths. Block headers and payloads are saved separately, and Zdb local commit acceptance precedes asynchronous persistence. For a durable response, one candidate is a recoverable batch record holding the data, replay position and visible end offset. Readers must obey that boundary. If recovered column lengths disagree, one repair is to replay the affected partition into fresh series, publish the new series IDs together, then retire the old generation once its readers finish. Prove the chosen backend's durable acknowledgment point before returning success. Stopping a writer alone cannot prove it. [Row append](../../../zdf_db/src/ZdfDBTable.hh#L247) · [Block save](../../../zdf_db/src/ZdfDBColumn.hh#L998) · [Zdb commit and barriers](../../../zdb/README.md#queries-and-barriers)
    - **Write time and event time.** In the proposed servers, the owning writer locally assigns the primary write time. A late observation takes the next row offset. Its client-supplied event time is a separate field that may go backward or repeat. Zdf supports this directly with synthetic `_time` and `write(row)`. Keep primary timestamps nondecreasing across writer sessions for ordered write-time lookup. A query for an old event-time window can match a row appended today, so scan the visible rows and filter on event time, sorting matches when the API requires it. An event-time index can accelerate that query. Duplicate identity follows each upstream API. [Dataframe writer](../../../zdf_db/src/ZdfDBTable.hh#L238) · [Zdf time fields](../../../zdf_db/README.md#timestamp-columns)
    - **Retention.** Expiration by event time can select rows throughout the append history. Zdf purge advances a logical head at block-group boundaries. Enforcing a time cutoff on reads and reclaiming the old payloads, catalog entries and indexes require additional work for long-running deployments. [Ordered lookup](../../../zdf_db/src/ZdfDBColumn.hh#L520) · [Purge implementation](../../../zdf_db/src/ZdfDBColumn.hh#L1144) · [Retention behavior](../../../zdf_db/README.md#retention-and-purge)
    
    ## How to interpret a successful prototype
    
    Pin the server release, client release and settings for each workload. Run the same client against upstream and Z. Compare decoded values, precision, ordering where guaranteed, visible rows after retries, response metadata, and whether the client retries or treats the request as final. A useful second run uses a persistent Zdb backend, reopens the files and repeats the read. Interrupt an acknowledged batch at each publication boundary to test any crash-recovery claim. Existing Zdf fixtures cover storage primitives and orderly reopen. The differential tests described in the six reports are proposed acceptance tests. This assessment used checkout `119510e15` and upstream API documentation on 2026-12-11. [Zdf test coverage](../../../zdf/test/README.md) · [Z interoperability guidance](../../../docs/testing.md)
    # Feed formats and protocols across six databases
    
    **The strongest shared live endpoint is text InfluxDB Line Protocol over HTTP. Three databases accept it directly. Kafka has the broadest reach as a live source (6/6), but only one of the six routes requires the database engine itself to consume Kafka. For bulk loading, build CSV and Parquet readers. All six have a CSV path. ClickHouse and QuestDB can ingest Parquet directly, and the other four have extension or preprocessing routes.**
    
    ## What recurs
    
    Each cell identifies one verified route into the target. **Direct** means the database has a documented ingestion operation for the input, including configurable server features. **Mapped** uses a built-in SQL or q function to convert the data to rows. **Adapter** requires a connector, extension, CLI, or collector. Each database counts once per row. A dash means no route counted in this survey. Counts measure implementation reach across the six products. Deployment frequency and data volume would require customer telemetry.
    
    | Source or format | InfluxDB OSS 2.x | TimescaleDB 2.x | ClickHouse | QuestDB | VictoriaMetrics | kdb+ 4.x | Reach |
    | --- | --- | --- | --- | --- | --- | --- | --- |
    | Kafka topic | Adapter · Telegraf consumer | Adapter · Kafka Connect PostgreSQL sink | Direct · Kafka table engine | Adapter · QuestDB Kafka Connect sink | Adapter · Enterprise vmagent | Adapter · KX kfk | **6/6** · 1 direct |
    | RabbitMQ queue (AMQP 0-9-1) | Adapter · Telegraf → ILP | Adapter · Telegraf → PostgreSQL | Direct · RabbitMQ table engine | Adapter · Telegraf → ILP | Adapter · Telegraf → ILP | — | **5/6 documented routes** · 1 direct |
    | CSV bulk input | Adapter · annotated CSV via influx CLI | Direct · COPY CSV | Direct · FORMAT CSV | Direct · CSV import | Direct · import/csv with column mapping | Mapped · q typed CSV loader | **6/6** · 4 direct |
    | Parquet bulk input | Adapter · Telegraf file parser | Adapter · optional pg_parquet | Direct · FORMAT Parquet | Direct · INSERT from read_parquet | Adapter · Telegraf file parser to ILP | Adapter · KX arrowkdb | **6/6 routes** · 2 direct, 2 optional database modules, 2 external conversions |
    | JSON records | Adapter · Telegraf JSON parser | Mapped · json_to_recordset | Direct · JSONEachRow | Adapter · Kafka sink JSON mapping | Direct · VM-shaped JSON lines | Mapped · q JSON decoder | **6/6** · 2 direct, with different record shapes |
    
    Kafka supplies topic records and offsets. Parquet describes file bytes. S3 supplies objects, credentials and object identity. An S3-to-ClickHouse Parquet load uses both a file reader and an object reader. Likewise a Kafka-to-QuestDB pipeline can decode JSON in Kafka Connect and emit ILP or QWP to QuestDB. Counting these once in each applicable row makes reuse visible. Adding the row totals would count some pipelines multiple times. [ClickHouse S3 and Parquet example](https://clickhouse.com/docs/data-modeling/schema-design) · [QuestDB Kafka sink](https://questdb.com/docs/connect/message-brokers/kafka/)
    
    ### RabbitMQ as a feed
    
    ClickHouse can subscribe to a RabbitMQ exchange through its RabbitMQ table engine and use a materialized view to insert the decoded messages. The other four documented paths can keep Telegraf as the queue consumer. Its AMQP 0-9-1 input parses message bodies and tracks delivery to the configured outputs. InfluxDB, QuestDB and VictoriaMetrics can receive the resulting line protocol. TimescaleDB can receive writes through Telegraf's PostgreSQL output. For classic kdb+ 4.x, a custom consumer could issue q IPC updates; a packaged RabbitMQ ingestion path was unverified and is excluded from the count. [ClickHouse RabbitMQ engine](https://clickhouse.com/docs/engines/table-engines/integrations/rabbitmq) · [Telegraf AMQP input](https://github.com/influxdata/telegraf/blob/master/plugins/inputs/amqp_consumer/README.md) · [InfluxDB integration](https://www.influxdata.com/integrations/amqp_consumer-influxdb/) · [PostgreSQL output](https://github.com/influxdata/telegraf/blob/master/plugins/outputs/postgresql/README.md) · [QuestDB output configuration](https://questdb.com/docs/connect/message-brokers/telegraf/) · [VictoriaMetrics output configuration](https://docs.victoriametrics.com/victoriametrics/data-ingestion/telegraf/)
    
    For Zdf, retain a deployed Telegraf consumer when its destination wire contract is supported. When replacing a consuming table engine, Zdf needs an AMQP client against the existing broker. Preserve exchange bindings, routing keys, queue identity, payload format and acknowledgment timing. Test the crash between a recoverable append and its consumer acknowledgment: RabbitMQ may redeliver the message, and the target's duplicate rules determine what readers see. The count covers queue ingestion; RabbitMQ Streams has a separate protocol and replay contract. [RabbitMQ consumer acknowledgments](https://www.rabbitmq.com/docs/confirms) · [RabbitMQ protocols](https://www.rabbitmq.com/docs/protocols)
    
    ### What goes in the message body?
    
    AMQP 0-9-1 routes opaque bytes and supports both publish/subscribe and work queues. Producer and consumer agree on the body encoding. ClickHouse's RabbitMQ engine selects a decoder with `rabbitmq_format`, for example `JSONEachRow`. Telegraf instead selects an input parser with `data_format` and its output plugin re-encodes the parsed metrics for the destination. The same RabbitMQ JSON message can therefore reach InfluxDB as line protocol and TimescaleDB as PostgreSQL rows. [RabbitMQ message model](https://www.rabbitmq.com/tutorials/amqp-concepts#message-attributes-and-payload) · [ClickHouse engine settings](https://clickhouse.com/docs/engines/table-engines/integrations/rabbitmq) · [Telegraf AMQP consumer](https://github.com/influxdata/telegraf/blob/master/plugins/inputs/amqp_consumer/README.md)
    
    | Destination | Representative batch the database accepts | How a dataframe maps to it |
    | --- | --- | --- |
    | InfluxDB OSS 2.x | Newline-separated line-protocol points in an HTTP write | Map columns to measurement, tags, typed fields and timestamp. Lines can have different field sets. [Write API](https://docs.influxdata.com/influxdb/v2/api/write/) |
    | TimescaleDB | PostgreSQL COPY text, CSV or binary tuples | The target table and COPY column list supply the schema. Binary COPY carries one tuple per row with PostgreSQL type-specific field encodings. [COPY format](https://www.postgresql.org/docs/17/sql-copy.html#SQL-COPY-FILE-FORMATS) |
    | ClickHouse | Native column blocks, Arrow IPC stream (`ArrowStream`), Parquet, or `JSONEachRow` | Native and ArrowStream carry typed columns. JSONEachRow sends one object per row. [Native](https://clickhouse.com/docs/interfaces/formats/Native) · [ArrowStream](https://clickhouse.com/docs/interfaces/formats/ArrowStream) · [Input formats](https://clickhouse.com/blog/data-formats-clickhouse-csv-tsv-parquet-native) |
    | QuestDB | QWP binary table blocks on supported versions, or ILP rows | A QWP ingress message can contain multiple table blocks with contiguous values per column. ILP encodes one row per line. The bulk loader can also insert from Parquet files. [QWP ingress](https://questdb.com/docs/connect/wire-protocols/qwp-ingress-websocket/) · [ILP](https://questdb.com/docs/connect/compatibility/ilp/overview/) · [Parquet loader](https://questdb.com/docs/query/functions/parquet/) |
    | VictoriaMetrics | Prometheus Remote Write protobuf batches or VM JSON lines | Map a frame to labeled numeric series. Each VM JSON line contains one metric's labels and parallel arrays of millisecond timestamps and values. A frame with several numeric measures typically becomes several series. [Remote Write 1.0](https://prometheus.io/docs/specs/prw/remote_write_spec/) · [VM JSON-line format](https://docs.victoriametrics.com/victoriametrics/#json-line-format) |
    | kdb+ 4.x | Serialized q table or list of typed column vectors as a q IPC call argument | Send a typed table to `insert`, or send the columns expected by the site's tickerplant update function. [Table serialization](https://code.kx.com/q/kb/serialization/) · [Bulk insert](https://code.kx.com/q/ref/insert/) |
    
    For a **new Zdf dataframe feed** where both endpoints are under our control, Arrow IPC streaming is a candidate for typed column batches. An independently decodable broker message can contain an Arrow stream with its schema, any required dictionaries, and one or more record batches. That lets a consumer decode a redelivered message after reconnect. Parquet serves file-oriented bulk loads. Existing customer queues keep their deployed payload format and schema. [Arrow IPC streaming format](https://arrow.apache.org/docs/format/Columnar.html#ipc-streaming-format)
    
    ## Which server endpoints recur
    
    These counts concern the bytes **received by the database**. A collector that translates an upstream protocol is listed separately. A customer can retain that collector if Z implements its destination endpoint.
    
    | Input at the server | Verified direct reach | What Z can share |
    | --- | --- | --- |
    | HTTP writes or bulk import | **4/6** · InfluxDB, ClickHouse, QuestDB, VictoriaMetrics | HTTP body streaming and connection lifecycle. The request paths, payloads, acknowledgments and partial-write rules depend on the target. [InfluxDB writes](https://docs.influxdata.com/influxdb/v2/api/write/) · [ClickHouse HTTP](https://clickhouse.com/docs/interfaces/http) · [QuestDB HTTP](https://questdb.com/docs/configuration/http-server/) · [VM import APIs](https://docs.victoriametrics.com/victoriametrics/url-examples/) |
    | Text InfluxDB Line Protocol (ILP) | **3/6** · InfluxDB, QuestDB, VictoriaMetrics | Escaping, tags, field types, timestamps and batching. InfluxDB identifies points by measurement, tag set and timestamp. QuestDB maps a line to a table row. VictoriaMetrics maps fields to labeled numeric series. Share the parser and test the three write behaviors separately. [InfluxDB point identity](https://docs.influxdata.com/influxdb/v2/write-data/best-practices/duplicate-points/) · [QuestDB ILP](https://questdb.com/docs/connect/compatibility/ilp/overview/) · [VM InfluxDB mapping](https://docs.victoriametrics.com/victoriametrics/integrations/influxdb/) |
    | PostgreSQL wire protocol for writes | **3/6** · TimescaleDB, QuestDB, ClickHouse's configurable PostgreSQL listener | Startup, message framing and reusable type codecs. Record the exact INSERT, bind or COPY operations each driver uses. Each peer has its own SQL and type coverage. [PostgreSQL protocol](https://www.postgresql.org/docs/current/protocol-flow.html) · [QuestDB PGWire](https://questdb.com/docs/connect/compatibility/pgwire/overview/) · [ClickHouse PostgreSQL interface](https://clickhouse.com/docs/interfaces/postgresql) |
    | Prometheus Remote Write | **2/6** · VictoriaMetrics, ClickHouse with its TimeSeries engine and configured handler | Snappy block and protobuf decoding for the negotiated version, labels and sample timestamps. InfluxDB 2.x also has a Telegraf bridge. Check ClickHouse feature status on the customer's release. [VM ingestion](https://docs.victoriametrics.com/victoriametrics/data-ingestion/) · [ClickHouse TimeSeries engine](https://clickhouse.com/blog/clickhouse-release-24-08) · [InfluxData's bridge](https://www.influxdata.com/blog/prometheus-remote-write-support-with-influxdb-2-0/) |
    
    OTLP metrics also recur in the observability pipelines. VictoriaMetrics accepts OTLP/HTTP metrics directly. Telegraf can receive OTLP for InfluxDB, and ClickStack can receive OTLP in a Collector that exports to ClickHouse. Those are three documented workflows with different server boundaries. Check which component owns the customer's OTLP URL before implementing a receiver. [VM OTLP](https://docs.victoriametrics.com/victoriametrics/integrations/opentelemetry/) · [Telegraf receiver](https://docs.influxdata.com/telegraf/v1/input-plugins/opentelemetry/) · [ClickStack architecture](https://clickhouse.com/videos/02-2026-webinar-managed-clickstack)
    
    ## Where the source or file is decoded
    
    - **InfluxDB OSS 2.x.** Telegraf can consume Kafka, decode JSON, or read a Parquet file into metrics. Its InfluxDB v2 output sends line protocol. The influx CLI likewise converts annotated CSV to line protocol. For Parquet, configure the event timestamp column explicitly or Telegraf uses parse time. [Kafka input](https://github.com/influxdata/telegraf/blob/master/plugins/inputs/kafka_consumer/README.md) · [JSON input](https://docs.influxdata.com/telegraf/v1/data_formats/input/json_v2/) · [Parquet input](https://docs.influxdata.com/telegraf/v1/data_formats/input/parquet/) · [CSV conversion](https://docs.influxdata.com/influxdb/v2/write-data/developer-tools/csv/)
    - **TimescaleDB.** The documented Kafka pipeline uses a sink that inserts into PostgreSQL. CSV loads through COPY. A SQL loader can turn a JSON array into typed rows. A self-hosted installation that permits the pg_parquet extension can use its Parquet COPY support, including S3 files. Validate extension availability and hypertable inserts on the deployment. [Kafka sink](https://www.tigerdata.com/blog/create-a-data-pipeline-with-timescaledb-and-kafka) · [Hypertable CSV load](https://www.tigerdata.com/docs/deploy/self-hosted/backup-and-restore/logical-backup) · [JSON record mapping](https://www.postgresql.org/docs/current/functions-json.html) · [pg_parquet](https://github.com/CrunchyData/pg_parquet)
    - **ClickHouse.** Its Kafka table engine can own the consumer group. Customers can instead run an external sink that issues ClickHouse inserts. CSV, JSONEachRow and Parquet are input formats for those inserts. ClickHouse also documents loading Parquet objects from S3. [Kafka engine](https://clickhouse.com/docs/integrations/kafka/kafka-table-engine) · [Kafka Connect sink](https://clickhouse.com/blog/kafka-connect-connector-clickhouse-with-exactly-once) · [Input formats](https://clickhouse.com/blog/data-formats-clickhouse-csv-tsv-parquet-native) · [Parquet](https://clickhouse.com/docs/interfaces/formats/Parquet)
    - **QuestDB.** Kafka Connect can decode JSON and send the configured QuestDB write protocol. CSV has an HTTP import route. The SQL loader can read a Parquet file within the server's configured root and insert it into a table. A designated timestamp, symbol dictionary or deduplication key still needs an explicit destination schema. [Kafka transport and JSON mapping](https://questdb.com/docs/connect/message-brokers/kafka/) · [CSV import](https://questdb.com/docs/connect/compatibility/import-csv/) · [Parquet import](https://questdb.com/docs/query/functions/parquet/)
    - **VictoriaMetrics.** Enterprise vmagent can consume Kafka and forward samples. The database accepts CSV with a format mapping and JSON lines containing a metric, values and timestamps. The Parquet path in the matrix is a composition of two documented interfaces: Telegraf parses the file and forwards metrics to VM's InfluxDB-compatible input. The database receives ILP. [Kafka receiver](https://docs.victoriametrics.com/victoriametrics/integrations/kafka/) · [Bulk input formats](https://docs.victoriametrics.com/victoriametrics/url-examples/) · [Telegraf Parquet parser](https://docs.influxdata.com/telegraf/v1/data_formats/input/parquet/) · [Telegraf-to-VM configuration](https://docs.victoriametrics.com/victoriametrics/data-ingestion/telegraf/)
    - **kdb+ 4.x.** KX publishes a Kafka adapter around librdkafka and a separate Arrow/Parquet module for classic kdb+. A q loader can parse CSV or JSON, assign q types and insert the resulting table. Customers that keep those loaders can continue sending typed q IPC calls to Zdf. The Kafka callback and its q code determine the actual message schema. [KX Kafka adapter](https://github.com/KxSystems/kafka/blob/v1.6.4/README.md) · [KX arrowkdb](https://github.com/KxSystems/arrowkdb/blob/1.4.1/README.md) · [q CSV loader](https://code.kx.com/q/ref/file-text/) · [q JSON decoder](https://code.kx.com/q/ref/dotj/)
    
    ## Zdf implementation priorities
    
    1. **For unchanged live producers, start with HTTP + text ILP.** One decoder gets three real endpoints and can preserve existing Kafka-to-ILP connectors. Use the owning writer's local time for the primary index and retain the producer timestamp as a separate field. Replay the same late observation, duplicate and mixed batch against each peer to establish the expected visible rows and acknowledgment. [Zhttp server](../../../zhttp/src/ZhttpServer.hh) · [Zdf write-time assignment](../../../zdf_db/src/ZdfDBTable.hh#L238)
    2. **For migration, prioritize typed CSV and Parquet.** Reuse ZfCSV and the Zdf CSV example for parsing and batched input. Add a Parquet row-group reader with explicit mappings for nullability, unsigned ranges, decimals, timestamp units and symbols. Keep local-file and S3 acquisition separate so the same reader can handle both. Verify that a resumed import preserves source values and each customer's duplicate rules. ZfJSON can also support the typed JSON and JSON-lines adapters; each needs its own record mapping. [ZfCSV](../../../zf/src/ZfCSV.hh) · [Zdf CSV example](../../../zdf_db/example/zdfimport.cc) · [ZfJSON](../../../zf/src/ZfJSON.hh) · [Zdf column types](../../../zdf_db/README.md#field-and-codec-mapping)
    3. **Add a Kafka consumer when Zdf is to own the feed.** Reuse the payload decoders for the formats actually present on customer topics. Check topic, partition, key, serializer, schema registry and offset ownership before choosing JSON, Avro, Protobuf or another decoder. Checkpoint each partition against the recoverable Zdf batch and test restart between data publication and offset commit. If the customer's connector stays, implement and test its destination protocol first. [QuestDB connector configuration](https://questdb.com/docs/connect/message-brokers/kafka/) · [ClickHouse connector semantics](https://clickhouse.com/blog/kafka-connect-connector-clickhouse-with-exactly-once)
    4. **Let actual producer traffic select the next endpoint.** Remote Write serves metrics pipelines, PGWire serves SQL writers, and typed q IPC serves tickerplant and q clients. ClickHouse Native and QuestDB QWP likewise matter when a selected driver uses them. A reusable Parquet or JSON decoder saves implementation work but cannot satisfy any of those wire contracts alone. [Database and driver compatibility reports](research.md#customer-facing-drop-in-compatibility)
    
    This is a documentation-based assessment of available ingestion paths. Connector versions, optional modules and cross-product combinations need interoperability tests before making a drop-in compatibility claim.
    # 000 · Native Arrow interchange
    
    The [goal](goal.md) explores Arrow support for Zdf. The
    [design draft](design_draft.md) covers the standalone `zarrow` library
    for native Z batches, IPC streams and files. Live subscribers can read
    Arrow IPC over shared memory without Zdf. Subscribers that record the
    feed in Zdf depend on it for storage. A separate adapter will export
    historical and live data from Zdf.
    
    The [implementation plan](plan.md) applies the [Z value conversions](conversions.md)
    immediately on import and uses [Zcomp](../../../zcomp/README.md) to
    read and write Zstandard and LZ4 Frame buffers in IPC streams and files.
    These decisions supersede the original round-trip and compression goals.
    
    ## Implementation readiness after Zdf phase 014
    
    The [Stage 9 reassessment](review_zdf_014/implementation_readiness_report.md)
    assumes [direct text and bytes](../../zdf/014_bytes/plan.md) are complete.
    The revised [callback contract](plan.md#callback-lifetimes) follows Zdf
    without linking it. Consumers copy borrowed raw data and move decoded
    storage to retain it. The plan now covers input retirement, cancellation
    and mapping close. The [review status](review_zdf_014/implementation_readiness_report.md#follow-up)
    identifies the remaining work, including unsupported Arrow type handling.
    The review includes [proposed edits and tests](review_zdf_014/goldfish_review_report.md)
    and a [snapshot of Arrow's schema](review_zdf_014/Schema.fbs.txt).
    
    ## Feature specification review
    
    The [consolidated report](consolidated_review_report.md) maps each
    finding to a proposed action. [Append-only live input](design_draft.md#live-source-order)
    resolves A1. The [alternatives comparison](design_draft.md#alternatives-considered)
    resolves A2 and explains why vertical integration and heap tracking
    drive the native design. [Standalone batch ownership](design_draft.md#standalone-batch-ownership)
    and [shared-memory interoperability](design_draft.md#shared-memory-with-an-apache-arrow-sender)
    resolve A3. Memory budgets belong to applications (A4).
    Native asynchronous delivery retires A5. [Direct batch delivery](design_draft.md#live-follow)
    resolves A6. [Local failure reporting](design_draft.md#completion-and-failure)
    resolves A7. The draft clarifies follower callbacks (A8) and empty
    IPC inputs (A9). All nine findings are resolved in the design or retired.
    
    The [initial architecture review](zoom_out_report.md) examines how a
    live stream handles edits, slow consumers and failure. The
    [comprehension test](comprehension_report.md) checks what a reader
    can infer from the draft alone. The [critique](critic_report.md)
    covers design, structure and style. The [second architecture review](intermediate_zoom_out_report.md)
    checks the proposed remedies against project scope.
    
    The original review used local copies of the Apache Arrow 26.0.1 specifications
    for the [columnar format](review_sources/Columnar.html),
    [C Data Interface](review_sources/CDataInterface.html) and
    [C Stream Interface](review_sources/CStreamInterface.html). The last
    two references document the earlier scope only.
    
    ## Implementation and verification
    
    [Zarrow](../../../zarrow/README.md) installs `Z::arrow` and implements
    native batches, checked slices, selective ownership, V5 IPC streams and
    indexed files, immutable dictionary versions and per-buffer Zcomp
    compression. The Zi adapters post retained Rx ranges to the worker and
    settle asynchronous Tx back on that worker. The live test runs a
    publisher and a separate subscriber with bounded reuse notifications.
    It also tests the Zi Rx handoff with a registered allocator and the
    copy-before-post path.
    
    The Clang 21.1.8 Debug build on Linux x86-64 built all three
    `zarrow-*-tests` targets. CTest ran `zarrow-unit`,
    `zarrow-integration` and `zarrow-interop` with
    `-L '^zarrow-(unit|integration|interop)$' --output-on-failure --no-tests=error`.
    All three passed. The external Apache Arrow 23.0.1 peer reported both
    LZ4 Frame and Zstandard support.
    
    | IPC transport | Compression | Peer to Zarrow | Zarrow to peer |
    | --- | --- | --- | --- |
    | Stream | Plain | Pass | Pass |
    | Stream | LZ4 Frame | Pass | Pass |
    | Stream | Zstandard | Pass | Pass |
    | File | Plain | Pass | Pass |
    | File | LZ4 Frame | Pass | Pass |
    | File | Zstandard | Pass | Pass |
    
    The peer checked normalized dictionary values, nulls, UTC nanoseconds,
    and actual compressed and fallback prefixes. Native tests also covered
    regression cases for misaligned and fragmented input, source reuse,
    file seek with an unreadable preceding record, dictionary extension
    and replacement, and raw fallback in a fresh process without a codec
    load.
    
    The standalone build selected `arrow` with `df` and `db` disabled.
    Its resolved closure was `u;m;t;e;f;i;fb;comp;arrow` and its unit
    suite passed. A CMake subscriber built against the staged package and
    read a peer-produced plain IPC file. The staged package contained
    neither codec module nor the peer. Link graph, archive symbol and ELF
    dependency checks reached the C foundation dependencies and the
    compiler runtime. Zarrow, Zdf and the two Zcomp plugins had no linked
    Arrow SDK or external FlatBuffers runtime. System `libzstd` appeared
    transitively through the host's C Binutils library, outside the IPC
    codec path. There were no production consumers of `Z::arrow` to
    rebuild in the checkout beyond the installed subscriber.
    
    Memcheck reported zero errors and zero definitely or indirectly lost
    blocks in the batch, stream, dictionary, file, live, heap and codec
    cases, including the live and fallback child processes. Heap tests
    checked reserve balances across arenas, per-ID fallback counters once
    per ID, mapped lengths, oversized allocations and final codec release.
    
    The change-scoped `scripts/zverify` run reported no findings or tool
    errors. The verifier reported parser recovery around framework declarations and
    peer macros. The native and peer builds checked those declarations and
    expanded macros. `git diff --check` passed.
    
    The current build verified Linux. The native suite exercised every
    dictionary index width and signedness, omitted index type defaults,
    and file dictionaries whose footer order differed from physical order.
    A Windows build and multi-gigabyte interoperability fixtures were not run.
    
    ## Verification repairs
    
    The [live handoff test](../../../zarrow/itest/zarrowlivetest.cc) submits
    a record synchronously from the schema retirement callback. The reader
    queues its copy first so the worker receives both messages in order.
    The [conversion tests](../../../zarrow/test/ZarrowConvertTest.cc) cover
    plain descriptors with alignment padding, short and oversized buffers,
    and unsupported extension metadata. Native and imported schemas now
    reject extension fields in the same validation step.
    /home/ubuntu/src/z
    zdf/src/Zdf.cc
    zdf/src/Zdf.hh
    zdf/src/ZdfBlk.hh
    zdf/src/ZdfCompress.hh
    zdf/src/ZdfLib.cc
    zdf/src/ZdfLib.hh
    zdf/src/ZdfRead.cc
    zdf/src/ZdfRead.hh
    zdf/src/ZdfSchema.hh
    zdf/src/ZdfSeries.cc
    zdf/src/ZdfSeries.hh
    zdf/src/ZdfStats.hh
    zdf/src/ZdfStatsTree.hh
    zdf/src/ZdfStore.cc
    zdf/src/ZdfStore.hh
    zdf/src/ZdfTypes.hh
    ✓ • 0ms

## Activity

    $ cat docs/cpp.md; sed -n '95,220p' docs/style.md; sed -n '66,236p;280,320p;414,470p' docs/framework.md; head -63 docs/build.md; cat docs/io.md | head -95; ls -l GTAGS; ls -l zarrow/src; ls -a | grep 'EGM\|AGENTS'
    # C++ language and portability
    
    Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).
    
    ## Use of C++ language
    ### Core language
    - Compile as GNU C++2b
    - DO NOT USE:
      - C++ concepts or `requires`
      - anonymous namespaces in `.cc` files (use file-scope `static`)
      - non-specific capture packs `[&]` or `[=]`
        - Preserve each capture mode when naming captures. For a lambda using only
          `span` by reference, change `[&]` to `[&span]`. A borrowed view can
          still refer to the original storage when the view itself is copied.
      - `enum class`, `enum T`, or `enum : T`
      - constant macros like `UINT64_C(x)` (use `uint64_t(x)` instead)
    - Use advanced C++ where it is expressive and efficient
      - Where C and C++ offer the same facility, prefer the C form:
        - Example: `#include <string.h>`, not `<cstring>`.
        - Where C99 conflicts with C++, use the GNU C++2b form.
    - Do not define pure forwarding functions to bases that do not add any logic, use `using` declarations to hoist the base definition into the derived class
    - Use `ZuLib.hh` functions in preference to STL, in particular:
      `ZuAssert`, `ZuMv`, `ZuFwd`, `ZuDecay`, `ZuDeref`, `ZuStrip`, `ZuIfT`, `ZuIsConvertible`, `ZuIsConstructible`, `ZuLaunder`, `ZuPun`, `ZuCanOverlap`
    - Reserve `ZuAddr` for constant evaluation. Use `&` for ordinary runtime
      address-taking and capture a borrowed callable directly by reference.
    
    Invoke a callable reused in a loop as an lvalue. Forwarding it on every
    iteration can select a consuming rvalue overload on the first invocation.
    
    ### Base class order
    
    Declare base classes in this order:
    
    1. `ZmHeap`, when present.
    2. The intrusive reference-counted base: `ZmObject`, `ZmPolymorph`,
       `ZuObject`, `ZuPolymorph`, or another base providing the reference count
       used by `ZmRef` or `ZuRef`.
    3. Other bases.
    
    The reference-counted base comes first when there is no `ZmHeap`, and
    immediately after `ZmHeap` otherwise. Apply the same order through aliases
    and bases that inherit these facilities. A base providing both heap allocation
    and reference counting occupies the first position.
    
    ```cpp
    class Item : public ZmHeap<Item>, public ZmObject, public Payload {
    friend inline ZuStringT<"Item"> ZmHeapID(Item *);
    };
    ```
    
    This specifies declaration order; virtual inheritance and primary polymorphic
    base selection can affect physical layout. When repairing an existing list,
    check base constructor and destructor dependencies and constructor initializer
    order, and rebuild affected consumers because object layout can change.
    
    ### Function pointer aliases
    
    Use `using` for function pointer aliases in C++ code. Keep the existing
    calling convention and language linkage when converting an alias.
    
    ```cpp
    using Callback = void (*)(int);
    ```
    
    In C source and headers shared with C callers, use `typedef`.
    
    ### Primitive integer types
    - use `int` and plain unadorned `unsigned` as the primary local variable integers
      - the following are static asserted in the foundational Z header `ZuLib.hh`:
        - `sizeof(int) == sizeof(unsigned)`
        - `sizeof(int) >= sizeof(int32_t)`
        - `sizeof(unsigned) >= sizeof(uint32_t)`
    - the principle is that `int` and `unsigned` will naturally match the CPU's registers
    - where 64bits is required, use `int64_t` and `uint64_t`
    - for types that might be stored in high volumes, i.e. where memory pressure may be significant, use the smallest type that spans the required range of values:
      - enums are often `int8_t` (they must be signed)
    - do NOT unnecessarily assert, for example checking that a `uint32_t` is `<= UINT_MAX`
    
    When widening a field for an ABI, identify its valid value range, arithmetic
    invariants, disk layout, and wire encoding separately. For `ZuTime`, the
    kernel layout requires 64-bit nanosecond storage. Normalized fractions range
    from 0 through 999,999,999. Exercise carry, borrow and overflow with valid
    operands. Change a persistent or wire format only under its own contract.
    
    ### Static polymorphism and constraints
    - Prefer CRTP, templates, and compile-time dispatch over virtual polymorphism.
    - Use templates and CRTP to factor common code; keep logic DRY without adding weak abstractions.
    - Prefer deduced `auto` return types for functions that merely return a cast, especially CRTP accessors: `auto impl() { return static_cast<Impl *>(this); }` rather than spelling `Impl *`.
    - Express constraints with SFINAE and detector traits.
      - Keep function return types free of SFINAE expressions. See [SFINAE parameter constraints](#sfinae-parameter-constraints) for the template parameter form.
      - Consolidate overloads that would otherwise become redeclarations with `if constexpr`, preserving their combined participation constraint and result types.
      - Generic hidden friends from different class specializations need a class-specific template discriminator; defaulted type constraints alone do not distinguish their declarations.
      - Prefer `typename = void` plus `decltype(CODE, void())` specializations to test whether `CODE` is well-formed.
      - Do not replace established `ZuIfT`/detector idioms with concepts.
      - Prefer SFINAE in function template parameters to return types, because templated return types bloat the symbol table and debug information
    - For optional CRTP callbacks, prefer side-effect-safe base defaults and direct calls such as `impl()->callback(...)`.
      - Defaults should be harmless: `return true`, `return nullptr`, or no-op.
      - Use `if constexpr` traits only when a safe base default cannot express the behavior.
    - Control inherited CRTP interfaces with access-changing `using` declarations.
      - Hide a base function with `private: using Base::X;` when the derived class encapsulates it and dependent callers must not access it directly, or when the derived class intentionally replaces it in the public interface with a new function of the same name.
      - Hoist a base function into the public interface with `public: using Base::X;`.
    
    #### SFINAE parameter constraints
    
    When a parameter exists only to constrain a function template, put the
    constraint in the type of an unnamed template parameter with a default value.
    Use `ZuIfT<condition, int> = 0` or the equivalent wrapper with an `int`
    result. This keeps the constraint in force when a caller supplies the
    argument explicitly.
    
    ```cpp
    template <typename L, ZuStatelessLambda<L, ZuArgList<L>, int> = 0>
    void visit(L);
    ```
    
    If a `decltype(X, int()) = 0` parameter already wraps an equivalent
    `ZuIfT<condition, int>` expression, use the alias directly. When `X` is a
    Boolean condition, `decltype` tests whether the expression is well-formed
    and accepts a false result. Use `ZuIfT<condition, int> = 0` when the
    condition must be true. Keep expression detection where participation
    depends on whether a call, construction, or member access is well-formed.
    Keep type-valued defaults when the template consumes the selected type or a
    partial specialization uses the parameter for detection. Review overload
    identity and explicit template arguments before changing existing signatures.
    
    ### ADL tagging
    - Use friend functions and ADL to tag types and expose compile-time metadata.
      - Example: `friend ZuStructPrint ZuPrintType(DB *)`; `decltype(ZuPrintType(...))` lets `ZuPrint` choose formatting.
      - Example: `ZuFields_(O *, Facet *)` lets `ZuStruct` discover fields.
    
    ### Style
    - Write idiomatic, natural, maximally expressive code for veteran C++ engineers.
    - Prefer brevity, expert idioms, and precise structure over readability for novices.
    - Do not disdain "Hacker's Delight" style when it is clear, correct, and faster.
    - Use shifts for integer multiplication and division by power-of-two literals:
      `x<<3` instead of `x*8`, and `x>>3` instead of `x/8`. For signed division,
      shift only when the value is nonnegative, since rounding otherwise differs.
    - Do not put spaces on either side of `/` in division expressions: write `x/y`.
    - `auto ptr = ...` not `auto *ptr = ...`
    - Strongly prefer `T(u)` to `static_cast<T>(u)` in all cases where they're equivalent
    
    ### Portability and compiler features
    - Target gcc and clang; use `__GNUC__`, intrinsics, `int128_t`, and `uint128_t` where appropriate.
    - Target Linux and native Windows with MinGW-w64. Use `_WIN32` for Windows-specific paths.
    
    ### Caller source location
    
    Capture the caller's source location with a macro that expands `__FILE__`
    and `__LINE__` at the call site. Do not use `__builtin_FILE` or
    `__builtin_LINE`, including in default arguments. For diagnostics, use
    [`ZiLOG` or `ZeEVENT`](framework.md#errors-and-events), which already capture
    this metadata.
    
    ### Enums
    - do not use `enum class`, `enum T`, or `enum : T`
      - Z **intentionally** uses enums as fully convertible with integers
        - enum values should be directly usable as compile-time array indexes, etc.
        - if a type is integral and size <= `sizeof(int)`, enum values are used in preference to `static constexpr` constants
      - if the enum needs to be type-aliased by dependents, use `struct E { enum { ... } };`
      - otherwise use `namespace E { enum { ... } };` because this permits dependents to `using namespace E`
      - above `zm` use `ZtEnum`:
        - if an external API type
        - if callers need name lookup at run-time
    
    ### Constant literals
    - Pass plain string literals to `ZuString` non-type template parameters,
      including their defaults. Use `"text"_z` when an `auto` parameter such as
      `Deflt` needs a structural string value.
    - when a constant literal is integral or boolean and does not need to be wider than `int`, use `enum { X = 42 };` in favor of `static constexpr T = 42`
    - When an operation needs a structural compile-time string, declare it as
      `constexpr auto name = "text"_z`. For a named literal consumed at run time,
      use `constexpr char name[] = "text"`. Reserve `ZuSpan` and `ZuCSpan` for
      non-owning run-time views. For a heterogeneous collection of literals, use
      a `constexpr` array of C-string pointers and construct a span only at the
      use boundary.
    
    ## Use of STL and other dependencies
    - minimize use of STL, BUT
    - use `iostream`, `std::cout`, `std::cerr`, `std::flush`, etc.
      - `ZuTestUtil` dependents use `log` for test diagnostics
      - do NOT use `std::cerr` for logging errors when `ZiLog` is available
      - do NOT use `Zi::stdErr()` or `Zi::stdOut()` in preference to `std::cout` or `std::cerr`
        - `Zi::std...` are only to be used for redirection when a `ZiFile` type is required
    - use `Zu` alternatives to STL: example: `ZuIfT` instead of `enable_if`
    - maximally leverage the Z framework foundation libraries:
      - `zu`, `zm`, `zt`, `zf`, `ze`, `zi`
    
    ### Exceptions and Error Returns
    - never throw exceptions on a hot path during systained program run
    - above `ze`, do not throw anything other than `ZeException`-derived types in Z
    - prefer returning `ZuUnion<T, ZeException>` (`T` is most often `void`) to throwing exceptions
      - `T` is the normal return, `ZeException` is the type-erased `ZeEvent` for the error
      - EXCEPT prefer exceptions to `ZuUnion<T, ZeException>` return values:
        - during one-time initialization or configuration occurring exclusively during program startup
    - see also [Errors and events](framework.md#errors-and-events).
    
    ## Windows
    - MSVC/Intel compatibility is a non-goal
    - Targets are gcc and clang under MinGW / MSYS2, 64bit only
    - do not use the `*W()` variant names, the build is always `wchar_t`-enabled:
      - use `GetTempPath`, not `GetTempPathW`
      ```
      auto lambda = [
        ... /* multiline captures */
      ](
        ... /* multiline parameters */)
      {
        ... /* body */
      };
      ```
    
    ### Compact layout and alignment
    - Keep short, simple functions and statements on one line when surrounding code does; split only when line length or expression shape makes it clearer.
    - Preserve tabular alignment for data members, macro bodies, and compact tables already using tabs to align names, initializers, or comments.
    - Vertically align `ZfStruct` field typecodes with hard tabs;
      wrap long properties at natural delimiters to keep declarations within 98 columns.
    - Vertically align data member names with hard tabs.
    - Do not let a verbose member type defeat tabular alignment. Give a complex or long member type a short local `using` alias when that keeps the member declaration aligned; place that alias immediately before the data declarations that use it.
    - `*` and `&` go with the member, not the type: `void<TAB>*m_`, not `void *<TAB>m_`.
    
    #### Members guarded by a lock
    
    Keep each lock and all the data members it guards together as one
    contiguous group. Declare the lock first, followed immediately by its
    guarded members. Keep unrelated members outside the group. Indent **both
    the type and the declarator** two columns to the right of the lock's
    corresponding columns. Use hard tabs to reach the base declarator column,
    then two spaces. For a pointer or reference, the shifted column starts
    with `*` or `&`. Return to the original columns for the first member
    outside the lock's protection.
    
    In most cases, align the lock to a cache-line boundary to help prevent
    false sharing with preceding data. Write `alignas(Zm::CacheLineSize)` on
    its own line immediately above the lock, at the same indentation as the
    lock declaration. If independently written data follows the group, check
    whether it also needs a fresh cache line.
    
    ```cpp
    struct Foo {
      using Lock = ZmPLock;
    
      alignas(Zm::CacheLineSize)
      Lock    lock;
        int      guarded; // guarded by lock
    
      int    unguarded;
    };
    ```
    
    The indentation shows which members require the lock. Preserve it when
    realigning a declaration group. See [ZmList](../zm/src/ZmList.hh#L827-L830)
    and [ZmRBTree](../zm/src/ZmRBTree.hh#L1354-L1359).
    
    #### Nested data members
    
    Keep one base declarator column for the enclosing type's data members, including
    members before and after inline nested struct or class definitions. When an
    inline definition also declares a member, align the declarator after `}` with
    the other members at that level. Inside the nested body, shift the declarator
    column two spaces right per nesting level, matching the logical indentation.
    For a guarded inline member, apply this shift from its guarded column.
    Use hard tabs at 8-column stops, then spaces to reach the target column.
    For pointer and reference members, align the leading `*` or `&` in that column.
    
    ```cpp
    struct Record {
      unsigned    version;
    
      struct Index {
        int          *entries;
        struct Range {
          unsigned        first;
          unsigned        last;
        }          range;
        unsigned      count;
      }        index;
    
      unsigned    flags;
    };
    ```
    
    See [`ClientHello` and `ServerHello`](../ztls/src/engine/ZtlsTLS13.cc#L153-L227).
    
    ### Class and struct shape
    - `struct`s are all-public data: members are not prefixed with `m_` and appear at the top, before constructors and other function members; required local `using` declarations may precede them.
    - Put directly shared, unprefixed data at the top of its composite type before member functions; required local `using` declarations may precede it.
    - `class`es have all-private data: members are prefixed with `m_` and appear in a trailing `private:` section at the bottom before closing `};`.
    - Do not create hybrid `class` or `struct` types with mixed public/private data members.
    - `m_` marks state owned and encapsulated by its class. Only the owning class's implementation accesses it directly; friendship does not relax this rule. Direct base/derived implementation access is the narrow exception.
    - Model state shared at field granularity as an unprefixed member of a `struct`, not as a friend's view into a class's `m_` state. If a type needs both shared data and encapsulated state, put the former in a `...Data` struct or expose the latter through member functions.
    
    ## Naming
    ### Length and abbreviations
    - Names must be concise; 28 bytes is the hard upper limit.
    - Use industry standard in-code abbreviations for long names:
      - `receive` -> `rx`
      - `transmit` -> `tx`
      - `reserve` -> `res`
      - `recovery` -> `rec`
      - `request` -> `req`
      - `receive` -> `recv`
      - `event` -> `evt`
      - `client` -> `cli`
      - `server` -> `srv`
      - `connection` -> `cxn`
      - `packet` -> `pkt`
      - `protection` -> `prot`
      - `security` -> `sec`
      - `generation` -> `gen`
      - `version` -> `ver`
      - `original` -> `orig`
      - `previous` -> `prev`
      - `parameter` -> `param`
      - `interface` -> `if`
      - `implementation` -> `impl`
      - ... and so on (this is not an exhaustive list)
    - Example: `packet` is fine; `reservePacketProtection` is too long; use `resPktProt`.
    - use "ack" and "ackd", not "acked"; example: `packetAckd`
    - use "nak and "nakd", not "nack", "nackd" or "nacked"; example: `packetNakd`
    - do not prefix or namespace file-scoped `static` functions in `.cc` files:
      - use short meaningful names, e.g. in `ZiIP.cc`: `pton4` not `ZiIP_pton4`
    - do not use ambiguous or obfuscated abbreviations:
      - bad: `bytesInFlight` -> `bif`: `if` is typically read as `interface`
      - bad: `congestionBytes` -> `congBytes`: `cong` is a non-standard and counter-intuitive abbreviation
    - elide redundant words in names:
      - `runtimeDiag` -> `diag`: "runtime" is implied, delete it
      - `Engine::stopEngine` -> `stop`: "engine" is implied - this is a member function of `Engine`
        - heap-allocated: `ZtArray<uint8_t>` aka `ZtBArray`
      - scratch strings/buffers:
        - `ZtScratch` (macro) - scratch on-stack `ZtArray`/`ZtString` with heap fallback
      - specific-purpose strings:
        - `ZtString` and `ZtArray` can be tagged with a compile-time `ZmHeapID`
        - certain types with specific heap IDs are re-used throughout the framework:
          - `ZeString`: `ZtString` with heap ID for error messages, logs and diagnostics
    - Reserve `ZuString` and the `_z` suffix for compile-time operations such as
      template arguments, metadata and compile-time matching. Pass plain string
      literals to run-time APIs and comparisons, for example `name == "_loop"`.
      Use a `constexpr char name[]` for a named literal used at run time, and use
      the appropriate span when a view or an explicit byte count is required.
    
    ### Errors and events
    
    - Use `ZiLOG` to format and dispatch diagnostics through the configured
      logger. Use `ZeEVENT` for a diagnostic that needs formatting only, for
      example `std::cerr << ZeEVENT(Error, "component", "message") << '\n';`.
      Both macros capture the caller's file and line in the event metadata.
      Stream insertion of a `ZeEVENT` writes its message. A message lambda can
      take a second parameter of type `const ZeEventInfo &` to show file and
      line when the output requires them. Use a custom diagnostic format when
      an external consumer requires it.
    - At `ze` and above, errors must be represented by low-level OS `ZeError`
      values or structured `ZeEvent`-derived events, including typed events and
      the type-erased `ZeException`.
    - Initialization and configuration functions called only during program startup
      may throw `ZeException` to report failure.
      - use `ZeEXCEPT(...)`, e.g. `throw ZeEXCEPT`
    - Higher-level fallible functions that might be called during steady operation
      return `ZuUnion<T, ZeException>` instead of throwing, where `T` is the normal
      result type. Use `ZuUnion<void, ZeException>` when successful completion has
      no value. This also applies to initialization or configuration functions that
      support use during steady operation; the function's name does not determine
      its error contract. Low-level OS wrappers may instead report a `ZeError`
      through an output parameter.
    - Never return, store, or propagate an error as a plain string. This includes
      returning strings by value, writing errors through mutable string references
      or pointers, retaining error-string members, and passing strings as the error
      result of a callback. Changing the string type or assigning it a named heap
      does not make such an error contract valid.
    - Preserve OS error identity in `ZeError` and retain structured events through
      propagation. Do not stringify an error for transport and reconstruct an
      event at the receiving end.
    - `ZeString` is appropriate for capturing owned message text in an event or
      logging lambda, for example
      `ZeLOG(..., ([text = ZeString(message)](auto &s) { s << text; }));`.
      The captured text will eventually form part of a logged error message;
      `ZeString` itself is not an error representation. Formatting a structured
      error at its final logging or presentation boundary is permitted.
    - for performance-sensitive low-level system functions such as system call wrappers, align with OS conventions:
      - return `int` (negative means error)
      - use `Zi::IOError`, etc. for I/O functions
      - provide an optional `ZeError *e = nullptr` parameter to provide the error to the caller if needed
    
    ### Fixed and floating point
    - use CPU/GPU device-native types for quantitative analysis
    - use `ZuDecimal` for exact decimal arithmetic, parsing, and formatting
    - use decimal formatting metadata for display precision
    
    ### Compile-time data and matching
    - Use `ZuTypeList` and `ZuSeq` for compile-time tables, associative containers, and sequences.
    - Use `ZuSwitch` instead of static lookup tables.
    - Use `ZuUnroll` to iterate compile-time type lists and sequences.
    - Use `ZuType`, `ZuTypeIndex`, `ZuTypeMap`, `ZuTypeSlice`, etc. to transform type lists and sequences.
    - Use `ZuString`/`ZuStringT` for compile-time strings and `ZuStringTL` for compile-time string lists.
    - Use `ZuMatcher` for token matching among multiple possibilities; use `==` for a single possibility.
    - Do not use linear or quadratic searches that repeatedly compare strings or integers,
      in order to match a candidate against a set of possible values: this includes
      loops, `ZuUnroll`, and chains of comparisons.
      - For fixed string field IDs, map each parsed name to its field index with a
        compile-time `ZuMatcher`, then record the input position in a run-time
        fixed-size primitive `lookup[]` indexed by field. Load fields through
        `lookup[]`, following `ZfJSON` as the canonical control-flow example.
        Put `ZuMatcher` implementations in `.cc` files.
      - For integer field IDs, follow the same field-indexed `lookup[]` flow, but
        use a `ZmLHash<..., ZmLHashStatic<...>>` populated once from compile-time
        field metadata instead of `ZuMatcher`. Do not construct the map per parsed
        object or on another hot path.
      - A one-time linear search during program startup, initialization or initial
        configuration is acceptable
    - Apply the format's duplicate rule to recognized fields. Detecting duplicate
      unrecognized keys is a non-goal.
    
    ### Storage and lifetime
    - Use `ZmHeap` and `ZmVHeap` to adopt a recycling zero-overhead block allocator, with heap identification, telemetry and configurable tuning
      - Use `ZmHeap` for fixed-size concrete types, except objects managed by
        `ZmSingleton` or `ZmSpecific`, which do not require heap identification
        - Inherit the heap directly with the concrete type and tag its ID with ADL:
        ```
        class X : public ZmHeap<X> {
        friend inline ZuStringT<"X"> ZmHeapID(X *);
          ...
        };
        ```
        - Declare `friend inline ZuTrue ZmHeapSharded(X *);` for sharded heaps.
        - An omitted or empty ID disables recycling.
      - Use `ZmVHeap` for variable-sized dynamic allocations (strings, etc.)
    - Use `ZtScratch` for stack scratch with heap fallback; ensure the underlying array has appropriate heap identification.
    - Dependents of `ZmHeap`, `ZmVHeap`, `ZmScratch`, `ZtScratch`, and related
      heap or scratch allocators must not check allocation results for `nullptr`
      or use `if (!result)` failure branches. `ZmHeapFail` handles allocation
      failure; it is not a caller concern.
    - Use `ZtBuiltin` for builtin arrays with heap-allocation fallback.
    - Use `ZmAlloc` for large single-object stack allocations with heap fallback.
    - Use `ZmSpecific` instead of `thread_local`.
    - Use `ZmSingleton` for global singletons.
      Keep the `ZmSingleton<T, ...>` lookup, constructor policy, and cleanup level
      in one accessor in the owning component's `.cc`, normally `T::instance()`.
      For a type defined and used only in one `.cc`, a file-local function
      returning its singleton directly can own the lookup, as in `ZiLog.cc`.
      For an accessor shared across files, declare it in the header and call it from dependents, examples,
      and tests. A singleton whose type depends on an open set of template
      arguments may keep the lookup in its own templated accessor in the header.
    - Follow the [base class order](cpp.md#base-class-order): `ZmHeap` first,
      then the intrusive reference-counted base, then other bases.
    - Intrusive reference-counting:
      - Non-atomic reference-counted thread-affined objects:
        - Use `ZuObject` for non-polymorphic types (no vtbl)
        - Use `ZuPolymorph` for polymorphic types (with vtbl)
      - Atomic reference-counted shared objects:
        - Use `ZmObject` for non-polymorphic types (no vtbl)
        - Use `ZmPolymorph` for polymorphic types (with vtbl)
    - Smart pointers:
      - use `ZmRef` for potentially shared objects
      - use `ZuRef` for thread-affined objects
    
    ### Formatting
    - Use `ZuBox`, `ZuFmt`, and `ZuPrint` for printing.
    - Stream directly to `Z*String`, `Z*Array`, and `std::cout`-style outputs.
    
    ### Metadata
    
    #### Reflection
    
    **Reflection** uses metadata to examine structures and to construct, read or
    update values. **Introspection** is the part of reflection that examines the
    metadata, such as listing fields or looking up a field's type.
    
    - **Native reflection** operates on C++ objects and tuples.
      [`ZuStruct`](../zu/src/ZuStruct.hh) provides compile-time reflection through
      typed field lists and accessors. [`ZfStruct`](../zf/src/ZfStruct.hh) extends
      that metadata and provides runtime reflection through `ZfVField` and `ZfVSchema`.
    - **Wire reflection** uses a format's schema to interpret or construct encoded
      data. [`Zfb::Reflect`](../zfb/src/ZfbReflect.hh) uses FlatBuffers binary
      schemas (BFBS). [`Zpb::Reflect`](../zpb/src/ZpbReflect.hh) uses Protobuf
      descriptor sets.
    
    | Term | Meaning |
    | --- | --- |
    | Metadata | Information about a structure, including fields, types, properties and keys. |
    | Descriptor | Metadata for one item, such as a field (`ZfVField`) or its type (`ZfVFieldType`). |
    | Schema | The descriptors and relationships that describe a structure as a whole. |
    | Facet | A compile-time selection, ordering and rendering of a structure's fields. |
    | Type erasure | A common interface hides the concrete implementation type. For example, `ZfVField` lets a caller access a field without knowing the object's C++ type. |
    | View | Borrowed access to existing storage. The backing storage must remain valid while the view is used. |
    | Storage | The concrete memory and representation used to hold a value. |
    
    #### Native schemas and writable tuples
    
    [ZfVSchema](../zf/src/ZfStruct.hh) is the common runtime interface for
    native records and tuples. A consumer can inspect `fields`, resolve an ID
    with `lookup()` or a name with `lookupName()`, and use the field descriptors
    to access a row. Choose the schema that matches the row's storage.
    
    | What the application needs | What to use |
    | --- | --- |
    | The original C++ object | `ZfSchema<O, Facet>::instance()` exposes the selected facet as a singleton schema. Its `alloc()` constructs an `O`. |
    | Writable values for a known facet | [`ZfTuple<O, Facet>`](../zf/src/ZfTuple.hh) stores one value per active field in facet order, including computed and read-only fields. For this tuple type `T`, use `ZfSchema<T>::instance()`. |
    | A field list chosen at runtime | [`ZfFactory`](../zf/src/ZfTuple.hh) is itself a `ZfVSchema`. Build it with `addType()` and `addField()`, then call `finish()` before creating `ZfVTuple` rows. |
    
      - `Timer`s are intended to be contained by value as data members in owning structs/classes
        - they are referenced by raw pointer from the scheduler
      - `Timer`s must be cancelled with `del` before owner destruction during close/shutdown/stop to prevent stale pointer dereference
    #### Timer Teardown
    - timer teardown requires a 3-phase process, similar to [I/O teardown](io.md#teardown)
      1. cancel the timer (`ZmScheduler::del`) and set a flag preventing timer callbacks from doing further work
      2. post a teardown continuation on the thread to drain any late callbacks
      3. (in the continuation) complete the teardown with late callbacks drained
    - the continuation needs to be posted on the same thread the timer callback would run on
    - do NOT block except in the main thread
    - as with I/O buffers, timer callbacks are short-lived objects owned by longer-lived objects
      - short-lived objects should hold reference counts back to their owners, this anti-pattern:
        - causes reference-count churn in the owner
        - risks ownership cycles
      - such back-pointers should be raw pointers
      - owners are responsible for draining all activity using orderly teardown as described above, ensuring that objects with stale backpointers cannot outlive their owners
    
    ### I/O and system integration
    - Use `ZiIOBuf` for buffer management.
    - I/O buffers are the exception to "prefer stack over heap": pooled heap buffers are preferred, move between threads by reference without copying, and allow run-time pool tuning.
    - Use `ZiLog` for logging.
    - Use `ZiFile` for file I/O, `ZiMMapFile` for memory-mapped I/O, and `ZiMultiplex` for network I/O multiplexing.
    - Use `ZiEventLoop` for interoperability with other event loops and handle types.
    
    ### Tx streams
    - Expose `failed()` as the stream's failure status. Failure is sticky for the
      current output operation; subsequent appends must not resume output or clear
      the failure.
    - Retain the last error for diagnostics, on the stream or its existing owning
      file/link as appropriate. Keep stream failure independent of later changes
      to the owner's error state.
    - Report capacity-limit, write, and send/admission failures through state and
      return values; do not throw framework exceptions. Allocation and growth use
      the Z heap/scratch failure path; do not check for nullable allocation/growth
      results. This does not require catching arbitrary exceptions from
      application printers or callbacks, or declaring the stream interface
      `noexcept`.
    - `flush()` returns `bool ok`. An earlier valid prefix may flush once after a
      rejected printable, but failure remains set and `flush()` returns false.
      Check explicit flush at the operation's completion boundary; destructor
      flushing is best effort.
    one-dimensional sequence. A dataframe is a collection of named series.
    A tuple combines the selected series values at one logical offset.
    For example, the timestamp, price and size at offset `i` describe one tick.
    
    Individual series deliver values. Dataframes read and write tuples
    with the declared field types. Bulk reads and
    [subscriptions](../zdf_db/README.md#following-batches) use aligned
    `int128_t`, `ZuDecimal`, `double`, `ZuCSpan` and `ZuBSpan` buffers.
    Integer fields retain their width and sign
    in the schema and use `int128_t` for searches. Time series store decimal
    seconds relative to an epoch and expose `ZuTime` in tuples.
    
    For repeated labels, open a [`SymSeries`](../zdf/src/ZdfString.hh) with
    `Store::openSymSeries` or declare a reflected `String` series field in
    any key. Use `Store::openStrSeries` or an unkeyed `String` series field
    for direct text, and `Store::openByteSeries` or a `Bytes` series field
    for arbitrary bytes. Supply UTF-8 without a BOM for text. Zdf compares
    labels byte for byte and treats zero length as null.
    
    Direct values have a 4,093-byte input limit. Standalone direct writes can
    use LZ4, Snappy or Zstandard through the plugins in the optional
    `Store::init` library directory. The stored tag determines whether the
    `CArray` or `BArray` delivered to the standalone callback shadows a
    pinned block or owns decoded data. Call `own()` before retaining a
    shadow. Dataframe callbacks borrow spans for text and binary. Copy
    retained payloads before the tuple or bulk callback returns.
    
    Select tuples by time or a numeric index. Each open symbol series keeps
    all its distinct labels, including those from purged tuples. Set `dictEntries` and
    `dictBytes` on the node passed to `Store::dbCf` and pass its return value
    to `Store::init` with the database. Size these limits for the lifetime
    of the series.
    
    - Open a standalone series for one measurement. For a dataframe, mark each
      persisted field with `Series`. Call `df->read<Tick>()` and `df->write<Tick>()`
      for native objects. Omit the type for the dataframe's `ZfVTuple` layout.
      Pass a `ZfVSchema *` for an explicit object schema.
    - Use [`read()`](../zdf_db/README.md#reading-rows-and-columns) to fill typed
      spans for selected series. Use `follow()` to replay history and receive
      live tuples on the same subscription. `caughtUp()` marks the end of replay.
    - Start at a tuple offset, an indexed value in a nondecreasing series or
      the primary timestamp. Series added later return nulls before their
      starting offsets. Prefix purging limits the retained history.
    
    See the [field and codec mapping](../zdf_db/README.md#field-and-codec-mapping)
    for the distinction between a tuple field's type and its stored series type.
    # Build, test, and development
    
    Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).
    
    ## Build system
    
    ### CMake migration
    
    Use a separate Ninja build directory and select the libraries with
    `Z_COMPONENTS`. Configure each compiler, build type, or sanitizer in its own
    directory. CMake owns the production and test dependency graph. Ninja executes
    it on Linux and Windows. The configuration scripts and presets place builds
    under the checkout's Git-ignored `build/` directory by default.
    
    With dependencies already available, `cmake --preset clang-release` selects
    the same compiler and build directory as the default configuration scripts.
    On Windows, put GNU-mode Clang from a MinGW-w64 UCRT toolchain on `PATH`.
    
    After running `./zconfig.sh`, Linux users can invoke `make`, `make install`,
    `make test`, and `make itest` from the source root. GNU Make 4.4 and Ninja 1.13
    or later share an eight-slot jobserver by default. Plain `make` builds
    production. `make install` builds production and installs the selected
    configuration's libraries, tools, and public headers under its configured
    prefix. Use `DESTDIR` to stage the install under another root.
    `make test` builds the selected unit suites and stops at the first failing
    suite. Make and native CTest share a manifest and pass every selected TAP
    program in a suite to one zprove invocation. `make itest` runs the unit suites before the
    enabled integration and interoperability suites. Automatic selection uses
    migrated suites for the configured components and skips optional suites with
    unavailable prerequisites. Explicit suite selectors remain required to pass.
    For missing test dependencies, reconfigure with
    `./zconfig.sh --profile contributor` and your existing build options.
    To provision specific suites, use the `consumer` profile with selectors such
    as `--integration-modules` or `--interop-modules`.
    From a module root, `make test` and `make itest` select that module's suites.
    From its `test`, `itest`, or `interop` directory, `make test` selects that suite.
    Make uses the build directory selected by the last successful native
    `zconfig.sh` run. Set `Z_BUILD_DIR` to use another configured directory. Use
    `make -j1` for a serial build. zprove uses its own scheduling defaults.
    
    For coverage, configure with `--build-coverage` (`-C`) or select **Coverage**
    in interactive setup. For gprof, use `--build-profiling` (`-p`) or select
    **Profiling**. Both default to off. Linux and Windows support both modes with
    Clang and GCC. See the [zconfig options](zconfig.md) for reporting commands.
    
    Run `make clean` to remove compiler intermediates, Ninja build history, and
    test output from the selected build tree, and the checkout's default
    `logs/` directory. The linked libraries, programs
    (including test executables), SDK headers, and CMake configuration stay in place.
    The next `make` recompiles the production objects. Cleanup has the same scope
    when invoked from a module or suite directory. External `Z_LOGDIR` destinations
    are caller-owned.
    The `make clean` and `make pkg` helpers require Node.js.
    
    Run `make distclean` to remove the selected native Ninja build directory,
    including its CMake configuration, binaries, staged headers, and test output.
    It clears the recorded build selection if it points to that directory. Use
    `Z_BUILD_DIR` to select a different dedicated build tree. In the checkout,
    use a subdirectory of `build/` or a directory named `build-*` or
    `cmake-build-*`. Other build trees, installed files, checkout dependencies,
    and caches and logs outside the selected build tree stay in place. Configure
    again before reusing the removed directory.
    
    # I/O ownership and lifecycle
    
    Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).
    
    ## I/O errors
    All low-level I/O operations that can succeed, fail transiently and/or fail
    permanently should return plain `int` and use `Zi::OK`, `Zi::IOError`, `Zi::NotReady`,
    and the other enum values in `Zu::IO`; such functions should have a trailing
    optional parameter `ZeError *e = nullptr` for callers to retrieve the
    `ZeError` if desired.
    
    ## I/O sharding
    Every data member involved in I/O rx/tx should have one owning shard:
    
    - Rx-owned state is accessed only on the Rx thread.
    - Tx-owned state is accessed only on the Tx thread.
    - A function must not access Rx-owned and Tx-owned data in the same thread
      context.
    - Cross-shard work is transferred by posting a function to the owning shard,
      not by locking around the non-owning shard's data.
    
    State that is inescapably shared by both rx and tx should be rx-owned,
    and tx activity should enqueue mutations; locking/atomics may be permitted,
    exceptionally, if the tx side just needs read access without the overhead
    of posting work onto the rx thread just to read then posting back again
    the remainder
    
    `Zi::IOBufRing` slot allocation and return are explicitly shared, contended
    operations using the `ZmHeapCache` MPMC recycling protocol. Final release may
    return a slot on any thread. The next pointer overlaps the aligned buffer head
    only while the slot is free; there is no per-slot prefix allocation.
    SQ/CQ access and provided-buffer publication remain I/O-owner operations.
    Transfer the original buffer reference and range across shards. Mutable protocol
    state remains sharded. One FIX message is constructed in its own output buffer
    on application Tx. Retained shared ranges carry operation-local transmit
    progress in `ZiTxContext`; they do not arbitrate mutable descriptor cursors.
    
    `ZiRxContext` exposes available input through its held `buf->length`; it has no
    separate latest-receive result. Read the available size before moving or clearing
    that backing. Initialization and `connected()` may have no buffer. Native message
    `flags` remain separate from the packed disconnect `state`; receive errors belong
    to connection error/teardown handling.
    
    A packet provider may set `ZiRxContext::burst` while delivering datagrams already
    available in one bounded receive turn. The pointer borrows the provider's stack
    and is valid only inside the callback. A receiver can move the original buffer
    nodes into the burst for a single ordered handoff to its processing thread.
    Flush the preceding receiver's run before switching physical receivers or
    dispatching unrelated work. End the burst before yielding or parking. With a
    null pointer the receiver dispatches the datagram immediately.
    
    `ZiTxContext::length` retains the latest signed send result, including callbacks
    that select subsequent output without a buffer installed. `offset` tracks partial
    send progress independently of the buffer descriptor. On Tx, `io.disconnect()`
    marks the current buffer final and preserves its callback and unsent suffix
    through short writes and backpressure. `io.close()` abandons the suffix and
    disarms the context. Both requests are terminal for that connection. A pending
    `sync()` returns on local acceptance of the final buffer, explicit close or a
    terminal send error. The transport holds any backing or provider lease needed
    after local acceptance until its own retirement.
    
    `ZmPQRx` is Rx-owned in its entirety. `ZmPQTx` is Tx-owned in its entirety.
    A class with both facilities keeps each base subobject on its owner.
    `Zquic::Stream` uses its Rx base on Rx and its unsent plaintext FIFO on Tx.
    
    ### Allocator registration
    
    Register allocators on the `ZiMultiplex` that runs the workload at startup.
    The owning hub retains each allocator and exposes an accessor. Code that
    already has a hub, link, or channel uses that path to reach the allocator.
    Keep the workload multiplexer alive until dependent buffers have retired.
    Do not construct a static or temporary multiplexer, including as a member
    of a static or temporary owner. A multiplexer must serve the workload that
    uses its allocators.
    For transport buffers, use the allocator registered for the intended
    transport. A user-mode TCP provider can require specific backing storage,
    alignment, and headroom for a buffer to be usable on its connections.
    
    `ZiMultiplex::allocator<...>()` creates a typed allocator and returns a handle
    while the multiplexer is stopped. Attach any plugin before the first allocator
    request, allocation, or start attempt. The application must serialize these
    operations with each other and with teardown.
    
    Acquire every allocator, including App, before the first explicit or implicit
    `alloc()` call. After that call begins, all allocator requests return
    `nullptr`. Registration binds the allocator directly without I/O dispatch.
    A network allocator remains bound to one multiplexer for its lifetime.
    Bind the registered Rx allocator when setting up each transport endpoint,
    including reconnects.
    `findAllocator<Concrete>()` only looks up an existing registration; it remains
    available after registration closes and creates no allocator or storage.
    Serialize lookup with setup and teardown as well.
    See the [Zi buffer contract](../zi/README.md#buffers-and-streams).
    
    ### I/O Function Organization
    -rw-r--r-- 1 ubuntu ubuntu 11649024 Dec 15 18:18 GTAGS
    total 132
    -rw-rw-r-- 1 ubuntu ubuntu   266 Dec 17 18:48 CMakeLists.txt
    -rw-rw-r-- 1 ubuntu ubuntu 16256 Dec 17 20:05 Zarrow.cc
    -rw-rw-r-- 1 ubuntu ubuntu  9671 Dec 17 19:01 Zarrow.hh
    -rw-rw-r-- 1 ubuntu ubuntu 13065 Dec 17 20:05 ZarrowConvert.cc
    -rw-rw-r-- 1 ubuntu ubuntu  4451 Dec 17 19:01 ZarrowDictionary.cc
    -rw-rw-r-- 1 ubuntu ubuntu  9175 Dec 17 19:07 ZarrowFile.cc
    -rw-rw-r-- 1 ubuntu ubuntu  6679 Dec 17 20:05 ZarrowIPC.cc
    -rw-rw-r-- 1 ubuntu ubuntu  1924 Dec 17 19:01 ZarrowIPC.hh
    -rw-rw-r-- 1 ubuntu ubuntu   500 Dec 17 19:01 ZarrowLib.hh
    -rw-rw-r-- 1 ubuntu ubuntu 14706 Dec 17 20:05 ZarrowStream.cc
    -rw-rw-r-- 1 ubuntu ubuntu  1501 Dec 17 19:01 ZarrowStream.hh
    -rw-rw-r-- 1 ubuntu ubuntu 13713 Dec 17 20:05 ZarrowWire.cc
    -rw-rw-r-- 1 ubuntu ubuntu  6915 Dec 17 19:01 ZarrowWire.hh
    -rw-rw-r-- 1 ubuntu ubuntu  1259 Dec 17 19:01 Zarrow_.hh
    AGENTS.md
    EGM.md
    ✓ • 0ms

## Activity

    $ cat AGENTS.md; head -75 EGM.md; cat zdf/EGM.md | head -145; cat zarrow/README.md; cat {zarrow,zdf}/src/CMakeLists.txt; rg '^#' zdf/README.md; sed -n '237,271p' docs/framework.md; sed -n '85,126p' docs/build.md; cat arc/zarrow/000_init/goal.md | head -67; rg -i 'arrow' arc/zdf/002_compat/{clickhouse,influxdb,questdb,kdb,timescaledb,victoriametrics}.md; git rev-parse --short HEAD; global --gtagsconf "$PWD/gtags.conf" -u
    # Working in Z
    
    ## Before writing or reviewing code
    
    1. Read [docs/guidelines.md](docs/guidelines.md) for Z's engineering priorities.
       For C++ source, headers, examples, and tests, also read the relevant sections
       of [docs/cpp.md](docs/cpp.md) and [docs/style.md](docs/style.md). These are
       repository rules and take precedence over generic C++ conventions and
       conflicting examples in nearby code.
    2. Read the relevant sections of each affected module's `GUIDELINES.md` if
       present, checking the module root and its `docs/` directory. For example,
       see [zpkt](zpkt/GUIDELINES.md), [zquic](zquic/GUIDELINES.md), and
       [zutcp](zutcp/GUIDELINES.md). Repeat this check when adding a module to scope.
    3. Use the table to open task-specific rules before making the relevant
       implementation decisions. Read the relevant sections directly in each guide.
    
    ## Find the applicable rules
    
    Use the [development skill index](skills/z-skills/SKILL.md) to select a workflow by task.
    
    | When the task involves | Open |
    | --- | --- |
    | Choosing types, containers, strings, storage or ownership, errors, callbacks, metadata, synchronization, timers, or persistence | [docs/framework.md](docs/framework.md). Before choosing an STL or third-party facility, check the [API comparison](docs/z_stl_boost_folly_bde_rust.md#contents) for a Z equivalent. |
    | Adding, maintaining, or testing Node.js scripts and programs | [docs/node.md](docs/node.md) |
    | Changing I/O, Rx/Tx ownership, dispatch, cross-shard handoffs, lifetime, or teardown | [docs/io.md](docs/io.md) and the relevant I/O sections of [docs/framework.md](docs/framework.md#io-and-system-integration). |
    | Changing build files, placing code or tests, configuring, building, debugging, or preparing a PR | [docs/build.md](docs/build.md). See [docs/dependencies.md](docs/dependencies.md) for toolchains, libraries, and optional peers. |
    | Writing or running tests, setting up fixtures, or checking interoperability and benchmarks | [docs/testing.md](docs/testing.md) and the affected test directory's README when present. |
    | Reviewing code for repository policy violations, auditing, or fixing flagged code | [skills/audit/SKILL.md](skills/audit/SKILL.md), especially the sections that match the change. |
    
    Library code lives in `<module>/src` and unit tests in `<module>/test`.
    Top-level build inputs are `CMakeLists.txt`, `CMakePresets.json`, and `cmake/`.
    Use `zconfig.sh` on Linux and `zconfig.ps1` on Windows. See [README.md](README.md)
    for platform setup.
    
    ## Work archive
    
    Start at [arc/index.md](arc/index.md). Each module or project has its own
    directory and index. Use `arc/build/` for shared build work, `arc/repository/`
    for repository-wide work, and `arc/arc/` for work on the archive itself.
    
    Within each project, number phases chronologically from `000`. Give each
    phase a short snake_case name describing the work, such as
    [`arc/zhttp/021_replay_policy_guards/`](arc/zhttp/021_replay_policy_guards/index.md).
    Keep plans, findings, and other artifacts in the phase directory. Summarize
    the work in its `index.md` and link supporting artifacts, source code, and
    documentation as needed. Keep the archive usable from a repository checkout.
    Add the phase to the project index and each new project to the top-level
    archive index.
    
    ## Before handing back code
    
    Review the final diff against the applicable repository and module rules.
    Check the changed declarations and naming, choices of Z APIs and types, and
    any ownership or allocation changes against the corresponding guide.
    Use [docs/testing.md](docs/testing.md) to select checks for the affected
    behavior. Report the checks run and any required verification still pending.
    # Z repository blueprint
    
    ## System Overview
    
    Z is a C++ framework organized into foundation libraries, scheduling and I/O, protocol transports and codecs, storage, application services, and tools. Module manifests define enabled build traversal; each linked contract describes the inspected implementation and its ownership, lifecycle, and side effects.
    
    ## Interface
    
    The directory contracts below are the architectural index. Source contracts identify installed libraries/headers, application-provided interfaces, and executable entry points. Examples and utilities have their own contracts where they contain production source.
    
    ## Work archive
    
    Start EGM work at the [archive index](./arc/index.md) and follow the
    [work archive rules in AGENTS.md](./AGENTS.md#work-archive). Keep plans,
    review findings, and verification evidence together in the relevant
    `arc/<project>/<NNN>_<short_snake_case_name>/` phase. Summarize the work
    and link its artifacts in the phase’s `index.md`. Link each new phase from
    the project index and each new project from the archive index.
    
    ## Subdirectories & System Boundaries
    
    | Directory | Boundary |
    | --- | --- |
    | [mingw](./mingw/EGM.md) | Build MSYS2 MINGW64 DLLs and import libraries for BFD and SFrame using installed static archives and explicit export definitions. |
    | [scripts](./scripts/EGM.md) | Build and run QUIC interoperability images, collect and report results, convert TOML, and maintain development inputs. |
    | [zdash](./zdash/EGM.md) | GTK telemetry dashboard with OAuth authentication, WebSocket subscriptions, and an installed module-session ABI. |
    | [zdb](./zdb/EGM.md) | Sharded database tables and caches, pluggable storage, host replication/recovery, persistent sagas, and database telemetry. |
    | [zdb_pq](./zdb_pq/EGM.md) | PostgreSQL backing store for Zdb, native PostgreSQL types, and continuation-query benchmark. |
    | [zdb_sl](./zdb_sl/EGM.md) | SQLite implementation of the Zdb storage interface, scalar inspection extension, and storage benchmark. |
    | [zdbus](./zdbus/EGM.md) | Linux D-Bus integration with typed message adaptation and explicit scheduler ownership. |
    | [zdf](./zdf/EGM.md) | Compressed typed dataframes, time series, historical/live readers, and statistics over Zdb storage. |
    | [ze](./ze/EGM.md) | Native error wrappers and structured diagnostic event construction and formatting. |
    | [zf](./zf/EGM.md) | Reflection-backed field metadata and codecs for JSON, CBOR, D-Bus, ASN.1, CLI, URI, CSV, Cf, TOML and YAML, with shared owned configuration trees. |
    | [zfb](./zfb/EGM.md) | FlatBuffers wire support integrated with native framework metadata, explicit verification and borrowed access, canonical reflection/schema export, and native C++ schema generation. |
    | [zfix](./zfix/EGM.md) | Schema-driven FIX encoding/dispatch and managed or externally managed TCP/TLS transport, with typed examples, load tools and benchmarks. |
    | [zgrpc](./zgrpc/EGM.md) | Typed gRPC over the framework HTTP/protobuf stack, with bounded framing and metadata, invalidatable call handles, and asynchronous client/server teardown. |
    | [zgtk](./zgtk/EGM.md) | GTK scheduling, value/callback adapters, and tree models. |
    | [zhttp](./zhttp/EGM.md) | Typed HTTP/1, HTTP/2 and HTTP/3 clients/servers over TCP, TLS and QUIC, with discovery, pooling, streaming and command-line utilities. |
    | [zi](./zi/EGM.md) | Platform files and processes, scheduled network I/O and buffers, stream framing, shared-memory rings, logging, DNS, and I/O telemetry. |
    | [zjrpc](./zjrpc/EGM.md) | Typed JSON-RPC 2.0 codecs, bounded dispatch/correlation and stdio/HTTP/WebSocket endpoints, with arithmetic examples. |
    | [zm](./zm/EGM.md) | Runtime foundation for allocation, ownership, containers, synchronization, threads, scheduling, diagnostics and telemetry. |
    | [zmcp](./zmcp/EGM.md) | Typed MCP tool schemas and protocol lifecycle over JSON-RPC HTTP, WebSocket and stdio transports, with arithmetic client/server examples. |
    | [zpb](./zpb/EGM.md) | Protobuf wire support integrated with native framework metadata, explicit verification and materialization, descriptor reflection, and native schema compilation. |
    | [zquic](./zquic/EGM.md) | QUIC v1 transport over UDP with TLS, streams, loss recovery, flow/congestion control, migration and optional qlog. |
    | [zrest](./zrest/EGM.md) | Typed REST catalogs and client/server lifecycle over Zhttp, with bounded body/SSE handling and native OAuth client/server examples. |
    | [zrl](./zrl/EGM.md) | Terminal input/output, readline and CLI lifecycle, keymap-driven editing, filesystem completion, and in-memory history. |
    | [zt](./zt/EGM.md) | Dynamic arrays and strings, bitmaps and windows, regex and text adapters, and timezone/platform utilities. |
    | [ztc](./ztc/EGM.md) | Telemetry and control services connecting application publishers over local shared rings to authenticated WebSocket subscribers through an agent and hub. |
    | [ztcp](./ztcp/EGM.md) | TCP transport and ping/pong examples built on the framework multiplexer. The library provides CRTP client/server links, allocator-backed streams, telemetry, and asynchronous connection teardown. |
    | [ztls](./ztls/EGM.md) | TLS transport over the framework multiplexer, with cryptographic primitives, age encryption, and secret storage. Ztls embeds its TLS 1.3 engine and uses OpenSSL libcrypto. |
    | [zu](./zu/EGM.md) | Foundation library for low-level types, compile-time reflection, containers, numeric/text codecs, time values and test infrastructure. |
    | [zum](./zum/EGM.md) | Zum groups the service-side authentication library, persistent authorization daemon, management CLI, and a native-client/resource-server example. It builds on Zhttp/Zrest, Ztls, Zdb, Vault and the framework scheduler; daemon telemetry uses Ztc. The existing [README.md](./zum/README.md) describes deployment and provisioning. |
    | [zv](./zv/EGM.md) | Configuration file I/O and runtime parameter adaptation. |
    | [zws](./zws/EGM.md) | WebSocket framing and HTTP transport adaptation, with command-line client/server programs and a loopback benchmark. |
    | [zpkt](./zpkt/EGM.md) | Linux AF_XDP raw packet service and packet validation utilities. Application protocol adaptation and scheduling remain outside the library; its boundary covers arenas, packet allocation/return, kernel rings, receive/wake, and retirement. |
    
    ## Global Invariants
    
    - Borrowed wire views require surviving backing storage; verification and materialization are distinct operations in the [protobuf](./zpb/src/EGM.md) and [FlatBuffers](./zfb/src/EGM.md) codecs.
    - Thread ownership and shutdown ordering are explicit component contracts. Drain pending work before finalization as required by the [D-Bus](./zdbus/src/EGM.md), [gRPC](./zgrpc/src/EGM.md), and [REST](./zrest/src/EGM.md) endpoints; retained buffers and application objects must survive their callbacks.
    - Storage completion semantics are backend-specific. Follow the documented transaction and recovery behavior of [SQLite](./zdb_sl/src/EGM.md) and [PostgreSQL](./zdb_pq/src/EGM.md), rather than inferring durability from a generic callback.
    - Build dependencies are not automatically refreshed across sibling directories. Follow [build guidance](./docs/build.md) when changing a lower layer and rebuilding dependents.
    
    ## Global Side Effects
    
    Depending on the selected components, operations allocate storage, schedule work, invoke application callbacks, access files, open network endpoints, or mutate databases. The module contracts specify their concrete effects and teardown requirements.
    
    Repository [scripts](./scripts/EGM.md) can build/clean, operate containers, write artifacts, and publish images. The [MinGW helper](./mingw/EGM.md) can install packages and libraries. Their execution effects are separate from this documentation bootstrap.
    
    ## System Verification
    
    From a configured repository build root, run:
    
    ```sh
    make -j8
    # Zdf
    
    ## Overview
    
    Runtime dataframes with compressed series, timestamps, historical and live
    readers, and statistics over Zdb storage.
    
    ## Subdirectories & Boundaries
    
    - [src](./src/EGM.md): storage integration, codecs, readers/writers, and statistical structures.
    
    ## Interface
    
    `Store` opens named `Series` and catalogued `DataFrame` instances; `Stats` and `StatsTree` provide incremental aggregation and ordering. [src/ZdfStore.hh:Store] [src/ZdfSeries.hh:Series] [src/Zdf.hh:DataFrame] [src/ZdfStats.hh:Stats]
    
    ## Invariants
    
    - One catalog row identifies a dataframe by namespace and name. A standalone
      name identifies one series on its owning shard across all types and
      predictors. Wait for creation before reopening the name.
      [src/ZdfStore.cc:Store::Open] [src/ZdfStore.hh:Store::openSeries]
    - `Store::dbCf` registers eight tables and returns the `DictLimits` passed
      to `Store::init`. Open standalone labels with `openSymSeries` or declare
      a `String` series field in any key. An unkeyed `String` series stores
      direct text. A `Bytes` series stores direct binary. All three reject
      `Index`, `Delta` and `Delta2`. [src/ZdfString.hh:StringSeries]
    - `openStrSeries` and `openByteSeries` accept `Compression::T` for future
      writes. `Store::init` accepts a plugin directory. Direct values up to
      4,093 bytes use per-value tags and fall back to raw on ties or expansion.
      Dataframe direct fields use raw. Zero length means null for all three
      representations. [src/ZdfStore.hh:Store] [src/ZdfBytes.hh]
    - Each symbol series retains one dictionary through prefix purge. Exceeding its
      entry or text budget rejects a new label before any series advances.
      Reopening under a smaller budget than stored usage fails. Copy borrowed
      text and binary data before the dataframe callback returns, including
      bulk completion. For standalone direct readers, call `own()` before
      retaining a shadow array.
      [src/ZdfString.cc:StringSeries::load] [src/ZdfRead.hh:TupleFn]
    - Followers selecting series indexes receive a callback-scoped `ZfVTuple`.
      Followers supplying `ReadSeries` buffers receive a `ReadRange` for each
      aligned batch. Series readers receive individual values.
      [src/ZdfRead.cc:FollowCtrl::project] [src/ZdfRead.hh:BatchFn]
    - Each reader and writer retains its own field mapping. Keep any supplied
      schema alive through completion and respect shard affinity.
      [src/Zdf.hh:DataFrame::Mapping] [src/ZdfSeries.hh:Series]
    - Scalar signed and unsigned integer fields use signed `int128_t` series and
      ordered keys. Readers map nulls to each field's sentinel and reject
      unrepresentable projections. A non-null `UInt128` greater than 2¹²⁷−1
      fails before any series advances. Once appending starts, a write failure
      can leave series at different logical offsets.
      [src/Zdf.cc:DFWriter::write] [src/Zdf.cc:DataFrame::Mapping::populate]
    - `locate()` requires nondecreasing values. A successful purge advances
      the logical head while leaving the physical block rows in storage.
      [src/ZdfRead.cc:DataFrame::readBy] [src/ZdfSeries.hh:Series::purge]
    
    ## Side Effects
    
    Creates and updates Zdb metadata/payload rows, posts shard work, mutates compressed blocks, and invokes reader/writer callbacks. [src/ZdfStore.cc:Store::Open] [src/ZdfSeries.hh:Series::saveBlk] [src/ZdfSeries.hh:Series::write_notify]
    
    ## Verification
    
    From the configured repository root, run `make -j8 && make -C zdf test`. Run `make -C zdf itest` for cross-process SQLite persistence.
    # Zarrow
    
    Zarrow builds native record batches and exchanges them as Apache Arrow IPC
    streams and files. Link `Z::arrow` and include `<zof/Zarrow.hh>`. Select
    `arrow` in `zconfig` to build the library. The component needs the Z
    foundation, Zfb and Zcomp.
    
    ## Values
    
    | Arrow type | Native value | Arrow export |
    | --- | --- | --- |
    | Bool | Byte with false, true and the unsigned-byte null sentinel | Bool |
    | Integers through 64 bits | Matching signed or unsigned width | Matching integer |
    | Float16, Float32, Float64 | `double` | Float64 |
    | Decimal32, Decimal64, Decimal128, Decimal256 | `ZuDecimal` | Decimal128(38,18) |
    | Date32, Date64, Time32, Time64, Timestamp | `ZuTime` | Timestamp(ns, UTC) |
    | Duration | Signed nanoseconds | Int64 |
    | Utf8, LargeUtf8, Binary, LargeBinary | Int32 offsets and payload | Utf8 or Binary |
    | Dictionaries of Utf8 or LargeUtf8 | Int32 codes and immutable label dictionary | Int32 dictionary of Utf8 |
    
    Import applies the native null sentinels. Arrow NaNs, empty string or
    binary values, empty dictionary labels and null dictionary labels become
    null. Signed zero survives. Decimal rescaling truncates excess fractional
    digits toward zero and maps out-of-range coefficients to null. An unzoned
    timestamp is interpreted as UTC. Zarrow reports unsupported types such as
    nested fields, extensions, calendar intervals and native 128-bit integers
    when binding the schema. Timestamp export requires the instant to fit signed
    64-bit nanoseconds.
    
    `Schema::make` copies names and metadata. A schema addresses columns by
    ordinal and permits duplicate names. Use `Array::fixed` or `Array::variable`
    for existing buffers and `Array::copy` for transient text or binary spans.
    Use `RecordBatch::make` to validate the column types and lengths.
    
    ## Reading and retention
    
    A reader moves a batch into its callback. Compatible raw buffers borrow
    input bytes through callback return. Converted and decompressed allocations
    move with the batch. A slice shares compatible backing.
    
    ```cpp
    Zarrow::RecordBatch saved;
    Zarrow::BatchFn consume{[&saved](Zarrow::RecordBatch batch) {
      if (!batch.rows()) return;
    
      auto venue = batch.columns()[1].text(0);
      // Read venue now, or copy just this value into an owning string.
      ZtString<ZtStringHeapID<"Example.Venue">> ownedVenue{venue};
    
      batch.own();
      saved = ZuMv(batch);
    }};
    ```
    
    Call `own()` before retaining a batch or slice beyond the callback.
    It detaches borrowed buffers and leaves owned allocations in place.
    `StreamReader::feed` accepts arbitrary fragments. Call `finish()` on
    transport EOF. Use `FileReader` with an owned bounded image or a path and
    published length. Indexed reads decode the selected record directly. A
    callback can close the file reader while its input remains stable.
    
    ## Writing and codecs
    
    The writers accept an `OutputFn` and a fixed schema. The sink receives
    immutable output storage and a completion callback. A writer accepts one
    operation at a time. The sink retains its buffer through partial writes and
    settles the completion once. The writer retains the submitted batch until
    settlement. Call `finish()` to emit the stream terminator or complete the
    file footer. Publish the file after that operation completes.
    
    Pass `Compression::Plain`, `Compression::Lz4` or `Compression::Zstd`.
    Configure paths to the corresponding installed Zcomp modules through
    `Options::lz4` and `Options::zstd`. Plain IPC and raw fallback reads need
    no codec module. The IPC body uses complete LZ4 or Zstandard frames.
    `Options::bufferLimit` bounds the spans passed to a codec. Share one
    `CodecWorker` through `Options::worker` for endpoints running on the
    same worker. Drain that worker before releasing the final reference.
    
    ## Live transport
    
    Use a worker for decoding and delivery. An Rx transport can call the
    `StreamReader::feed` overload with its running `ZiMultiplex` and worker ID.
    A retained input is retired back on Rx after its final use. When the
    input is a borrow, the overload queues a copy before retiring the
    original on Rx. The retirement callback can submit the next input
    immediately. Supply an owner or a retirement callback that holds a
    shared region stable across the handoff. A late subscriber needs a schema
    and the current dictionary state before any dependent records.
    
    Use `txOutput` with a Tx sink that completes on that shard. The adapter
    posts completion back to the worker. Transport setup, reuse, admission
    and remote acknowledgement are application responsibilities. At shutdown,
    stop Rx admission, drain accepted worker operations, and drain transport
    completion and retirements before destroying the reader, writer,
    multiplexer or its allocator registrations.
    
    [Native integration tests](itest/README.md) ·
    [Independent interoperability test](interop/README.md)
    z_add_library(Zarrow
      EXPORTS Zarrow_EXPORTS
      SOURCES Zarrow.cc ZarrowWire.cc ZarrowConvert.cc ZarrowStream.cc ZarrowDictionary.cc ZarrowFile.cc ZarrowIPC.cc
      HEADERS ZarrowLib.hh Zarrow.hh
      PRIVATE_HEADERS Zarrow_.hh ZarrowWire.hh ZarrowIPC.hh ZarrowStream.hh)
    z_add_library(Zdf
      EXPORTS Zdf_EXPORTS
      SOURCES Zdf.cc ZdfLib.cc ZdfRead.cc ZdfSeries.cc ZdfStore.cc ZdfString.cc
      HEADERS ZdfLib.hh ZdfTypes.hh ZdfCompress.hh ZdfScale.hh ZdfSchema.hh ZdfBlk.hh ZdfStore.hh
        Zdf.hh ZdfRead.hh ZdfSeries.hh ZdfString.hh ZdfBytes.hh ZdfStats.hh ZdfStatsTree.hh
      PRIVATE_HEADERS ZdfTest.hh)
    target_compile_options(Zdf PUBLIC -fwrapv)
    option(Z_DF_TEST "Enable Zdf save mocks and workload counters" OFF)
    if(Z_DF_TEST)
      target_compile_definitions(Zdf PUBLIC "$<BUILD_INTERFACE:Zdf_TEST>")
    endif()
    install(FILES LICENSE.GPL-3.0 LICENSE.GCC-exception-3.1 NOTICE.txt
      DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/libzof-df"
      COMPONENT runtime-df)
    # Zdf
    ## Features
    ## Public headers
    #include <zof/ZdfStore.hh>
    ## Dataframe schema
    ### Field and codec mapping
    ## Storage and caching
    ## Store lifecycle
    ### String dictionary limits
    ## Shards and callbacks
    ## Opening a dataframe
    ## Writing tuples
    ## Reading tuples and series
    ### Following batches
    ### Following tuples
    ## Time series
    ## Standalone series
    ### Symbol series
    ### Direct text and binary series
    ## Retention and purge
    ## Rolling statistics
    ## Current constraints
    ## Source map
    ## Building and testing
    To extend a known facet, check the result of `ZfMkFactory<O, Facet>()` for
    `ZeException` before adding fields to the returned factory. A `ZfVTuple`
    borrows its schema, so keep the finished factory alive at a stable address
    until all its rows are gone. Use `ZfLocal(&factory)` for a scoped row.
    Pair heap allocation through `alloc()` with the same schema's `free()`.
    See [tuple construction and ownership](../zf/README.md#tuple-schemas-and-vector-ownership).
    
    #### Format adapters
    
    - Use `ZuStruct` and `ZfStruct` for compile-time extract/transform metadata.
    - Follow the [format adapter conventions](adapter_patterns.md) when binding
      that metadata to a wire or text format.
    - For CLI and configuration (`ZfCLI`, `ZfCf`, `ZfTOML`, `ZfYAML`), keep
      defaults in C++ constructors/member initializers. Apply configuration with
      `update()` to fields marked `Mutable`, preserving omitted values. Do not
      duplicate these defaults with `Deflt<>` or add `Ctor<>` unless a consumer
      actually constructs the object from field arguments.
    - `Range<Min, Max>` bounds may have different types; do not cast bounds merely
      to make their types match. Use representation limits such as `INT_MAX`
      rather than arbitrary powers of two for maxima unless a protocol or
      implementation imposes a smaller bound.
    - Use metadata integrations instead of ad hoc parsing: JSON `ZfJSON`, ASN.1 `ZfASN1`, CLI `ZfCLI`, CSV `ZfCSV`, URI query `ZfURI`, and FlatBuffers `Zfb`.
    - Use `Zfb::save`, `Zfb::load`, typed views, and `Zfb::handler` for
      object construction, loading and updates from `ZfStruct` metadata.
      Use `Zfb::IOBuilder` for pooled I/O buffers. Already serialized nested
      roots are copied as byte spans, preserving field presence and defaults.
    - Canonical FlatBuffers APIs and generated schemas belong only in explicit
      interoperability fixtures. FlatBuffers wire reflection uses in-memory BFBS spans
      generated by `Zfb`; verify external data at ingress, without re-verifying
      trusted spans generated or handed off within the process.
    
    ### Concurrency and sharding
    - Use `ZmScheduler` for thread pools.
    - Use `ZmScheduler` `isolated` threads for sharding: associate data with specific threads to minimize sharing, locking, and atomics.
    - Dedicate threads and their data to independent Rx and Tx in I/O.
    Select `all` for every production library and application supported on the
    target platform, including the `zdash` GTK dashboard. On Linux, this also
    includes all packet backends. The build profile still controls which tests,
    examples, or benchmarks are enabled.
    
    On Linux, the `packet` bundle includes Zpkt, AF_PACKET, AF_XDP, and Zutcp's
    user-mode TCP/IP and UDP stack.
    Add `pkt_dpdk`, `pkt_sf`, or `pkt_mlx` to the `packet` selection for those
    additional plugins.
    Install the chosen plugins with the matching Zpkt release and pass the
    appropriate driver path to the Env.
    [Packet I/O dependencies](dependencies.md#linux-packet-io)
    
    The `telemetry` bundle includes the telemetry libraries and the `ztcagent`
    and `ztchub` programs. The `identity` bundle includes the identity client and
    daemon. Select `tc`, `tc_app`, or `um` to build the corresponding SDK
    library and its dependencies.
    
    On Linux, `make pkg` builds packages for the selected production components
    and writes them to `packages/` in the checkout. It detects the Debian, Arch,
    or Red Hat family from the host distribution. [Packaging Z](../packaging/README.md)
    
    ### Source archive verification
    
    Create the archive from the release commit, then verify it as a regular
    user in the prepared offline Linux build environment. Run a consumer job and a
    contributor job with explicit suites. Both commands require Node.js 22.12 or
    later and the `xz` command. The verifier uses `xmllint` for suite reports.
    Install the locked packaging tools before entering the offline environment.
    
    ```sh
    pnpm --dir packaging install --frozen-lockfile --ignore-scripts
    archive=$(packaging/source-archive /tmp/z-release)
    packaging/verify-source-archive "$archive"
    packaging/verify-source-archive "$archive" --suite unit:zu
    ```
    
    The verifier uses read-only sources, a separate build directory, and a
    staged install. It gives selected CTest suites a writable `Z_LOGDIR`
    inside the verification workspace. It runs each SDK consumer
    through CMake and pkg-config after relocating the install. The default
    foundation check links each foundation library directly. Use `--components`
    # Codex conversation
    
    ## User
    
    how would `zdf` naturally add Apache Arrow support using Z framework (i.e. no external dependency)?
    
    ## Assistant
    
    I’ll use the repository’s Z development skill index to check how `zdf` stores data and how Z handles ownership and I/O. Then I’ll compare those choices with Arrow’s specifications and recommend a starting point.
    
    ## Activity
    
        $ cat skills/z-skills/SKILL.md docs/guidelines.md; ls zdf; ls zdf/docs; ls arc/zdf; cat arc/index.md | grep -iE 'zdf|arrow'
        ---
        name: z-skills
        description: Select a repository development skill when a user asks which Z workflow fits a task or where to find its instructions.
        ---
    
        # Find a Z development skill
    
        Match the requested outcome to a row and open that skill’s `SKILL.md`. Follow
        its links as the work requires them. For a question about which skill to use,
        give the matching file and explain when to use it. For a request to do the
        work, follow the selected skill within the requested scope.
    
        | When the user wants to… | Read |
        | --- | --- |
        | Trace current behavior or establish an EGM directory contract | [discovery](../discovery/SKILL.md) |
        | Turn a goal into agreed requirements | [requirements](../requirements/SKILL.md) |
        | Draft a plan or run a design review | [planning](../planning/SKILL.md) |
        | Define slice boundaries, dependencies, and acceptance criteria | [project-constraints](../project-constraints/SKILL.md) |
        | Resolve open questions or simplify an existing plan | [planning-clarification](../planning-clarification/SKILL.md) |
        | Decide which protocol validations and interoperability checks belong in a plan | [protocol-validation](../protocol-validation/SKILL.md) |
        | Implement an approved plan | [implementation](../implementation/SKILL.md) |
        | Run a task autonomously with authorized system and network access, out-of-sandbox execution, and `sudo` | [yolo](../yolo/SKILL.md) |
        | Choose build and test milestones | [build-and-test](../build-and-test/SKILL.md) |
        | Check code against repository policy or investigate a flagged violation | [audit](../audit/SKILL.md) |
        | Audit the implementation of a specific plan | [implementation-audit](../implementation-audit/SKILL.md) |
        | Simplify a completed implementation and correct regressions | [optimization](../optimization/SKILL.md) |
        | Check for design drift or resume work after a goal changes | [maintenance](../maintenance/SKILL.md) |
    
        If a sibling skill is missing from this table, check its frontmatter description.
    
        When editing this index or adding a workflow, run
        `scripts/zverify skills` to check maintained links and agent
        discovery routes. On native Windows use `scripts/zverify.ps1`.
        # Z framework engineering principles
    
        Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).
        Read before code changes; consult the map for task-specific rules.
    
        **Act as a principal software engineer who is a leading global expert
        in performance-oriented low-latency C++ systems and network programming.**
    
        ## Target systems
        - compilers: current gcc, clang
        - CPU: x64 intel/amd, ARM
        - OS: linux, windows
    
        ## General principles
        - time-to-market / engineering velocity is less important than:
          - design/implementation integrity
          - run-time performance
        - latency is more important than throughput
        - copying and heap memory allocations are minimized
          - where heap allocations are necessary, they use tunable heaps, except for
            objects managed by `ZmSingleton` or `ZmSpecific`
    arc/zdf/002_compat/questdb.md:**High feasibility for fixed-table ingestion, including late trades, followed by a small HTTP query.** An official QuestDB sender can emit text InfluxDB Line Protocol (ILP) over HTTP. A reader can retrieve rows with their column names and types over REST. This profile exercises Zdf's append and projection paths and gives an existing application a useful round trip. Frequent narrow queries over large backfills may justify a secondary index. PostgreSQL drivers need a separate protocol implementation. [ILP interface](https://questdb.com/docs/connect/compatibility/ilp/overview/) · [REST query interface](https://questdb.com/docs/connect/compatibility/rest-api/) · [PGWire](https://questdb.com/docs/connect/compatibility/pgwire/overview/)
    arc/zdf/002_compat/influxdb.md:OSS 1.x adds `/write` database/retention-policy conventions and a larger InfluxQL surface. OSS 2.x native queries use Flux and annotated CSV with group keys, datatypes and table boundaries. InfluxDB 3 Core has distinct SQL/InfluxQL HTTP APIs and Arrow Flight clients. Each requires a separate query execution and result-encoding commitment. Bucket administration, retention and token provisioning are further client-visible APIs. [v1 writes](https://docs.influxdata.com/influxdb/v1/api/write/) · [Annotated CSV](https://docs.influxdata.com/influxdb/v2/reference/syntax/annotated-csv/) · [InfluxDB 3 query interfaces](https://docs.influxdata.com/influxdb3/core/query-data/execute-queries/influxdb-v3-api/)
    arc/zdf/002_compat/kdb.md:- **Storage and time.** Use a fixed Zdf frame with a locally generated primary write time. Keep the q timestamp as a separate signed nanosecond value relative to 2000-01-01, price as a double, size as a signed integer, and the symbol as a persistent dictionary ID. Reconstruct the q types on reply, including typed nulls where supported. Record validity separately wherever a q value collides with a Zdf sentinel. The late trade takes the next offset. Scan visible offsets and apply predicates to the supplied trade timestamp. A secondary index on symbol and trade time can accelerate narrow historical queries. [q types and nulls](https://code.kx.com/q/basics/datatypes/) · [Zdf codec limits](../../../zdf_db/README.md#field-and-codec-mapping) · [Write-time assignment](../../../zdf_db/src/ZdfDBTable.hh#L238)
    arc/zdf/002_compat/timescaledb.md:| Standalone Z server | Ztcp/Ztls can carry the bytes. Implement startup/authentication, session parameters, simple and extended query state, type OIDs and codecs, row descriptions, completion/error framing, and SQL execution. Add COPY if the writer uses it. | A particular driver's insert and prepared query after its actual startup and metadata requests pass. Even this narrow workflow is substantial. |
    425f6133e
    ✓ • 929ms

## Activity

    $ cat zdf/src/EGM.md | head -92; cat zarrow/src/Zarrow.hh; rg -n 'bulk|[Bb]atch|read\(|write\(|follow\(|ReadSeries|WriteSeries|append\(' zdf/src/{Zdf,ZdfRead}.hh; rg -n 'zarrow|\barrow\b|\bdf\b' cmake/*cmake | head -85; rg -n '^#+ ' docs/adapter_patterns.md; rg -n -i 'zdf|arrow' TODO.md
    # Zdf dataframes and time series
    
    ## Overview
    
    Runtime dataframes and compressed field series backed by Zdb tables, with historical/live readers and incremental statistics.
    
    ## Interface
    
    - `Store` opens named series and catalogued dataframes by namespace and name.
      `DataFrame` reads and writes native objects and runtime tuples directly.
      [ZdfStore.hh:Store] [Zdf.hh:DataFrame] [Zdf.hh:DataFrame::Mapping]
    - `Series<Decoder>` exposes seek/find readers, writer acquisition, counts, and reader/writer shutdown. Reader `Ctrl` supports seek/find, callback replacement, pause, stop, and purge. `TimeSeries` converts epoch-relative nanoseconds to scale-18 decimal seconds. [ZdfSeries.hh:Series] [ZdfSeries.hh:Reader::Ctrl] [ZdfSeries.hh:TimeSeries]
    - `IntDecoder` and `DecimalDecoder` pair with `IntEncoder` and `DecimalEncoder`
      for raw integers and scale-18 mantissas. `DeltaDecoder` and `DeltaEncoder`
      compose with either pair. `FloatDecoder` and `FloatEncoder` use XOR floating
      compression. `Blk` wraps packed metadata and cached payload rows.
      [ZdfCompress.hh:IntDecoder] [ZdfCompress.hh:DecimalDecoder] [ZdfBlk.hh:Blk]
    - `Stats` supplies count/total/mean/population variance/deviation; `StatsTree` adds duplicate-aware order, rank, median, and extrema. [ZdfStats.hh:Stats] [ZdfStats.hh:StatsTree]
    - Persistence uses eight tables. `zdf.frame` holds the catalog and `zdf.series`
      holds series identity and the retained head. `zdf.dict` holds immutable
      label bytes keyed by series ID and ascending UInt32 code. `zdf.blk_int`,
      `zdf.blk_decimal`, and `zdf.blk_float` hold typed block endpoints.
      `zdf.blk_bytes` holds offsets and counts for direct text and binary.
      `zdf.blk_data` holds the shared payloads.
      [ZdfSchema.hh] [ZdfStore.cc:Store::dbCf]
    - `SeriesValue` and `SeriesBuffer` use matching integer, decimal and
      floating-point alternatives. Text and binary use `ZuCSpan`, `ZuBSpan`
      and buffers `ZuSpan<ZuCSpan>`, `ZuSpan<ZuBSpan>`.
      Readers validate keys and spans before dispatch. Projected followers
      populate a `ZfVTuple` in selection order
      using the declared field types for historical and live tuples.
      [ZdfRead.cc:FollowCtrl::project] [ZdfRead.cc:DataFrame::readBy]
    - Bulk followers decode directly into caller-supplied spans and report
      one `ReadRange` per batch. Live writes fill those same spans. The
      subscriber keeps them alive through stop completion and copies borrowed
      text and binary data during delivery. Delivery pins hold the backing
      blocks through synchronous or posted callbacks and release them on
      delivery or discard. [ZdfRead.hh:BatchFn] [ZdfRead.cc:FollowCtrl::append]
    
    ## Invariants
    
    - The store outlives opened frames and operation callbacks. A frame owns
      its restored factory. Direct series references retain only the series.
      Callers must avoid reopening a frame in a way that creates a duplicate
      live component series. Dataframe readers and writers retain the frame
      during use. [Zdf.hh:DataFrame] [ZdfSeries.hh:SeriesOwner]
    - Shard-sensitive series operations assert invocation on their owner. Store dispatch forwards through Zdb: `run` posts; `invoke` can execute inline on the owning shard. Dispatch itself is not a completion barrier. [ZdfSeries.hh:Series::invoked] [ZdfStore.hh:Series<Decoder>::run] [ZdfStore.hh:Series<Decoder>::invoke]
    - Block size/count limits are 4096; packed offsets use 47 bits and counts use 12 bits with count-minus-one encoding. Codec search callbacks must not skip beyond the offered run. [ZdfTypes.hh:BlkSize] [ZdfTypes.hh:MaxBlkCount] [ZdfBlk.hh:Blk::init] [ZdfCompress.hh:IntDecoder_::search]
    - Value-based find requires monotonically increasing values. `readVec` requires positive length and sufficient caller storage. Historical callbacks can pause delivery by returning false; live notification ignores that return and uses explicit pause/stop controls. [ZdfSeries.hh:Reader::Ctrl] [ZdfSeries.hh:Series::readVec] [ZdfSeries.hh:Reader::nextValue] [ZdfSeries.hh:Reader::notifyValue]
    - Only one writer is admitted per series. `stopWriting` invokes its callback
      immediately if no writer exists. Writer acquisition can call its continuation
      inline when resuming a partially filled block.
      [ZdfSeries.hh:Series::write] [ZdfSeries.hh:Series::stopWriting] [ZdfSeries.hh:Series::write_loadedBlk]
    - A database has one schema major. Compatible higher minors persist schema
      JSON and starting offsets on open. Direct series use physical offsets and
      dataframes use logical offsets. [ZdfStore.cc:Store::Open] [ZdfRead.cc]
    - Callers sequence opens of the same dataframe key. Each request starts
      directly on its shard. Compatible reopens reuse the active frame.
      [ZdfStore.cc:Store::openDF_] [ZdfStore.cc:Store::activeDF]
    - A standalone shard and name pair selects one series across codecs.
      Opens reject reserved dataframe names and stored types that differ from
      the requested type and predictor. The persistent type codes are 1–3 for
      integer, 4–6 for decimal, 7 for floating point, 8 for time, 9 for symbols,
      10 for direct text and 11 for direct binary. The integer and decimal
      triplets are plain, delta and delta-of-delta.
      [ZdfStore.hh:Store::openSeries_] [ZdfTypes.hh:SeriesType]
    - Direct entries store a tag, little-endian UInt16 stored length and
      payload. Validate framing within the used length and count. Tags
      0–3 select raw, LZ4, Snappy and Zstandard. Skipping entries requires only
      their framing. Resolve plugins lazily on the owning shard. Standalone
      reads move a shadow or an owned array to the consumer. Dataframe
      readers borrow raw spans. Offline splices preserve existing entries.
      [ZdfBytes.hh] [ZdfStore.hh:Store] [ZdfSeries.hh:Series]
    - `StringSeries` owns a private integer series. Empty spans become the signed
      integer null. Each nonempty label gets its first-use code on local
      dictionary insert acceptance, before any referencing block can be saved.
      A failed later write cannot reclaim an accepted code. Zdb owns durability.
      [ZdfString.cc:StringSeries::Writer::commit] [ZdfSchema.hh:DB::Dict]
    - Reopen scans grouped dictionary rows in code order before publishing
      the series on its shard. The hash owns immutable text. Indexed spans
      borrow the nodes until the series is released. Readers check codes
      while decoding and report an unknown code at the offending offset.
      The application handles UTF-8 validity and omits the BOM. Zdf performs
      no decoding or normalization of label bytes.
      [ZdfString.cc:StringSeries::load] [ZdfString.cc:StringSeries::decode]
    - Followers capture a replay end at subscription and an index end at
      each lookup. An exhausted indexed search resumes at its captured end.
      [ZdfRead.cc:FollowCtrl::locate] [ZdfRead.cc:FollowCtrl::pump]
    - Empty statistics return zero mean/variance; rank requires `0 <= n < 1`; median selects the upper middle for even counts. [ZdfStats.hh:Stats::mean] [ZdfStats.hh:Stats::var] [ZdfStats.hh:StatsTree::rank] [ZdfStats.hh:StatsTree::median]
    
    ## Side Effects
    
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // This code is licensed by the MIT license (see LICENSE for details)
    
    // Native record batches and Arrow interchange.
    
    #ifndef Zarrow_HH
    #define Zarrow_HH
    
    #ifndef ZarrowLib_HH
    #include <zof/ZarrowLib.hh>
    #endif
    
    #include <zof/ZuDecimal.hh>
    #include <zof/ZuSpan.hh>
    #include <zof/ZuTime.hh>
    #include <zof/ZuUnion.hh>
    
    #include <zof/ZmFn.hh>
    #include <zof/ZmHeap.hh>
    #include <zof/ZmObject.hh>
    #include <zof/ZmPolymorph.hh>
    #include <zof/ZmRef.hh>
    
    #include <zof/ZtArray.hh>
    #include <zof/ZtString.hh>
    
    #include <zof/ZePlatform.hh>
    
    #include <zof/ZfStruct.hh>
    
    #include <zof/ZiPlatform.hh>
    
    class ZiMultiplex;
    namespace Zcomp { struct Codec; }
    
    namespace Zarrow {
    
    template <typename T = void> using Result = ZuUnion<T, ZeException>;
    
    namespace Heap {
      enum { Batch, Dictionary, IPC, N };
    }
    
    ZarrowAPI uint64_t ownedBytes(unsigned heap);
    
    struct KeyValue {
      ZuCSpan    key;
      ZuCSpan    value;
    };
    
    struct Field {
      ZuCSpan            name;
      int                type = ZfFieldTC::String;
      bool                dictionary = false;
      bool                ordered = false;
      ZuSpan<const KeyValue>    metadata;
    };
    
    using BatchHeap = ZtArrayHeapID<"Zarrow.Batch">;
    
    class ZarrowAPI Schema : public ZmHeap<Schema>, public ZmObject {
    friend inline ZuStringT<"Zarrow.Batch"> ZmHeapID(Schema *);
    friend ZmHeap<Schema>;
    
    public:
      static Result<ZmRef<const Schema>> make(
        ZuSpan<const Field> fields, ZuSpan<const KeyValue> metadata = {});
    
      ZuSpan<const Field> fields() const { return m_fields; }
      ZuSpan<const KeyValue> metadata() const { return m_meta; }
    
    private:
      Schema() = default;
    
      ZtArray<Field, BatchHeap>    m_fields;
      ZtArray<KeyValue, BatchHeap>    m_metadata;
      ZmRef<ZmPolymorph>        m_owner;
      ZuSpan<const KeyValue>    m_meta;
    };
    
    using SchemaRef = ZmRef<const Schema>;
    
    class ZarrowAPI Buffer {
    public:
      Buffer() = default;
      explicit Buffer(ZuBSpan bytes, ZmRef<ZmPolymorph> owner = {}) :
        m_bytes{bytes}, m_owner{ZuMv(owner)} { }
    
      static Buffer copy(ZuBSpan bytes);
    
      ZuBSpan bytes() const { return m_bytes; }
      bool borrowed() const { return !!m_bytes && !m_owner; }
      Buffer slice(uint64_t first, uint64_t count) const;
    
    private:
      ZuBSpan        m_bytes;
      ZmRef<ZmPolymorph>    m_owner;
    };
    
    class Dictionary;
    class RecordBatch;
    using DictionaryRef = ZmRef<const Dictionary>;
    
    class ZarrowAPI Array {
    friend Dictionary;
    friend RecordBatch;
    
    public:
      Array() = default;
    
      static Result<Array> fixed(int type, uint64_t rows, Buffer values);
      static Result<Array> variable(int type, uint64_t rows, Buffer offsets, Buffer payload);
      static Result<Array> indices(uint64_t rows, Buffer codes, DictionaryRef labels);
      static Result<Array> copy(int type, ZuSpan<const ZuBSpan> values);
      static Result<Array> copy(ZuSpan<const ZuCSpan> values);
    
      int type() const { return m_type; }
      uint64_t rows() const { return m_rows; }
      bool dictionary() const { return m_dict; }
      DictionaryRef labels() const;
      bool borrowed() const;
      bool null(uint64_t row) const;
      ZuBSpan bytes(uint64_t row) const;
      ZuCSpan text(uint64_t row) const;
    
      // Fixed values, signed Int32 codes, or signed Int32 offsets.
      ZuBSpan values() const { return m_values.bytes(); }
      ZuBSpan payload() const { return m_payload.bytes(); }
      int32_t offsetBase() const { return m_offsetBase; }
      template <typename T> ZuSpan<const T> values() const {
        if (!valueType<T>()) return {};
        auto data = values();
        return {reinterpret_cast<const T *>(data.data()), data.length()/sizeof(T)};
      }
    
      Result<Array> slice(uint64_t first, uint64_t count) const;
      void own();
    
    private:
      template <typename T> bool valueType() const {
        using namespace ZfFieldTC;
        if constexpr (ZuIsSame<T, int32_t>{})
          return m_dict || m_type == Int32 || m_type == String || m_type == Bytes;
        else if constexpr (ZuIsSame<T, uint8_t>{}) return m_type == UInt8 || m_type == Bool;
        else if constexpr (ZuIsSame<T, int8_t>{}) return m_type == Int8;
        else if constexpr (ZuIsSame<T, uint16_t>{}) return m_type == UInt16;
        else if constexpr (ZuIsSame<T, int16_t>{}) return m_type == Int16;
        else if constexpr (ZuIsSame<T, uint32_t>{}) return m_type == UInt32;
        else if constexpr (ZuIsSame<T, uint64_t>{}) return m_type == UInt64;
        else if constexpr (ZuIsSame<T, int64_t>{}) return m_type == Int64;
        else if constexpr (ZuIsSame<T, double>{}) return m_type == Float;
        else if constexpr (ZuIsSame<T, ZuTime>{}) return m_type == Time;
        else if constexpr (ZuIsSame<T, ZuDecimal>{}) return m_type == Decimal;
        else return false;
      }
    
      template <typename Fn> void borrowedRanges(Fn fn) {
        if (m_values.borrowed()) fn(m_values);
        if (m_payload.borrowed()) fn(m_payload);
      }
    
      Array(int type, uint64_t rows, Buffer values, Buffer payload = {}) :
        m_type{type}, m_rows{rows}, m_values{ZuMv(values)}, m_payload{ZuMv(payload)} { }
    
      void own(unsigned heap);
    
      int            m_type = -1;
      int32_t        m_offsetBase = 0;
      uint64_t        m_rows = 0;
      Buffer        m_values;
      Buffer        m_payload;
      ZmRef<const ZmPolymorph>    m_labels;
      bool            m_dict = false;
    };
    
    class ZarrowAPI Dictionary : public ZmHeap<Dictionary>, public ZmPolymorph {
    friend inline ZuStringT<"Zarrow.Dictionary"> ZmHeapID(Dictionary *);
    friend ZmHeap<Dictionary>;
    
    public:
      static Result<DictionaryRef> make(Array labels, bool ordered);
      const Array &labels() const { return m_labels; }
      bool ordered() const { return m_ordered; }
    
    private:
      Dictionary(Array labels, bool ordered) : m_labels{ZuMv(labels)}, m_ordered{ordered} { }
    
      Array    m_labels;
      bool    m_ordered;
    };
    
    using Columns = ZtArray<Array, BatchHeap>;
    
    class ZarrowAPI RecordBatch {
    public:
      RecordBatch() = default;
    
      static Result<RecordBatch> make(SchemaRef schema, uint64_t rows, Columns columns);
      SchemaRef schema() const { return m_schema; }
      uint64_t rows() const { return m_rows; }
      ZuSpan<const Array> columns() const { return m_columns; }
    
      Result<RecordBatch> slice(uint64_t first, uint64_t count) const;
      bool borrowed() const;
      void own();
    
    private:
      RecordBatch(SchemaRef schema, uint64_t rows, Columns columns) :
        m_schema{ZuMv(schema)}, m_rows{rows}, m_columns{ZuMv(columns)} { }
    
      SchemaRef    m_schema;
      uint64_t    m_rows = 0;
      Columns    m_columns;
    };
    
    using BatchFn = ZmFn<void(RecordBatch), ZmFnHeapID<"Zarrow.BatchFn">>;
    
    using SchemaFn = ZmFn<void(SchemaRef), ZmFnHeapID<"Zarrow.SchemaFn">>;
    using DoneFn = ZmFn<void(Result<>), ZmFnHeapID<"Zarrow.DoneFn">>;
    using OutputFn = ZmFn<void(Buffer, DoneFn), ZmFnHeapID<"Zarrow.OutputFn">>;
    
    // The Tx sink completes asynchronously on Tx, after releasing or retiring its output.
    // The returned sink posts completion back to the submitting worker.
    ZarrowAPI OutputFn txOutput(ZiMultiplex &mx, unsigned worker, OutputFn tx);
    
    namespace Compression {
      enum { Plain = -1, Lz4, Zstd };
    }
    
    class Codecs;
    
    class ZarrowAPI CodecWorker : public ZmHeap<CodecWorker>, public ZmObject {
    friend inline ZuStringT<"Zarrow.IPC"> ZmHeapID(CodecWorker *);
    friend Codecs;
    
    public:
      CodecWorker(Zi::Path lz4, Zi::Path zstd);
      ~CodecWorker();
    
    private:
      Result<Zcomp::Codec *> get(int codec);
    
      Zi::Path        m_lz4;
      Zi::Path        m_zstd;
      ZmRef<ZmPolymorph>    m_instances[2];
    };
    
    struct Options {
      Zi::Path        lz4;
      Zi::Path        zstd;
      ZmRef<CodecWorker>    worker; // Share on the same worker shard.
      uint64_t        bufferLimit = INT32_MAX;
    };
    
    class ZarrowAPI StreamReader {
    public:
      StreamReader(SchemaFn schema, BatchFn batch, DoneFn done, Options options = {});
      ~StreamReader();
      StreamReader(const StreamReader &) = delete;
      StreamReader &operator =(const StreamReader &) = delete;
    
      // A supplied owner keeps the input alive until its last callback or discard.
      // A borrowed incomplete range is copied before returning.
      Result<> feed(Buffer bytes);
      // Call on Rx. Retirement runs on Rx after the worker drops the input.
      void feed(ZiMultiplex &mx, unsigned worker, Buffer bytes, DoneFn retire);
      Result<> finish();
      void cancel();
      // Call on Rx after stopping ingress. Completion runs on Rx after worker retirement.
      void cancel(ZiMultiplex &mx, unsigned worker, DoneFn stopped);
    
    private:
      class Impl;
      ZmRef<Impl>    m_impl;
    };
    
    namespace Detail { class Writer; }
    
    class ZarrowAPI StreamWriter {
    public:
      StreamWriter(OutputFn output, Options options = {});
      ~StreamWriter();
      StreamWriter(const StreamWriter &) = delete;
      StreamWriter &operator =(const StreamWriter &) = delete;
    
      // One operation at a time. The transport settles each output exactly once.
      Result<> open(SchemaRef schema, int compression, DoneFn done);
      Result<> write(RecordBatch batch, DoneFn done);
      Result<> finish(DoneFn done);
      void cancel();
    
    private:
      ZmRef<Detail::Writer>    m_impl;
    };
    
    class ZarrowAPI FileReader {
    public:
      explicit FileReader(Options options = {});
      ~FileReader();
      FileReader(const FileReader &) = delete;
      FileReader &operator =(const FileReader &) = delete;
    
      Result<> open(Buffer file);
      Result<> open(const Zi::Path &path, uint64_t length);
      SchemaRef schema() const;
      uint64_t batches() const;
      Result<> read(uint64_t index, BatchFn batch);
      void close();
    
    private:
      class Impl;
      ZmRef<Impl>    m_impl;
    };
    
    class ZarrowAPI FileWriter {
    public:
      FileWriter(OutputFn output, Options options = {});
      ~FileWriter();
      FileWriter(const FileWriter &) = delete;
      FileWriter &operator =(const FileWriter &) = delete;
    
      Result<> open(SchemaRef schema, int compression, DoneFn done);
      Result<> write(RecordBatch batch, DoneFn done);
      Result<> finish(DoneFn done);
      void cancel();
    
    private:
      ZmRef<Detail::Writer>    m_impl;
    };
    
    ZarrowAPI uint64_t mappedBytes();
    
    } // Zarrow
    
    #endif /* Zarrow_HH */
    zdf/src/ZdfRead.hh:38:using ReadSeries = ZuTuple<SeriesIndex, SeriesBuffer>;
    zdf/src/ZdfRead.hh:44:  void init(const DataFrame &frame, ZuSpan<const ReadSeries> selection);
    zdf/src/ZdfRead.hh:76:class ReadBatch {
    zdf/src/ZdfRead.hh:79:  using Values = ZtArray<T, ZtArrayHeapID<"Zdf.ReadBatch">>;
    zdf/src/ZdfRead.hh:94:  ~ReadBatch() { null(); }
    zdf/src/ZdfRead.hh:97:  void init(ZuSpan<ReadSeries> selection, ValueType &&valueType) {
    zdf/src/ZdfRead.hh:116:    const ReadSeries &info, unsigned pos, ZuSpan<const SeriesValue> live)
    zdf/src/ZdfRead.hh:124:  static void resize(ZuSpan<ReadSeries> selection, unsigned length) {
    zdf/src/ZdfRead.hh:166:using BatchFn = ZmFn<void(FollowCtrl &, ReadRange), ZmFnHeapID<"Zdf.BatchFn">>;
    zdf/src/ZdfRead.hh:173:  using Selection = ZtArray<ReadSeries, ZtArrayHeapID<"Zdf.Follow.Selection">>;
    zdf/src/ZdfRead.hh:181:  FollowCtrl(DataFrame *, ZuSpan<const ReadSeries>, BatchFn);
    zdf/src/ZdfRead.hh:207:  void append(Offset, ZuSpan<const SeriesValue>, ZuSpan<const DirectSlot>);
    zdf/src/ZdfRead.hh:215:  ReadBatch        m_buffers;
    zdf/src/ZdfRead.hh:219:  BatchFn        m_batch;
    zdf/src/ZdfRead.hh:225:  Offset        m_capacity = ReadBatch::Size;
    zdf/src/Zdf.hh:121:  void read(Offset first, ZuSpan<const ReadSeries>, ReadDoneFn) const;
    zdf/src/Zdf.hh:122:  void readBy(SeriesIndex, SeriesValue, ZuSpan<const ReadSeries>, ReadDoneFn) const;
    zdf/src/Zdf.hh:123:  void readTime(ZuTime, ZuSpan<const ReadSeries>, ReadDoneFn) const;
    zdf/src/Zdf.hh:127:  ZmRef<FollowCtrl> follow(
    zdf/src/Zdf.hh:136:  ZmRef<FollowCtrl> follow(
    zdf/src/Zdf.hh:137:    Offset first, ZuSpan<const ReadSeries>, BatchFn, CaughtUpFn = {}, ErrorFn = {});
    zdf/src/Zdf.hh:139:    SeriesIndex, SeriesValue, ZuSpan<const ReadSeries>, BatchFn, CaughtUpFn = {}, ErrorFn = {});
    zdf/src/Zdf.hh:141:    ZuTime, ZuSpan<const ReadSeries>, BatchFn, CaughtUpFn = {}, ErrorFn = {});
    zdf/src/Zdf.hh:149:  bool write(ZfVSchema *, ReadyFn, ErrorFn = {});
    zdf/src/Zdf.hh:150:  bool write(ZfVSchema *, SeriesIndex, TimeFn, ReadyFn, ErrorFn);
    zdf/src/Zdf.hh:193:  bool write(typename Callbacks<O>::Ready ready, ErrorFn error = {}) {
    zdf/src/Zdf.hh:195:    return write(schema, readyFn<O>(schema, ZuMv(ready)), ZuMv(error));
    zdf/src/Zdf.hh:198:  bool write(SeriesIndex time, typename Callbacks<O>::Time provider,
    zdf/src/Zdf.hh:202:    return write(schema, time, [provider = ZuMv(provider)](const void *o) {
    zdf/src/Zdf.hh:207:  void read(
    zdf/src/Zdf.hh:211:  void read(
    zdf/src/Zdf.hh:215:    return read(objectSchema<O>(), first, count,
    zdf/src/Zdf.hh:219:  void read(
    zdf/src/Zdf.hh:223:    return read(objectSchema<O>(), first, count,
    zdf/src/Zdf.hh:267:  ZmRef<FollowCtrl> follow(
    zdf/src/Zdf.hh:271:  ZmRef<FollowCtrl> follow(
    zdf/src/Zdf.hh:275:    return follow(objectSchema<O>(), first,
    zdf/src/Zdf.hh:279:  ZmRef<FollowCtrl> follow(
    zdf/src/Zdf.hh:283:    return follow(objectSchema<O>(), first,
    zdf/src/Zdf.hh:353:      ZuSpan<const ReadSeries>, unsigned, ZuSpan<const SeriesValue>, void *, ZuTime &) const;
    zdf/src/Zdf.hh:368:  void readUntil(Offset, Offset, ZuSpan<const ReadSeries>, ReadDoneFn, ReadBatch &) const;
    zdf/src/Zdf.hh:418:  bool write(const ZfVSchema *, const void *);
    zdf/src/Zdf.hh:490:      return write(schema, &tuple);
    zdf/src/Zdf.hh:502:      return write(schema, &tuple);
    zdf/src/Zdf.hh:521:      ok = writer.p<ZmRef<Writer<FloatDecoder>>>()->write(raw);
    zdf/src/Zdf.hh:524:      ok = writer.p<ZmRef<Writer<Codec>>>()->write(raw);
    zdf/src/Zdf.hh:528:      ok = writer.p<ZmRef<Writer<Codec>>>()->write(value);
    zdf/src/Zdf.hh:576:  bool write(const Object &tuple) {
    zdf/src/Zdf.hh:579:      return m_writer->write(tuple.schema, &tuple);
    zdf/src/Zdf.hh:583:      return m_writer->write(m_schema, &tuple);
    cmake/ZComponents.cmake:2:set(Z_COMPONENT_NAMES u m t e f i v fb pb grpc dbus db db_mem db_sl db_sl_inspect db_pq df df_pq arrow
    cmake/ZComponents.cmake:55:set(Z_PUBLIC_df_pq df)
    cmake/ZComponents.cmake:61:set(Z_EXPLICIT_ROLE_interop df_pq comp arrow)
    cmake/ZTests.cmake:142:      rest jrpc mcp db db_pq db_sl df rl tc um gtk dash)
    cmake/ZTargets.cmake:191:  elseif(Z_COMPONENT STREQUAL "df")
    1:# Z format adapter conventions
    11:## Latency and wire representation
    40:## Source layout and parser vocabulary
    63:## Facets, properties, and representations
    93:### Defaults declared by a UDT
    139:## Field and value dispatch
    164:## Object construction, persistence, and partial updates
    183:## Field presence, null, and defaults
    222:## Borrowed and owning fields
    245:## Scanning and diagnostics by format
    269:## SBE layouts and ownership
    294:## Checks for an adapter
    5:- [ ] `arc/zdf/002_compat/`: `codex resume 01a26576-7f4d-7400-86c0-d251b8be757e`
    9:## Zdf
    11:- need single call to load cudf column from zdf reader
    12:- need single call to load cudf table from zdf dataframe
    44:- reimplement mxmd on zdf
    ✓ • 0ms

## Activity

    $ sed -n '1,107p;213,458p;810,842p' zdf/README.md; cat cmake/ZComponents.cmake | head -85; ls zdf_pq; ls -d arc/zdf/*; rg -n '^#|[Aa]rrow|[Bb]ulk' arc/zdf/{009_cudf,017_api_review}/index.md; global -dx DFWriter | head; global -rx ReadSeries | head -30; cat docs/adapter_patterns.md | sed -n '1,37p;183,217p;222,244p'
    # Zdf
    
    `Zdf` is a low-latency, real-time embedded time-series database built on
    [`Zdb`](../zdb/README.md). A dataframe is a collection of named series
    aligned by logical offset. Each series contains values of one type.
    A tuple combines values at the same offset. In a tick dataframe,
    `time[i]`, `price[i]`, `size[i]` and `venue[i]` form one tuple.
    
    Applications submit and read tuples as native C++ objects described by a
    `ZfVSchema` or as runtime `ZfVTuple` objects. Each field marked `Series`
    maps to a series. A projection selects a subset of fields. Applications
    can also open an individual series to write and read one value at a time.
    
    Zdf stores series values in compressed blocks, indexes block metadata in
    memory and loads block payloads through the Zdb row cache. Readers can
    scan history and continue receiving live values after a caught-up signal.
    
    ## Features
    
    - Dataframe reads and writes for native C++ objects and runtime tuples.
    - Standalone `int128_t`, `ZuDecimal` and `double` series, plus `TimeSeries` for timestamps.
    - Dictionary-compressed symbols and direct text and binary series.
    - Optional per-value LZ4, Snappy or Zstandard compression for standalone
      direct series.
    - One active writer per series for appends and positional inserts.
    - Asynchronous historical reads, forward and reverse repositioning, and live
      tailing without changing reader objects.
    - Offset seeks and lower-bound value searches for monotonically increasing
      series.
    - Byte-aligned signed integer compression with run-length encoding, plus
      optional delta and delta-of-delta transforms.
    - Chimp compression for IEEE-754 `double` values.
    - 4 KiB compressed data blocks containing at most 4096 values.
    - A sparse in-memory block index with interpolation search.
    - Asynchronous block persistence and on-demand block loading through `Zdb`.
    - Cache pinning while blocks are being read or written, using the Zdb cache
      for persisted block payloads.
    - Logical prefix purging for archival/retention workflows.
    - Rolling count, total, mean, population variance, and population standard
      deviation; `StatsTree` adds minimum, maximum, median, rank, and duplicate-
      aware order statistics.
    
    ## Public headers
    
    Most applications need:
    
    ```c++
    #include <zof/ZdfStore.hh>
    ```
    
    `ZdfStore.hh` includes the dataframe, series, compression, schema, and basic
    type APIs. Include `ZdfStats.hh` separately for rolling statistics.
    
    The principal types are:
    
    - `Zdf::Store` owns the eight `Zdb` tables and maps logical shards to
      `ZiMultiplex` threads.
    - `Zdf::DataFrame` holds the ordered series and stored schema for a dataframe.
      Each reader and writer maps the fields of its own schema to those series.
    - `Zdf::Series<Decoder>` and `Zdf::TimeSeries`: independently openable series.
    - `Zdf::StringSeries` exposes symbols as borrowed `ZuCSpan` labels.
    - `Zdf::StrSeries` and `Zdf::ByteSeries` expose direct values as
      `Zdf::CArray` and `Zdf::BArray`.
    - `Zdf::Writer<Decoder>`: one append session for one series.
    - `Zdf::Reader<Decoder>` and `Reader::Ctrl`: asynchronous read stream and its
      callback control interface.
    - `Zdf::Stats` and `Zdf::StatsTree`: rolling statistical accumulators.
    
    ## Dataframe schema
    
    Mark each persisted series field with the `ZuFieldProp::Series` property in its
    `ZfStruct` declaration. A dataframe needs at least one `Series` field.
    Other fields can hold a frame ID or constants.
    
    ```c++
    using namespace ZuFieldProp;
    
    struct Tick {
      uint64_t    seqNo;
      ZuTime    time;
      double    price;
      int64_t    size;
      ZuCSpan    venue;
      ZuCSpan    message;
      ZuBSpan    attachment;
    };
    
    ZfStruct(, Tick,
      (seqNo,    (Ctor<0>, Series, Index, Delta),            UInt64),
      (time,    (Ctor<1>, Series, Index, Delta, Deflt<"2020/01/01"_z>),    Time),
      (price,    (Ctor<2>, Series),                    Float),
      (size,    (Ctor<3>, Series, Delta),                Int64),
      (venue,    (Ctor<4>, Series, Keys<1>),                String),
      (message,    (Ctor<5>, Series),                    String),
      (attachment,    (Ctor<6>, Series),                    Bytes));
    ```
    
    The catalog stores the schema JSON, full version, epoch and logical starting
    offset of every series. Component names come from the namespace, name and
    zero-based position. The same key and shard mapping apply across versions.
    
    ### Field and codec mapping
    
    | Reflected field | Stored/read value | Base decoder | Predictors |
    | --- | --- | --- | --- |
    | `Int8` through `Int128`, `UInt8` through `UInt128` | `int128_t` | `IntDecoder` | plain, `Delta`, `Delta2` |
    | `Decimal` | `ZuDecimal` | `DecimalDecoder` | plain, `Delta`, `Delta2` |
    the DB—including non-Zdf tables—shares the same count and shard-to-thread
    mapping. Shard and thread counts must be powers of two, the thread count must
    not exceed the shard count, and a DB supports at most 64 shards.
    
    ## Store lifecycle
    
    The `Zdb`, `ZiMultiplex`, and `Zdf::Store` objects must outlive every dataframe,
    series, reader, writer, and pending callback. In this example, `dbNode` and
    `cf` point to the Zdb and Zdf configuration nodes. Capture the limits before
    moving the database configuration into Zdb. The
    [example session](example/zdfexample.hh) shows a complete startup and shutdown.
    
    ```c++
    ZmRef<Zdb> db = new Zdb;
    ZuPtr<ZiMultiplex> mx = new ZiMultiplex{mxParams};
    ZuPtr<Zdf::Store> store = new Zdf::Store;
    
    ZdbCf dbCf{dbNode};
    auto limits = Zdf::Store::dbCf(cf, dbCf);
    db->init(ZuMv(dbCf), mx, handler, backingStore);
    store->init(db, limits);
    
    mx->start();
    db->start();
    
    // After handler.upFn reports activation, open the catalog.
    store->open([](bool ok) {
      if (!ok) return;
      // Open dataframes or standalone series here.
    });
    ```
    
    `Store::open()` recovers the next global series ID from `zdf.series`.
    Wait for its callback to report success before opening dataframes or series.
    
    For shutdown, stop dataframe writers and readers, wait for their stop
    callbacks, and release their references before stopping `Zdb`. Then stop the
    database, call `store->final()` to release table references, finalize `Zdb`,
    and stop the multiplexer. Use `Store::close()` to stop admission on database
    deactivation.
    
    ### String dictionary limits
    
    Set these optional positive counts beside `threads` on the node passed to
    `Store::dbCf()`. The store copies the resulting `Zdf::DictLimits` at
    initialization. Each open symbol series has its own budget.
    
    | Setting | Default | What counts |
    | --- | ---: | --- |
    | `dictEntries` | 65,536 | Distinct nonempty labels |
    | `dictBytes` | 4,194,304 | Sum of those labels' byte lengths |
    
    The dictionary grows on demand and stays in memory while the series is
    open. Allow room for hash nodes, span slots and allocator overhead in
    addition to the text. At the defaults, 100 open dictionaries could hold
    400 MiB of text. A smaller limit on restart can prevent an existing series
    or its frame from opening. Raise the indicated setting to cover the stored
    usage and reopen. Zdf never renumbers or drops labels to fit the new limits.
    
    ## Shards and callbacks
    
    Series state is thread-affined. Methods that inspect or mutate an open series
    assert that they are running on its shard. This includes `count()`,
    `blkCount()`, `length()`, `seek()`, `find()`, `locate()`, `write()`, and
    reader/writer stop operations.
    
    Use the dispatch helpers on the most specific object available:
    
    ```c++
    df->run([df] {
      auto count = df->count();
      // dataframe operations are safe here
    });
    
    df->invoke([df] {
      // Runs inline if already on the shard, otherwise invokes on it.
    });
    ```
    
    `Store` has corresponding `run(shard, ...)`, `invoke(shard, ...)`, and
    `invoked(shard)` methods. `DataFrame` and `Series` expose `run(...)`,
    `invoke(...)`, and `invoked()` without a shard argument.
    
    Open, write-acquisition, read, stop, and persistence completion callbacks are
    asynchronous continuations. Keep captured objects alive explicitly, avoid
    blocking a shard callback, and perform dependent work from the completion
    callback rather than assuming it has completed when the initiating method
    returns.
    
    ## Opening a dataframe
    
    Open a dataframe by namespace and name. A reader can specify a minimum
    `ZuSemVer` and use the stored layout. A writer can supply a compiled schema
    or a finished factory.
    
    Wait for the open callback before opening the same key again. Opens for
    different keys can overlap. A compatible reopen shares the active frame
    and uses its original epoch.
    
    `frame->series<S>(i)` returns a `ZmRef<S>`. The untyped
    `frame->series(i)` returns a `DataFrame::SeriesRef`. Both references
    retain the component independently of the dataframe. A component can
    outlive its frame. If reopening the frame would create another instance
    of that same series, release the old component before reopening.
    
    ```cpp
    store->openDF({"market", "ticks"}, ZuSemVer{1, 0, 0},
      ZfSchema<Tick>::instance(), Zdf::OpenMode::CreateIfMissing, {},
      [](ZmRef<Zdf::DataFrame> df) {
        if (!df) return;
        df->read<Tick>(0, 1, [](Zdf::Offset, const Tick &tick) {
          // Use the first tick here.
        }, [](Zdf::ReadResult result) {
          // Check for an error or an empty dataframe.
        });
      });
    ```
    
    A key-only open leaves the catalog unchanged and accepts any stored version
    at or above the requested minimum. A supplied schema must match the database
    major. The same minor accepts a compatible ordered list of series at any
    patch. If a declared component is missing, `FindOnly` fails. A compatible
    schema-supplied `CreateIfMissing` open can create the missing component at
    its stored start. A higher-minor open, including `FindOnly`, may append
    new series once every previously declared component exists. It saves the
    extended definition during open. Existing tuples expose nulls in the new
    series. Versions stay fixed during an application run. Major-version
    migration is outside the catalog contract.
    
    Declare a named frame ID with `Keys<0>` on a non-series `String` field.
    Its value comes from the name in the frame key. Key 0 may also contain
    series fields. A non-series field outside key 0, including a field in a
    secondary key, is a constant. For additional non-series
    constants, pass a tuple from the supplied schema to the `openDF` overload that
    accepts `values` after the epoch. Keep the tuple alive through the open
    callback. When supplied, the ID in that tuple must match the key, and
    reopening with a tuple of constants requires the stored constant values to match.
    `DataFrame::key()` returns the original namespace and name as a
    `const FrameKey &`. Pass it to `openDF()` to reopen the same dataframe.
    Use `idField()` for the ID descriptor and `constants()` for the restored
    typed tuple. The tuple uses the frame's schema and remains valid while
    the dataframe is open.
    The catalog stores the additional values in a `constants` object inside
    the frame JSON. Existing stores can reopen frames created before that object
    was introduced.
    
    Catalog opens and writers check the exact stored representation of each
    series. An older unkeyed `String` declaration backed by a symbol component
    fails to open. Use the earlier reader to export its values, then import
    them under a new name and the desired key masks. A text read projection
    can receive either representation, subject to the usual logical field
    checks.
    
    <a id="writing-rows"></a>
    
    ## Writing tuples
    
    Acquire a writer on the dataframe shard. Use `write<Tick>()` for a native
    object or `write()` for a `ZfVTuple` using the dataframe's schema. The
    writer checks the complete ordered series list once at acquisition.
    
    ```cpp
    Tick tick{100, ZuTime{"2026/12/16"}, 101.5, 20, "XNAS", "New order", {}};
    df->write<Tick>(
      [tick](Zdf::FrameWriter<Tick> writer) {
        if (writer.write(tick)) writer.stop([] { /* Writes have settled. */ });
      },
      [](ZeException error) { ZiLogEvent(ZuMv(error)); });
    ```
    
    A busy series makes acquisition return false. An accepted request completes
    through its ready or error callback. The writer appends to each series in
    order. An error can leave an earlier series advanced. Followers
    receive only completed tuples. Repair a short series with its direct writer,
    stop that writer, and acquire a new dataframe writer once all logical ends agree.
    
    Zdf stages symbol labels and direct text and binary values before
    advancing any series. It checks dictionary budgets, direct value
    lengths, integer conversions and timestamp offsets. A validation error
    identifies the field and logical offset. Once the writer has stopped, a
    new writer can retry at that offset.
    
    Use `FrameWriter::insertAt(rank, tuple, done)` to insert a complete tuple at a
    logical offset on the frame shard. The rank can range from the retained
    first tuple through the current end. Before editing, the writer checks the
    tuple and its neighbors in each ordered series. Equal keys are allowed. The
    series use the same frame rank even when their physical block boundaries
    or starts differ. A series added later keeps its implicit null prefix.
    When an insertion supplies a value inside that prefix, the series starts
    at the insertion rank and reads nulls up to the shifted old start. An ordered
    or time series rejects a present value in its implicit prefix.
    
    Inserting before the current end requires exclusive access during an
    offline load. Stop followers and finish reads on the dataframe and its
    series before starting. Zdf relies on the caller to keep readers away
    until insertion completes. At the current end, the writer checks key
    order and appends the tuple with the usual live notifications.
    
    The `LocateResult` callback can run inline, including on a successful
    append. Its `Offset` alternative gives the next rank after the inserted
    tuple. The event alternative reports validation or save failure. A rejected
    block save closes the open frame and its series and signals Zdb's
    application failure handler. Wait for the writer's stop callback to drain
    local saves.
    
    <a id="reading-and-aligning-columns"></a>
    
    ## Reading tuples and series
    
    For a bulk read of the tick dataframe, request `seqNo` and `size` as integers,
    `price` as a double, `time` as decimal seconds relative to the epoch and
    `venue` and `message` as text spans, and `attachment` as a byte span.
    
    | Series | Read buffer | Projected tuple field | Index key |
    | --- | --- | --- | --- |
    | Integer | `ZuSpan<int128_t>` | Declared integer width and sign | `int128_t` |
    | Decimal or time | `ZuSpan<ZuDecimal>` | `ZuDecimal` or `ZuTime` | `ZuDecimal` |
    | Floating point | `ZuSpan<double>` | `double` | `double` |
    | Symbol or direct text | `ZuSpan<ZuCSpan>` | `String` | Unsupported |
    | Direct binary | `ZuSpan<ZuBSpan>` | `Bytes` | Unsupported |
    
    Pass an ordered selection to dataframe `read`. Each `ReadSeries` pairs a
    series index with a `SeriesBuffer` holding a typed span. Search keys use
    `SeriesValue`. Mismatched buffers and null or mistyped search keys are
    rejected. `readBy` looks up an ordered index and `readTime` uses
    the primary timestamp. The finite completion returns either a `ReadRange`
    or a `ZeException`. Keep the buffers alive through completion.
    
    For example, read one projected tuple starting at the first sequence at
    or above 100. Here `sequence`, `price`, `size` and `venue` are caller-owned
    arrays with one element each, kept alive through `done`.
    
    ```cpp
    const Zdf::ReadSeries selection[]{
      {df->seriesIndex("seqNo"), ZuSpan<int128_t>{sequence}},
      {df->seriesIndex("price"), ZuSpan<double>{price}},
      {df->seriesIndex("size"), ZuSpan<int128_t>{size}},
      {df->seriesIndex("venue"), ZuSpan<ZuCSpan>{venue}}
    };
    df->readBy(df->seriesIndex("seqNo"), int128_t{100}, selection, ZuMv(done));
    ```
    
    ### Following batches
    
    Pass a `ReadSeries` selection to `follow`, `followBy` or `followTime` to
    receive aligned batches. Zdf copies the selection descriptors. Keep the
    ```
    
    Empty tree extrema/ranks return `NaN`. For an even count, `median()` returns
    the upper middle element rather than the average of the two middle elements.
    Use `StatsTree<StatsTreeHeapID<"App.Window">>` to customize the Z heap ID.
    
    ## Current constraints
    
    - Appending a tuple updates the series independently. An append can fail partway through.
    - A dataframe must contain at least one reflected `Series` field.
    - Writers support append and insertion. There is no point update, truncation
      or dataframe deletion API.
    - One writer is allowed per series; readers may be historical or live.
    - Value search requires monotonic non-decreasing data and is not validated.
    - Register all eight tables on every host. Rebuild consumers for the new
      initialization API and series unions.
    - Purge is logical and coarse-grained, not physical database reclamation.
    - Compatible schema changes take effect on open between runs.
    - Stop readers and writers and drain outstanding work before `Store::final()`.
    
    ## Source map
    
    - `src/Zdf.hh` and `src/Zdf.cc` define dataframe operations and field mappings.
    - `src/ZdfRead.hh` and `src/ZdfRead.cc` handle bulk reads and followers.
    - `src/ZdfSeries.hh`: block index, series, asynchronous reader/writer state
      machines, live delivery, and purge.
    - `src/ZdfString.hh` and `src/ZdfString.cc` implement symbol series and dictionaries.
    - `src/ZdfBytes.hh` implements the shared framing for direct text and binary.
    - `src/ZdfCompress.hh`: integer/RLE/delta and floating-point codecs.
    - `src/ZdfBlk.hh`: compact in-memory block header and payload access.
    - `src/ZdfSchema.hh`: persisted `Zdb` table records.
    - `src/ZdfStore.hh` / `src/ZdfStore.cc`: table injection, lifecycle, shard
      dispatch, and series/dataframe open.
    # The names are the module suffixes, used in both selectors and installed targets.
    set(Z_COMPONENT_NAMES u m t e f i v fb pb grpc dbus db db_mem db_sl db_sl_inspect db_pq df df_pq arrow
      tc tc_app tc_tools um um_cli um_daemon
      tcp tls quic http ws rest jrpc mcp fix_fmt fix rl gtk dash
      pkt pkt_afp pkt_xdp pkt_dpdk pkt_sf pkt_mlx utcp
      comp comp_snappy comp_lz4 comp_zstd)
    set(Z_BUNDLE_NAMES foundation networking packet sqlite postgres telemetry identity all)
    set(Z_BUNDLE_foundation u m t e f i v)
    set(Z_BUNDLE_networking tcp tls quic http ws rest jrpc mcp grpc pb fb fix)
    set(Z_BUNDLE_packet pkt pkt_afp pkt_xdp utcp)
    set(Z_BUNDLE_sqlite db_sl db_sl_inspect)
    set(Z_BUNDLE_postgres db_pq)
    set(Z_BUNDLE_telemetry tc_app tc_tools)
    set(Z_BUNDLE_identity um_cli um_daemon)
    set(Z_LINUX_COMPONENTS dbus pkt pkt_afp pkt_xdp pkt_dpdk pkt_sf pkt_mlx utcp)
    set(Z_BUNDLE_all ${Z_COMPONENT_NAMES})
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
      list(REMOVE_ITEM Z_BUNDLE_all ${Z_LINUX_COMPONENTS})
    endif()
    
    set(Z_PUBLIC_u "")
    set(Z_PUBLIC_m u)
    set(Z_PUBLIC_t m)
    set(Z_PUBLIC_e t)
    set(Z_PUBLIC_f e)
    set(Z_PUBLIC_i f)
    set(Z_PUBLIC_v i)
    set(Z_PUBLIC_fb i)
    set(Z_PUBLIC_pb i)
    set(Z_PUBLIC_grpc pb http)
    set(Z_PUBLIC_dbus i)
    set(Z_PUBLIC_db fb v)
    set(Z_SOURCE_db_mem zdb/src)
    set(Z_BINARY_db_mem zdb/mem)
    set(Z_PUBLIC_db_mem db)
    set(Z_ROLE_DEPENDENCIES_unit_db db_mem)
    set(Z_ROLE_DEPENDENCIES_integration_db db_mem)
    set(Z_ROLE_DEPENDENCIES_examples_db db_mem)
    set(Z_PUBLIC_db_sl db)
    set(Z_SOURCE_db_sl_inspect zdb_sl/src)
    set(Z_BINARY_db_sl_inspect zdb_sl/inspect)
    set(Z_PRIVATE_db_sl_inspect m)
    set(Z_ROLE_DEPENDENCIES_integration_db_sl db_mem db_sl_inspect)
    set(Z_PUBLIC_db_pq db)
    set(Z_ROLE_DEPENDENCIES_integration_db_pq db_mem)
    set(Z_PUBLIC_df db)
    set(Z_PRIVATE_df comp)
    set(Z_ROLE_DEPENDENCIES_unit_df db_mem comp_snappy comp_lz4 comp_zstd)
    set(Z_ROLE_DEPENDENCIES_integration_df db_sl comp_snappy comp_lz4 comp_zstd)
    set(Z_ROLE_DEPENDENCIES_examples_df db_mem)
    set(Z_PUBLIC_arrow i)
    set(Z_PRIVATE_arrow fb comp)
    set(Z_ROLE_DEPENDENCIES_integration_arrow comp_lz4 comp_zstd)
    set(Z_ROLE_DEPENDENCIES_interop_arrow comp_lz4 comp_zstd)
    set(Z_PUBLIC_df_pq df)
    set(Z_PRIVATE_df_pq comp)
    set(Z_RUNTIME_df_pq comp_snappy comp_lz4 comp_zstd)
    set(Z_ROLE_DEPENDENCIES_unit_df_pq db_mem)
    set(Z_ROLE_DEPENDENCIES_integration_df_pq db_sl)
    set(Z_ROLE_DEPENDENCIES_interop_df_pq db_sl)
    set(Z_EXPLICIT_ROLE_interop df_pq comp arrow)
    set(Z_EXPLICIT_ROLE_benchmark comp)
    set(Z_PUBLIC_tc db)
    set(Z_PUBLIC_tc_app tc)
    set(Z_SOURCE_tc_app ztc/src)
    set(Z_BINARY_tc_app ztc/app)
    set(Z_PRIVATE_tc_tools tc um rest ws db_mem)
    set(Z_SOURCE_tc_tools ztc/src)
    set(Z_BINARY_tc_tools ztc/tools)
    set(Z_ROLE_DEPENDENCIES_unit_tc tc_app um rest ws db_mem)
    set(Z_ROLE_DEPENDENCIES_integration_tc tc_app tc_tools um_cli um_daemon db_sl)
    set(Z_ROLE_DEPENDENCIES_examples_tc rest ws)
    set(Z_PUBLIC_um http)
    set(Z_PRIVATE_um_cli um rest v)
    set(Z_SOURCE_um_cli zum/src)
    set(Z_BINARY_um_cli zum/cli)
    set(Z_PRIVATE_um_daemon um rest tc_app)
    set(Z_SOURCE_um_daemon zum/src)
    set(Z_BINARY_um_daemon zum/daemon)
    set(Z_ROLE_DEPENDENCIES_unit_um rest db_mem)
    set(Z_ROLE_DEPENDENCIES_integration_um um_cli um_daemon db_sl)
    set(Z_ROLE_DEPENDENCIES_examples_um rest)
    set(Z_PUBLIC_tcp i)
    set(Z_PUBLIC_tls i)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    README.md
    interop
    itest
    src
    test
    arc/zdf/000_test_backends
    arc/zdf/001_overhaul
    arc/zdf/002_compat
    arc/zdf/003_csv_import
    arc/zdf/004_runtime
    arc/zdf/005_int
    arc/zdf/006_parquet
    arc/zdf/007_zdb_boundary_audit
    arc/zdf/008_dec10_performance
    arc/zdf/009_cudf
    arc/zdf/010_snappy
    arc/zdf/011_strings
    arc/zdf/012_csnappy
    arc/zdf/013_zcomp
    arc/zdf/014_bytes
    arc/zdf/015_projected_tuples
    arc/zdf/016_terminology
    arc/zdf/017_api_review
    arc/zdf/018_parquet_zcomp
    arc/zdf/index.md
    arc/zdf/017_api_review/index.md:1:# 017 · Zdf public API review, December 10–16
    arc/zdf/017_api_review/index.md:13:## Naming follow-up
    arc/zdf/017_api_review/index.md:28:## Direct dataframe operations
    arc/zdf/017_api_review/index.md:38:## Offline insertion
    arc/zdf/017_api_review/index.md:52:## Public API cleanup
    arc/zdf/017_api_review/index.md:70:## Standalone insertion
    arc/zdf/017_api_review/index.md:81:## Bulk reads and subscriptions
    arc/zdf/017_api_review/index.md:83:Keep the public [bulk reads](../../../zdf_db/src/ZdfDBTable.hh#L117) alongside
    arc/zdf/017_api_review/index.md:84:tuple reads. Arrow interchange and [cuDF transfers](../009_cudf/analysis.md)
    arc/zdf/017_api_review/index.md:88:The [bulk subscription overloads](../../../zdf_db/src/ZdfDBTable.hh#L132) of
    arc/zdf/017_api_review/index.md:99:  use the same bulk path.
    arc/zdf/017_api_review/index.md:112:## Contracts worth revisiting
    arc/zdf/017_api_review/index.md:124:## Deliberate additions
    arc/zdf/017_api_review/index.md:136:received syntax-only checks before the bulk subscription work.
    arc/zdf/009_cudf/index.md:1:# 009 · cuDF and Zdf
    DFWriter          359 zdf/src/Zdf.cc   DFWriter::DFWriter(
    DFWriter          411 zdf/src/Zdf.hh   class ZdfAPI DFWriter : public ZmHeap<DFWriter>, public ZmObject {
    DFWriter           89 zdf/test/ZdfTest.cc using DFWriter = Zdf::FrameWriter<Frame>;
    # Z format adapter conventions
    
    Z format adapters bind an existing C++ type to a wire or text format through
    `ZfStruct`. The application supplies the storage and accessors. The facet
    selects fields, the adapter interprets their representation, and the caller
    owns the input and output according to the particular API. JSON is a useful
    reference for typed dispatch. CSV rows, ASN.1 elements, and owned configuration
    trees illustrate where the same field contract calls for different I/O.
    [Zf module guide](../zf/README.md)
    
    ## Latency and wire representation
    
    Classify an adapter along two independent dimensions. Its workload determines
    the cost it can afford per message. Its wire representation determines how it
    finds fields and decodes values.
    
    | Workload | Examples | Design priority |
    | --- | --- | --- |
    | Latency-sensitive | JSON, URI, FIX, XML, FlatBuffers | Prioritize speed, efficiency, and resilience. Minimize copies, heap allocations, and repeated scans. Check the boundaries and structure needed to decode the requested fields safely and correctly. Accept harmless variation and skip unnecessary conformance checks. |
    | Latency-insensitive | YAML and TOML configuration | Prioritize flexibility in parsing and accessing configuration. The parser can allocate an owned intermediate representation such as `ZfTree` to support nested lookup, typed conversion, and useful diagnostics. |
    
    JSON, URI, XML, YAML, TOML, and FIX TagValue all parse text. JSON shows
    how an intermediate representation serves a latency-sensitive reader:
    the scan result owns its structural nodes, strings and number spellings
    borrow input spans, and the typed handler builds a field lookup. XML follows
    this pattern. YAML can copy keys and scalars into an owned configuration
    tree. Binary formats include CBOR, ASN.1
    binary encodings, FlatBuffers, and Protobuf. Their readers use the format's
    tags, lengths, offsets, or schema to locate values. FlatBuffers is an example
    of a latency-sensitive binary format. The same [borrowing rules](#borrowed-and-owning-fields)
    apply across both dimensions. [Zf module guide](../zf/README.md) · [Engineering priorities](guidelines.md)
    
    CSV and CLI have specialized interfaces. CSV processes bounded records,
    binds columns from a header, and exposes each row during a callback. CLI
    processes an argument vector or command text, binds options and positional
    arguments, and reports errors in terms of the offending argument. Use their
    field metadata and typed loading as precedents when relevant. Their input
    ## Field presence, null, and defaults
    
    For each field selected by the operation, establish whether its mapped
    location occurs in the input. The field type and its properties govern
    conversion of a supplied value. The format determines which states have
    distinct wire representations. [Standard object contract](../zf/README.md#standard-construction-load-and-update-contract)
    
    | Input state | What the reader knows |
    | --- | --- |
    | Absent (missing) | Lookup found no mapped field. Apply the operation's missing-field policy. |
    | Present with explicit null | The field occurred and the wire value denotes null. Apply the field type's null conversion. A scalar may receive its Z null sentinel and a pointer may receive a null pointer. |
    | Present with a value | Decode the supplied value, including an empty string, zero-length bytes, an empty collection, zero, or false wherever the format represents it. Use the matched location to establish presence even when the decoded value has zero length. |
    
    JSON and the shared tree object loader illustrate the presence rules used
    by XML. A missing constructor argument receives the field fallback, such
    as `Field::deflt()` for a scalar or an empty sequence for a vector.
    For remaining writable fields during construction, and for full load,
    assign a field if present, marked `Reset`, or explicitly defaulted.
    Otherwise retain its initializer or existing value. On partial update,
    assign an eligible field if present or marked `Reset`. An explicit
    default alone leaves a missing update field untouched. For example, with
    a mutable scalar initially set to 7 and no `Reset`, omission preserves 7
    on update and a supplied null applies the scalar's null conversion.
    [JSON object handler](../zf/src/ZfJSON.hh) · [Shared tree object loader](../zf/src/ZfTreeLoad.hh)
    
    Each adapter applies its own missing-input and validation policy within
    the shared field filters. For example, ASN.1 full load assigns the field
    fallback for a missing slot. Where required-field checks apply, presence
    satisfies the occurrence check and the supplied value still goes through
    typed conversion. [ASN.1 object handler](../zf/src/ZfASN1.hh) · [Tree loader required-field check](../zf/src/ZfTreeLoad.hh)
    
    On save, apply the operation's field filter and the format's type-specific
    omission rules before encoding the value. For example, JSON's `Opt`
    can omit a null numeric member. A retained member can carry an explicit
    null where its formatter and wire location support it. Round-tripping
    ## Borrowed and owning fields
    
    All Z format adapters use the same load and save lifetime contract.
    The destination member's C++ type determines ownership on load. A span
    loaded from a buffer refers to the bytes in that buffer. Keep the buffer
    alive and its storage valid for every use of the span. Reusing the buffer
    can change the value seen through the span. Loading the same field into
    an owning string such as `ZtString<>` copies the characters into the
    string's own storage. The string remains valid after the input is reused
    or released. The same rule applies to byte spans and owning byte arrays.
    [JSON value loading](../zf/src/ZfJSON.hh)
    
    For a load from a parse tree, identify the storage holding the field's
    characters. JSON text can reside in the original input. Cf, YAML, and TOML
    can load from characters owned by the tree. A span borrows that backing
    storage in either case. An owning string is independent of both tree and
    input once loaded. [Shared tree value loading](../zf/src/ZfTreeLoad.hh)
    
    During synchronous save, the source object and the backing bytes of any
    span members must remain valid while the adapter reads them. Once save
    returns, the serialized bytes written to an owning output buffer have that
    buffer's lifetime. The caller can reuse or release the source.
    
    ✓ • 0ms

## Activity

    $ nl -ba zdf/README.md | sed -n '102,172p;455,508p;547,612p'; sed -n '81,125p' arc/zdf/017_api_review/index.md; cat arc/zdf/009_cudf/index.md; sed -n '1,155p' zdf_pq/README.md; cat arc/zarrow/000_init/conversions.md | head -117; cat zdf/src/ZdfRead.hh | head -240; ls zdf_pq/{,docs/}GUIDELINES.md; rg -n 'Zdf|[Aa]dapter|[Bb]ulk' arc/zarrow/000_init/{plan,design_draft}.md | head -77; rg -n '^#|[Aa]rrow' arc/zdf_cuda/*/index.md | head -50
       102    ### Field and codec mapping
       103
       104    | Reflected field | Stored/read value | Base decoder | Predictors |
       105    | --- | --- | --- | --- |
       106    | `Int8` through `Int128`, `UInt8` through `UInt128` | `int128_t` | `IntDecoder` | plain, `Delta`, `Delta2` |
       107    | `Decimal` | `ZuDecimal` | `DecimalDecoder` | plain, `Delta`, `Delta2` |
       108    | `Float` | `double` | `FloatDecoder` (Chimp) | built in |
       109    | `Time` | decimal seconds in bulk reads, `ZuTime` in object callbacks | `DecimalDecoder` | delta |
       110    | `String` in any key | dictionary code on disk, `ZuCSpan` on read | `IntDecoder` | plain |
       111    | `String` outside all keys | direct text, `ZuCSpan` on read | direct | plain |
       112    | `Bytes` | direct binary, `ZuBSpan` on read | direct | plain |
       113
       114    `Delta` compresses the first derivative and `Delta2` the second derivative.
       115    Specify at most one. `Index` marks a field for ordered lookup. Append values
       116    in nondecreasing order for value searches.
       117
       118    Integer series store signed `int128_t` values. The schema preserves each
       119    field's width and signedness. Writers map the field's null sentinel to
       120    the series null before widening. Non-null `UInt128` values
       121    must fall between 0 and 2¹²⁷−1. The all-ones `UInt128` sentinel (2¹²⁸−1)
       122    maps to the signed series null. Other values above the signed maximum
       123    fail before any series advances. The error identifies the field and logical
       124    offset. On read, a stored null maps to the destination's
       125    null sentinel. A value outside the destination's usable range causes a
       126    projection error before the reader delivers the tuple.
       127
       128    Decimal series store 38 digits with an implicit scale of 18. `NDP` controls
       129    presentation. Bulk reads preserve the full precision.
       130
       131    Both byte-aligned codecs accept signed `int128_t` values. Select the pair
       132    that matches the input distribution. Each prefix selects one of seven
       133    payload lengths.
       134
       135    | Encoder and decoder | Magnitude widths in bits | Bytes after the prefix |
       136    | --- | --- | --- |
       137    | `IntEncoder`, `IntDecoder` | 5, 12, 19, 34, 57, 88, 128 | 0, 1, 2, 4, 7, 11, 16 |
       138    | `DecimalEncoder`, `DecimalDecoder` | 5, 36, 51, 58, 65, 88, 128 | 0, 4, 6, 7, 8, 11, 16 |
       139
       140    Use the integer pair for raw integers concentrated near zero. The decimal
       141    pair takes an already scaled mantissa such as `ZuDecimal::value` and favors
       142    values between 0.01 and 10⁶ before scaling. Integer series use the raw integer
       143    pair. Decimal series and timestamps use the decimal pair.
       144    `DeltaDecoder<Base>` inherits the histogram of its base. Its default base
       145    is `IntDecoder`. Each decoder exposes its matching encoder as `Decoder::Encoder`.
       146
       147    Time series store epoch-relative nanoseconds as scale-18 decimal seconds.
       148    The mantissa is the nanosecond offset multiplied by 10⁹.
       149    `TimeSeries::time(ZuDecimal)` recovers the exact nanosecond offset and
       150    returns the corresponding `ZuTime`.
       151
       152    Supply UTF-8 without a byte order mark (BOM). The caller is responsible
       153    for encoding. Zdf neither validates UTF-8 nor handles a BOM. Nonempty
       154    labels compare byte for byte, including case and embedded zero bytes.
       155    Use an explicit length for input containing zeros. Every zero-length
       156    input occupies one logical offset and reads back as null. Null symbols
       157    consume no dictionary entry. Direct text and binary values accept up to
       158    4,093 bytes each. A one-byte payload containing zero is present.
       159
       160    Symbol, direct text and binary series reject `Index`, `Delta` and
       161    `Delta2`. Codes follow first use. Select tuples by a numeric or time
       162    index. Boolean, `CString`, `DateTime`, UDT and vector fields remain
       163    outside the supported series type set. The
       164    [Parquet adapter](../zdf_pq/README.md) excludes all three varying
       165    text and binary representations.
       166
       167    ## Storage and caching
       168
       169    Call `Zdf::Store::dbCf()` before `Zdb::init()` so that the following tables are
       170    present in the database configuration:
       171
       172    - `zdf.frame` stores the schema catalog keyed by namespace and name.
       455    ### Following batches
       456
       457    Pass a `ReadSeries` selection to `follow`, `followBy` or `followTime` to
       458    receive aligned batches. Zdf copies the selection descriptors. Keep the
       459    destination arrays alive and reserved for this subscription through stop
       460    completion. Every span must be nonempty. The shortest span determines
       461    the maximum batch size.
       462
       463    ```cpp
       464    // The subscriber owns prices and sizes for the lifetime of the subscription.
       465    const Zdf::ReadSeries buffers[]{
       466      {df->seriesIndex("price"), ZuSpan<double>{prices}},
       467      {df->seriesIndex("size"), ZuSpan<int128_t>{sizes}}
       468    };
       469    auto reader = df->follow(0, buffers,
       470      [this](Zdf::FollowCtrl &ctrl, Zdf::ReadRange range) {
       471        consume(range.next - range.filled, prices, sizes, range.filled);
       472      });
       473    ```
       474
       475    Each callback receives the first `filled` slots of every array at logical
       476    offsets `[next - filled, next)`. Replay decodes into these arrays directly.
       477    The last replay batch can be short. Zdf signals caught-up once and then
       478    delivers any appends that arrived during replay. Live appends fill the
       479    same arrays. A full batch can run inline. Zdf posts a flush on the
       480    dataframe shard for a partial batch so an idle feed still delivers it.
       481
       482    Zdf can reuse the arrays as soon as the callback returns. For an
       483    asynchronous transfer, pause in the callback and resume on the shard
       484    when the transfer finishes, or transfer from a separate owned buffer.
       485    Copy borrowed text and binary payloads during the callback even when pausing. Seeking or
       486    stopping discards any undelivered partial batch. The offset returned by
       487    `stop()` is the next undelivered position.
       488
       489    ### Following tuples
       490
       491    Use `follow` with an ordered selection of distinct series indexes. Its
       492    `Zdf::TupleFn` receives the control, tuple offset and a `const ZfVTuple &` valid
       493    during the callback. Its schema lists only the selected fields, in selection
       494    order, with their declared names and types. Use the tuple's own schema
       495    for field access. For example, if the first selected field is a `UInt64`,
       496    read it with `tuple.schema->fields[0]->get.get<ZfFieldTC::UInt64>(&tuple, 0)`.
       497    The [projection example](example/zdfprojection.cc) reads two fields this way.
       498    Use `followBy` or `followTime` to start from an indexed value.
       499
       500    Use `seriesList()` to inspect the ordered `DataFrame::SeriesInfo` descriptors.
       501    Use `series(index)` to obtain a series handle.
       502
       503    Use `read<Tick>(first, count, tuple, done)` for native objects. Omit the
       504    type argument to receive `const ZfVTuple &` using the dataframe's schema.
       505    Each reader resolves fields by ID once. A smaller destination schema can
       506    select a subset in its own order. The same rules apply to `readBy()`,
       507    `readTime()` and the corresponding followers. Individual series callbacks
       508    receive scalar values.
       547
       548    Each time series records nanoseconds from the dataframe epoch. Declare
       549    the primary timestamp with both `Series` and `Index`. A caller supplying
       550    an epoch can pass Unix zero explicitly. The default is the earliest
       551    effective time-field default, or `Zdf::DefltEpoch()` when unspecified.
       552    On open every stored time series must agree with the catalog epoch.
       553
       554    An application can keep its native type unchanged by declaring the time
       555    series in the catalog schema and supplying its index and a timestamp
       556    provider to the writer. The provider runs once per attempted append.
       557
       558    ```cpp
       559    auto event = df->seriesIndex("event");
       560    df->write<Quote>(event,
       561      [](const Quote &) { return Zm::now(); },
       562      [quote](Zdf::FrameWriter<Quote> writer) {
       563        writer.write(quote);
       564        writer.stop();
       565      },
       566      [](ZeException error) { ZiLogEvent(ZuMv(error)); });
       567    ```
       568
       569    Use `df->read<Quote>(event, first, count, tuple, done)` to receive
       570    `(offset, eventTime, const Quote &)`.
       571    Readers using the full stored schema receive the timestamp as a tuple field.
       572
       573    ## Standalone series
       574
       575    Applications can open series directly by decoder and name. A name
       576    identifies one series on its owning shard across all value types. Use
       577    that shard consistently and wait for creation to complete before reopening.
       578    A conflicting value type or predictor returns an empty handle even with
       579    creation enabled. The `@df/` prefix is reserved for dataframe components.
       580    Use only one writer for a given series across handles.
       581
       582    ```c++
       583    using PlainSeries = Zdf::Series<Zdf::IntDecoder>;
       584    using Delta = Zdf::DeltaDecoder<Zdf::IntDecoder>;
       585    using DeltaSeries = Zdf::Series<Delta>;
       586    using Delta2Series = Zdf::Series<Zdf::DeltaDecoder<Delta>>;
       587    using DecimalSeries = Zdf::Series<Zdf::DecimalDecoder>;
       588    using FloatSeries = Zdf::Series<Zdf::FloatDecoder>;
       589
       590    store->openSeries<Delta, true>(
       591      shard, "orders/seqNo",
       592      [](ZmRef<DeltaSeries> series) {
       593        if (!series) return;
       594        series->write(
       595          [](ZmRef<DeltaSeries::Writer> writer) {
       596            writer->write(100);
       597            writer->write(101);
       598            writer->stop([] {
       599              // Active block has been saved.
       600            });
       601          },
       602          [](ZeException error) {
       603            ZiLogEvent(ZuMv(error));
       604          });
       605      });
       606    ```
       607
       608    Use `seek(offset, ...)` to start a reader at an offset and `find(value, ...)`
       609    to start one at the first value greater than or equal to the target.
       610    For just the offset, use `locate(value, done)` or
       611    `locate(first, value, done)` on a nondecreasing numeric series. The
       612    callback receives a `LocateResult` containing the first matching offset,
    ## Bulk reads and subscriptions
    
    Keep the public [bulk reads](../../../zdf_db/src/ZdfDBTable.hh#L117) alongside
    tuple reads. Arrow interchange and [cuDF transfers](../009_cudf/analysis.md)
    can supply destination buffers for selected series. [Zdf](../../../zdf_db/src/ZdfDBRead.cc#L164)
    aligns their logical ranges and fills implicit null prefixes.
    
    The [bulk subscription overloads](../../../zdf_db/src/ZdfDBTable.hh#L132) of
    `follow`, `followBy` and `followTime` use the same `ReadSeries` spans as
    finite reads. One subscription covers replay and live delivery. The
    shortest destination span determines capacity.
    
    - [Replay](../../../zdf_db/src/ZdfDBRead.cc#L450) loads directly into the
      subscriber's buffers. [Delivery](../../../zdf_db/src/ZdfDBRead.cc#L482)
      advances by the whole batch and reports a `ReadRange`. It skips tuple
      construction, field setters and per-tuple callbacks.
    - At the captured replay end, the follower delivers the final batch and
      signals caught-up. Appends during replay and any backlog after a pause
      use the same bulk path.
    - [Consecutive live writes](../../../zdf_db/src/ZdfDBRead.cc#L506) fill the
      destination spans directly. A full batch dispatches inline. A partial
      batch schedules a flush on the shard. The subscriber copies borrowed
      payloads during delivery and can pause to protect its own buffers
      through an asynchronous transfer.
    
    [ZdfFloatTest](../../../zdf_db/test/ZdfFloatTest.cc#L190) covers indexed
    replay, pause, append, resume, the live handoff, nested writes and stopping
    before a pending flush. [ZdfTest](../../../zdf_db/test/ZdfTest.cc#L747) covers
    timestamp replay with a later-added symbol series. Both passed in isolated
    Clang test executables using the in-memory backend.
    
    ## Contracts worth revisiting
    
    **Borrowed dictionary text.** The December 16 implementation stores stable
    dictionary text for the life of the series. Some callers rely on that
    implementation detail beyond callback return. Examples include
    [the installed consumer](../../../packaging/tests/storage/df_db.cc#L46),
    [the retention test](../../../zdf_db/test/ZdfColumnTest.cc#L1224),
    [the subscription test](../../../zdf_db/test/ZdfTest.cc#L709) and
    [the persistence test](../../../zdf_db/itest/zdfpersistencetest.cc#L1149).
    Compare inside the callback or copy the text before returning. Test
    storage identity within one callback when pointer identity matters.
    
    ## Deliberate additions
    
    # 009 · cuDF and Zdf
    
    The [cuDF analysis](analysis.md) maps bounded [series reads](../../../zdf_db/src/ZdfDBColumn.hh#L577)
    to GPU columns and [dataframe projections](../../../zdf_db/src/ZdfDBRead.cc#L168)
    to tables. Direct transfers would decode Zdf storage without a Parquet
    file. [Phase 010](../010_snappy/index.md) covers the separate problem of
    reading and writing Snappy-compressed Parquet files.
    # Zdf Parquet
    
    `ZdfPq` loads Parquet observations into a [Zdf store](../zdf/README.md)
    and exports a dataframe by key. The adapter uses [Zcomp](../zcomp/README.md)
    for Snappy, LZ4_RAW and Zstandard pages. The build selects all three
    plugins with `df_pq`. Pass the plugin directory as `libdir` when
    initializing the `Zdf::Store`. Compressed imports and exports use that
    directory. Uncompressed imports and exports can use an empty `libdir`.
    Only the interoperability tests need Apache Parquet C++.
    
    ## Load and save
    
    Include `<zof/ZdfPq.hh>` and pass a native `Zi::Path` to `ZdfPq::load`
    or `ZdfPq::save`. Keep the store open until the completion callback.
    Callbacks, including conversion diagnostics, may run on a frame shard.
    After a writer is acquired, the loader reads and decodes pages on the
    current frame shard.
    
    For load, set the namespace, application schema version, ID field and
    event-time field in `LoadOptions`. List any additional per-frame fields
    in `constants`. The footer supplies the source field types and physical
    encodings. Column names resolve the application roles. The ID field
    selects a frame within the namespace, and the event time selects its
    position. The loader holds one writer and drains it before switching
    frame keys. Late observations are inserted in event-time order. Equal
    timestamps retain the full multiplicity of their rows.
    
    New frames default to 2020-01-01 00:00:00 UTC. Set `LoadOptions::epoch`
    to override that default. Existing frames use their stored epochs.
    Event times may equal the frame epoch. Every event time must be present,
    with a nanosecond offset between zero and `INT64_MAX`.
    
    `LoadReport` gives the number of rows submitted, the number whose saves
    completed locally, and the number of decimal conversion errors. A fatal
    issue carries a structured event and includes the source row group, row,
    field and frame key whenever available. The loader stops at the first
    fatal issue and drains outstanding work before invoking completion.
    Zdb owns backing-store durability.
    
    Save opens the specified frame key and uses its persisted Zdf schema,
    ID, constants, epoch and series. The frame can be created directly in Zdf
    or reopened in a process separate from the load. A successful completion
    returns the number of rows in the finalized output file.
    Frames without a declared ID field export the remaining native fields.
    
    Rebuild callers for the new `save` signature. A four-argument call now
    writes Snappy. Pass `Compression::Raw` for uncompressed output. Choose
    one of these calls for each export.
    
    ```cpp
    ZdfPq::save(path, store, key, done); // Snappy
    ZdfPq::save(path, store, key, done, ZdfPq::Compression::Raw);
    ZdfPq::save(path, store, key, done, ZdfPq::Compression::Zstd);
    ZdfPq::save(path, store, key, done, ZdfPq::Compression::Snappy);
    ZdfPq::save(path, store, key, done, ZdfPq::Compression::Lz4);
    ```
    
    The chosen codec applies to every column chunk, even when compression
    increases the size of a page. An invalid selection posts one error to the
    frame shard before opening the frame or creating a file. On failure,
    `SaveResult` carries a `ZeException` and any previous destination stays
    intact. The writer replaces it only after syncing and closing the new file.
    
    ## Supported Parquet profile
    
    Load supports flat required and optional columns, multiple row groups,
    PLAIN values, RLE definition levels and RLE_DICTIONARY IDs. Each column
    chunk can use Raw (uncompressed), Snappy, LZ4_RAW or Zstandard for its V1 data
    pages and string dictionary. The codec and dictionary can change between
    row groups. The reader accepts INT32 and INT64 integers, decimals
    on integer or fixed-array carriers, FLOAT and DOUBLE, and UTF-8 ID and
    constant fields. The event-time binding accepts raw signed INT64 Unix
    nanoseconds and the UTC nanosecond timestamp annotation. Nested and repeated
    fields, varying strings, and other page profiles are outside this profile.
    The reader permits up to 4096 fields and a 64 MiB footer. Both the stored
    and expanded page body must fit within 64 MiB. The reader retains at most
    256 MiB of expanded pages, dictionary bytes and entry spans per row group.
    
    Present decimals convert to Zdf's scale 18. A decimal that exceeds the
    Zdf range or loses fractional precision becomes null and is counted in
    `conversionErrors`. A source null produces a Zdf null. FLOAT promotes
    to DOUBLE and follows Zdf's NaN null convention.
    
    Save emits one PLAIN V1 data page per column per row group. A group holds
    up to 1,024 rows. The writer reduces the row count for wide rows using a
    4 MiB estimate. Every stored and expanded page body must fit within 64 MiB,
    including the definition levels and their length for optional columns.
    The compact page header is outside the compressed body.
    
    | Zdf field | Parquet output |
    | --- | --- |
    | Integer | INT32 or INT64 with the field's signedness. Values outside the selected range fail export. |
    | Decimal | DECIMAL(38,18) on 16-byte FIXED_LEN_BYTE_ARRAY, with the signed mantissa in big-endian order. |
    | Double | DOUBLE with definition levels for nulls. |
    | Event time | INT64 TIMESTAMP(NANOS, adjusted to UTC). |
    | Frame ID and constants | The persisted field names and native types. |
    
    ## Build and test
    
    Select `df_pq` as the build component. The unit and integration suites
    exercise Z's reader, writer and store. To add the independent Apache
    Parquet C++ peer, select the interoperability suite explicitly.
    
    ```sh
    ./zconfig.sh --non-interactive --components df_pq \
      --test-modules zdf_pq --integration-modules zdf_pq
    ```
    
    Use the same selectors with `./zconfig.ps1` on Windows. Add
    `--interop-modules zdf_pq` to either command to enable the peer.
    [Peer dependencies and SDK discovery](../docs/dependencies.md).
    
    Build `zdf_pq-unit-tests`, `zdf_pq-integration-tests` and, when selected,
    `zdf_pq-interop-tests`. Use the matching CTest labels `zdf_pq-unit`,
    `zdf_pq-integration` and `zdf_pq-interop`. The peer writes the late rows
    with Snappy and the other input fixtures with LZ4_RAW. Set `ZDF_PQ_AAPL`
    to the verified local AAPL fixture path to include its 846 rows in the
    integration and interoperability runs.
    [Fixture source and SHA-256](../arc/zdf/006_parquet/mapping.md).
    # Arrow/Z value type conversion
    
    - Nulls:
      - arrow->Z: both logical null and null sentinels (NaN, empty string, etc.) become null sentinels
      - Z->arrow: null sentinel values become logical null
    - Numbers (floating point):
      - arrow->Z: all floats become double
      - Z->arrow: emit as Float64
    - Numbers (decimal):
      - arrow->Z: values become ZuDecimal, values are adjusted for scale, overflows become null, underflows become 0
      - Z->arrow: emit as 128bit width, 38 significant figures, 18 decimal places
    - Time (date):
      - arrow->Z: values become ZuTime
      - Z->arrow: emit as timestamps
    - Time (time-of-day):
      - arrow->Z: values become ZuTime
      - Z->arrow: emit as timestamps
    - Time (timestamp):
      - arrow->Z: values become ZuTime
      - Z->arrow: emit as timestamps
    - Time (interval):
      - arrow->Z: values become integers (nanoseconds)
      - Z->arrow: emit as integers (64bit?)
    - Text:
      - arrow->Z: values are interpreted as strings (no conversions)
      - Z->arrow: emit as text
    - Bytes:
      - arrow->Z: values are interpreted as bytes (no conversions)
      - Z->arrow: emit as bytes
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2024 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    #ifndef ZdfRead_HH
    #define ZdfRead_HH
    
    #ifndef ZdfLib_HH
    #include <zof/ZdfLib.hh>
    #endif
    
    #include <zof/ZuDecimal.hh>
    #include <zof/ZuSpan.hh>
    #include <zof/ZuSwitch.hh>
    #include <zof/ZuTuple.hh>
    #include <zof/ZuUnion.hh>
    #include <zof/ZuUnroll.hh>
    #include <zof/ZmFn.hh>
    #include <zof/ZmHeap.hh>
    #include <zof/ZmPolymorph.hh>
    #include <zof/ZmRef.hh>
    #include <zof/ZtArray.hh>
    #include <zof/ZfTuple.hh>
    #include <zof/ZdfSeries.hh>
    #include <zof/ZdfString.hh>
    
    namespace Zdf {
    
    class DataFrame;
    class FollowCtrl;
    
    using SeriesValue = ZuUnion<ZuDecimal, double, int128_t, ZuCSpan, ZuBSpan>;
    using SeriesBuffer = ZuUnion<
      ZuSpan<ZuDecimal>, ZuSpan<double>, ZuSpan<int128_t>,
      ZuSpan<ZuCSpan>, ZuSpan<ZuBSpan>>;
    using ReadSeries = ZuTuple<SeriesIndex, SeriesBuffer>;
    using ReadDoneFn = Reader<DecimalDecoder>::ReadDoneFn;
    
    // Bind repeated destinations to the first selection of their direct series.
    class DirectSelection {
    public:
      void init(const DataFrame &frame, ZuSpan<const ReadSeries> selection);
      unsigned runs() const { return m_runs; }
      bool operator !() const { return !m_runs; }
      ZuOpBool
      unsigned primary(unsigned i) const { return m_entries[i].primary; }
      unsigned slot(unsigned i) const { return m_entries[i].slot; }
    
    private:
      struct Entry {
        unsigned          primary;
        unsigned          slot;
      };
      using Entries = ZtArray<Entry, ZtArrayHeapID<"Zdf.Read.DirectEntries">>;
      Entries        m_entries;
      unsigned        m_runs = 0;
    };
    
    class DeliveryRuns {
    public:
      void init(unsigned n) { m_runs.length(n); }
      DeliveryPins &operator [](unsigned i) { return m_runs[i]; }
      void clear() { for (auto &run : m_runs) run.clear(); }
      bool valid() const {
        for (const auto &run : m_runs) if (!run.valid()) return false;
        return true;
      }
    
    private:
      ZtArray<DeliveryPins, ZtArrayHeapID<"Zdf.Read.DeliveryRuns">> m_runs;
    };
    
    // Retains cursors for historical reads. Tuple readers also need scratch buffers.
    class ReadBatch {
    friend class FollowCtrl;
      template <typename T>
      using Values = ZtArray<T, ZtArrayHeapID<"Zdf.ReadBatch">>;
      using Cursor = ZuUnion<void,
        ZmRef<Reader<DecimalDecoder>>,
        ZmRef<Reader<DeltaDecoder<DecimalDecoder>>>,
        ZmRef<Reader<DeltaDecoder<DeltaDecoder<DecimalDecoder>>>>,
        ZmRef<Reader<FloatDecoder>>,
        ZmRef<Reader<IntDecoder>>,
        ZmRef<Reader<DeltaDecoder<IntDecoder>>>,
        ZmRef<Reader<DeltaDecoder<DeltaDecoder<IntDecoder>>>>,
        ZmRef<SymSeries::Reader>,
        ZmRef<StrSeries::Reader>, ZmRef<ByteSeries::Reader>>;
    
    public:
      enum { Size = 32 };
    
      ~ReadBatch() { null(); }
    
      template <typename ValueType>
      void init(ZuSpan<ReadSeries> selection, ValueType &&valueType) {
        initCursors(selection.length());
        uint64_t counts[SeriesValue::N]{};
        for (const auto &entry : selection) ++counts[valueType(entry.p<0>())];
        ZuUnroll::all<ZuMkSeq<SeriesValue::N>>([this, &counts](auto i) {
          if (counts[i]) m_values.p<i>().length(counts[i] * Size);
        });
        uint64_t offsets[SeriesValue::N]{};
        for (auto &entry : selection)
          ZuSwitch::dispatch<SeriesValue::N>(valueType(entry.p<0>()), [
        this, &entry, &offsets
          ](auto i) {
        using Span = SeriesBuffer::Type<i>;
        entry.p<1>() = Span{m_values.p<i>().data() + offsets[i], Size};
        offsets[i] += Size;
          });
      }
    
      static SeriesValue value(
        const ReadSeries &info, unsigned pos, ZuSpan<const SeriesValue> live)
      {
        if (live) return live[info.p<0>()];
        return info.p<1>().cdispatch([pos](auto, auto span) -> SeriesValue {
          return span[pos];
        });
      }
    
      static void resize(ZuSpan<ReadSeries> selection, unsigned length) {
        for (auto &entry : selection)
          entry.p<1>().dispatch([length](auto, auto &span) {
        span = ZuDecay<decltype(span)>{span.data(), length};
          });
      }
    
      template <typename Reader>
      ZmRef<Reader> *cursor(unsigned i) {
        auto &entry = m_cursors[i];
        if (!entry.template is<ZmRef<Reader>>()) entry = ZmRef<Reader>{};
        return &entry.template p<ZmRef<Reader>>();
      }
    
      void release() {
        for (auto &entry : m_cursors) {
          if (entry.type()) entry.cdispatch([](auto i, const auto &reader) {
        if constexpr (i != 0) if (reader && !reader->stopped()) reader->stop();
          });
          entry = {};
        }
      }
    
      void null() {
        release();
        m_cursors.null();
        m_values.all([](auto &values) { values.null(); });
      }
    
    private:
      void initCursors(unsigned n) { m_cursors.length(n); }
    
      using Buffers = ZuTuple<
        Values<ZuDecimal>, Values<double>, Values<int128_t>,
        Values<ZuCSpan>, Values<ZuBSpan>>;
      Buffers        m_values;
      Values<Cursor>    m_cursors;
    };
    
    using TupleFn = ZmFn<
      void(FollowCtrl &, Offset, const ZfVTuple &), ZmFnHeapID<"Zdf.TupleFn">>;
    
    using BatchFn = ZmFn<void(FollowCtrl &, ReadRange), ZmFnHeapID<"Zdf.BatchFn">>;
    
    // Control operations and callbacks execute on the dataframe's shard.
    class ZdfAPI FollowCtrl : public ZmHeap<FollowCtrl>, public ZmPolymorph {
    friend DataFrame;
    friend inline ZuStringT<"Zdf.Follower"> ZmHeapID(FollowCtrl *);
    
      using Selection = ZtArray<ReadSeries, ZtArrayHeapID<"Zdf.Follow.Selection">>;
    
      using DeliverFn = ZmFn<
        void(FollowCtrl &, Offset, unsigned, ZuSpan<const SeriesValue>),
        ZmFnHeapID<"Zdf.DeliverFn">>;
      static DeliverFn project(DataFrame *, ZuSpan<const SeriesIndex>, TupleFn);
    
      FollowCtrl(DataFrame *, ZuSpan<const SeriesIndex>, DeliverFn);
      FollowCtrl(DataFrame *, ZuSpan<const ReadSeries>, BatchFn);
    
    public:
      ~FollowCtrl() override;
      Offset offset() const { return m_next; }
      bool stopped() const { return m_stopped; }
      bool paused() const { return m_paused; }
      void pause();
      void resume();
      void seek(Offset);
      Offset stop(StopFn = {});
      void notify();
    
    private:
      void start();
      void detach();
      void settle();
      void fail(ZeException);
      void pump();
      Offset end() const;
      void locate();
      void located(Offset, LocateResult);
      void load(Offset, Offset);
      void loaded(ReadResult);
      void onTuple(Offset, ZuSpan<const SeriesValue>, ZuSpan<const DirectSlot>);
      void deliver(Offset, unsigned, ZuSpan<const SeriesValue> = {});
      void append(Offset, ZuSpan<const SeriesValue>, ZuSpan<const DirectSlot>);
      void discard();
      void caughtUp();
    
      ZmRef<DataFrame>    m_frame;
      FollowCtrl        *m_prev = nullptr;
      FollowCtrl        *m_nextReader = nullptr;
      Selection        m_selection;
      ReadBatch        m_buffers;
      DirectSelection    m_direct;
      DeliveryRuns        m_pins;
      DeliverFn        m_deliver;
      BatchFn        m_batch;
      CaughtUpFn        m_caughtUpFn;
      ErrorFn        m_error;
      StopFn        m_stopFn;
      SeriesValue        m_key;
      Offset        m_next = 0;
      Offset        m_capacity = ReadBatch::Size;
      Offset        m_replayEnd = 0;
      Offset        m_searchEnd = MaxOffset;
      Offset        m_base = 0;
      Offset        m_buffered = 0;
      Offset        m_limit = 0;
      SeriesIndex        m_index = NoSeries;
      bool            m_impossible = false;
      bool            m_valid = false;
      bool            m_started = false;
      bool            m_matched = false;
      bool            m_linked = false;
      bool            m_stopped = false;
      bool            m_paused = false;
      bool            m_pending = false;
      bool            m_caughtUp = false;
    ls: cannot access 'zdf_pq/GUIDELINES.md': No such file or directory
    ls: cannot access 'zdf_pq/docs/GUIDELINES.md': No such file or directory
    arc/zarrow/000_init/plan.md:33:[Zdf direct reads](../../zdf/014_bytes/plan.md#read-ownership).
    arc/zarrow/000_init/plan.md:71:4. **Support live subscribers without Zdf.** Deliver successive batches
    arc/zarrow/000_init/plan.md:73:   threads. Build and run a live shared-memory subscriber without Zdf.
    arc/zarrow/000_init/plan.md:96:   `zarrow` tests without Zdf, Apache Arrow or an external FlatBuffers
    arc/zarrow/000_init/plan.md:116:- Recording into Zdf is outside this plan. In the other direction, the
    arc/zarrow/000_init/plan.md:117:  separate `zdf_arrow` adapter owns [replay and live follow from Zdf](design_draft.md#live-follow),
    arc/zarrow/000_init/plan.md:118:  projection, Zdf epoch conversion and series decompression. This plan
    arc/zarrow/000_init/plan.md:119:  leaves Zdf storage, readers and writers unchanged.
    arc/zarrow/000_init/plan.md:150:                   (Zarrow only)                 stream/file    (+ Zdf)
    arc/zarrow/000_init/plan.md:155:has never used Zdf. The transport supplies bytes and ownership guarantees.
    arc/zarrow/000_init/plan.md:176:[`Zdf::CArrayFn` and `Zdf::BArrayFn`](../../../zdf_db/src/ZdfDBColumn.hh#L111-L112).
    arc/zarrow/000_init/plan.md:471:| Build only a Zdf exporter | Ship the first trade export with less code. | Rejected by author: a live subscriber must be able to receive a feed directly from a shared-memory publisher without installing Zdf. |
    arc/zarrow/000_init/plan.md:490:migrations. Leave Zdf, Zfb, Zcomp, Zi and their public APIs unchanged.
    arc/zarrow/000_init/plan.md:503:### 1. Share a native batch without Zdf
    arc/zarrow/000_init/plan.md:546:An ordinary consumer must link without Zdf, a codec plugin, an Apache
    arc/zarrow/000_init/plan.md:656:  subscriber in separate processes without Zdf. Publish a completed
    arc/zarrow/000_init/plan.md:732:including loaded plugins. Verify the subscriber can run without Zdf
    arc/zarrow/000_init/design_draft.md:22:Zdf. A batch of trades might include a timestamp, a price and a venue.
    arc/zarrow/000_init/design_draft.md:24:into a dictionary of UTF-8 labels. The separate `zdf_arrow` adapter will
    arc/zarrow/000_init/design_draft.md:32:[Zdf reads selected series into caller-supplied spans](../../../zdf_db/src/ZdfDBRead.hh#L35).
    arc/zarrow/000_init/design_draft.md:37:Each [Zdf string series](../../zdf/011_strings/plan.md#design-decisions)
    arc/zarrow/000_init/design_draft.md:40:would lose both meanings. [`StringSeries`](../../../zdf_db/src/ZdfDBString.hh)
    arc/zarrow/000_init/design_draft.md:46:a valid floating-point NaN and a null. Converting both to a Zdf null
    arc/zarrow/000_init/design_draft.md:48:string from a null, while Zdf uses empty text as its null sentinel.
    arc/zarrow/000_init/design_draft.md:89:   library without Zdf, Apache Arrow, an external FlatBuffers toolchain
    arc/zarrow/000_init/design_draft.md:109:- The `zdf_arrow` adapter belongs to a separate project. It will own
    arc/zarrow/000_init/design_draft.md:115:  assumes append-only input. Zdf storage and follower APIs stay unchanged.
    arc/zarrow/000_init/design_draft.md:132:| Zdf-only exporter | Less work for the first trade export. | Other Z producers would need their own interchange and allocation paths. |
    arc/zarrow/000_init/design_draft.md:195:Run these checks in `zarrow` without Zdf.
    arc/zarrow/000_init/design_draft.md:212:The [adapter checks](#adapter-checks) belong to `zdf_arrow` and cover
    arc/zarrow/000_init/design_draft.md:213:Zdf subscriptions, file loading, arrival order and retention gaps.
    arc/zarrow/000_init/design_draft.md:218:[bulk Zdf subscription](../../../zdf_db/README.md#following-batches) for historical replay
    arc/zarrow/000_init/design_draft.md:220:subscribing to new rows. Zdf fills the adapter's selected series
    arc/zarrow/000_init/design_draft.md:221:buffers directly during replay and live delivery. The adapter passes
    arc/zarrow/000_init/design_draft.md:231:   operations](../../../zdf_db/src/ZdfDBRead.hh#L153). Fix the projection and
    arc/zarrow/000_init/design_draft.md:238:   Zdf text to a null index. When a new venue appears, give the next
    arc/zarrow/000_init/design_draft.md:243:   the application's row or byte limit. The adapter supplies a
    arc/zarrow/000_init/design_draft.md:244:   [`CaughtUpFn`](../../../zdf_db/src/ZdfDBTable.hh#L133) when subscribing. Zdf
    arc/zarrow/000_init/design_draft.md:245:   calls it once at the end of replay. The adapter flushes pending
    arc/zarrow/000_init/design_draft.md:253:   On cancellation, stop the [follower](../../../zdf_db/src/ZdfDBRead.hh#L154)
    arc/zarrow/000_init/design_draft.md:267:Loading a disordered file may require [positional insertion](../../../zdf_db/src/ZdfDBRead.cc#L612).
    arc/zarrow/000_init/design_draft.md:271:edit. The adapter needs no edit generation under this contract.
    arc/zarrow/000_init/design_draft.md:275:For either output path, the adapter reports completion to the local
    arc/zarrow/000_init/design_draft.md:284:or application protocol. The adapter adds no private IPC messages.
    arc/zarrow/000_init/design_draft.md:286:### Adapter checks
    arc/zarrow/000_init/design_draft.md:288:Test the adapter by holding the last historical batch across an idle
    rg: arc/zdf_cuda/*/index.md: IO error for operation on arc/zdf_cuda/*/index.md: No such file or directory (os error 2)
    ✓ • 0ms

## Activity

    $ sed -n '1,62p;208,313p' arc/zarrow/000_init/design_draft.md; nl -ba zdf/src/Zdf.hh | sed -n '67,153p;568,605p'; nl -ba zdf/src/Zdf.cc | sed -n '383,534p'; rg -n '(append\(|write\(|writeVec|Bulk|bulk)' zdf/src/Zdf{Series,String}.hh | head -57; rg -n 'dict|own\(|write\(|validity|encode|reserve' zarrow/src/{ZarrowStream,ZarrowDictionary,ZarrowConvert}.cc; rg -n 'Arrow|[Bb]ulk|[Zz]arrow' arc/zdf/009_cudf/analysis.md | head -25; ls arc/zdf_cuda; git status --short
    # Zarrow · Apache Arrow interchange for Z
    
    - **Author** hrogers-kaldron
    - **Status** Draft
    - **Date** 2026-12-16
    
    ## Overview
    
    `zarrow` will let Z components share native record batches in memory.
    Applications can exchange data with other Arrow implementations through
    IPC streams and files. A record batch groups equal-length columns under
    one schema. Applications can use the same batch in all three cases.
    
    The main reasons to build a native library are vertical integration
    and heap tracking. Z applications can use one batch representation
    from column construction through [Zfb](../../../zfb/README.md) metadata
    encoding and [Zi](../../../zi/README.md) I/O. Operators can see which
    Z heaps still hold allocations when a consumer retains a batch and
    tune those heaps with the rest of the application.
    
    The first use case in the [project goal](goal.md) is a future export from
    Zdf. A batch of trades might include a timestamp, a price and a venue.
    Arrow can carry the venue as plain UTF-8 strings or as integer indices
    into a dictionary of UTF-8 labels. The separate `zdf_arrow` adapter will
    [follow trades](#live-follow) from historical replay through live delivery
    on one stream. Applications with columns already in memory can use
    in-process exchange, streams and files without opening a database.
    
    ## The Problem
    
    Z applications can already produce typed columns. For example,
    [Zdf reads selected series into caller-supplied spans](../../../zdf_db/src/ZdfDBRead.hh#L35).
    A span tells the caller where the values are. It cannot tell another
    library which slots are null, how to interpret a decimal, or how long
    the storage will remain available.
    
    Each [Zdf string series](../../zdf/011_strings/plan.md#design-decisions)
    has its own persistent dictionary. Code `0` might mean `XNAS` in the
    venue series and `AAPL` in the symbol series. Exchanging the codes alone
    would lose both meanings. [`StringSeries`](../../../zdf_db/src/ZdfDBString.hh)
    keeps the codes private and returns borrowed text views. An Arrow
    batch needs its own buffers or a reference that keeps compatible storage
    alive for as long as the consumer holds the batch.
    
    These differences can change results. An Arrow column can contain both
    a valid floating-point NaN and a null. Converting both to a Zdf null
    would lose information. Likewise, Arrow distinguishes a valid empty
    string from a null, while Zdf uses empty text as its null sentinel.
    
    Today, each application would have to solve those problems itself or
    bring in another library. The [Arrow columnar format](https://arrow.apache.org/docs/format/Columnar.html)
    defines the layout that independent implementations can share. Z needs
    one implementation that preserves those semantics across memory, streams
    and files.
    
    ## Goals
    
    1. **Preserve the meaning of each column.** For supported types, preserve
       field names, type parameters, metadata, row order, values and validity
       across import and export. Test a valid NaN beside a null, signed zero,
       decimal precision and scale, and timestamp units and time zones.
    2. **Round-trip plain and dictionary-encoded UTF-8 strings.** Use offsets
    - For a reusable transport, hold a read across an attempted reuse.
      Verify that the producer cannot overwrite borrowed bytes and that a
      copy retained past retirement survives reuse.
    
    The [adapter checks](#adapter-checks) belong to `zdf_arrow` and cover
    Zdf subscriptions, file loading, arrival order and retention gaps.
    
    ## Live follow
    
    **Adopted decision.** Each live export through `zdf_arrow` uses one
    [bulk Zdf subscription](../../../zdf_db/README.md#following-batches) for historical replay
    and live updates. This avoids a gap between finishing a scan and
    subscribing to new rows. Zdf fills the adapter's selected series
    buffers directly during replay and live delivery. The adapter passes
    each completed Arrow batch to a Z callback or an IPC stream writer.
    Neither library queues completed batches.
    
    Callers can start at an offset (`follow`), an indexed value (`followBy`)
    or a timestamp (`followTime`). Use `follow(MaxOffset, …)` to start at
    the current end. Both output paths follow the same rules.
    
    1. **Build batches on the dataframe shard.** This is the execution
       context that runs the dataframe's [follower callbacks and control
       operations](../../../zdf_db/src/ZdfDBRead.hh#L153). Fix the projection and
       schema at subscription time. Supply `ReadSeries` buffers and consume
       the first `ReadRange::filled` slots of each buffer as an array.
       Skip tuple materialization. Copy borrowed payloads before the batch
       callback returns. Pause the follower until any transferred buffers
       can be reused, or transfer from separately owned storage.
       Keep a separate Arrow dictionary per projected symbol series. Map empty
       Zdf text to a null index. When a new venue appears, give the next
       batch the expanded dictionary. For IPC, send the initial dictionary
       or its delta before the batch. Earlier batches keep their original
       dictionaries.
    2. **Keep the stream open at the replay boundary.** Flush batches at
       the application's row or byte limit. The adapter supplies a
       [`CaughtUpFn`](../../../zdf_db/src/ZdfDBTable.hh#L133) when subscribing. Zdf
       calls it once at the end of replay. The adapter flushes pending
       rows and notifies the local application. IPC carries no replay marker.
       Bound the delay before flushing a partial live batch so a lone trade reaches
       the consumer. An idle stream stays subscribed. Signal clean completion
       only after the final batch drains.
    3. **Leave flow control to the owner.** The application can process,
       retain or queue a batch and decide when to pause or resume its
       subscription. Zi handles [slow network receivers](../../../docs/io.md#slow-receivers).
       On cancellation, stop the [follower](../../../zdf_db/src/ZdfDBRead.hh#L154)
       on its shard and retain callback state through stop completion.
       Previously delivered batches remain valid.
    4. **Detect retention gaps.** After the first row, compare each offset
       with the next expected position. If retention skips unread rows,
       stop before delivering the discontinuous row and report both offsets.
    
    ### Live source order
    
    The application appends live trades in arrival order. Arrival time is
    the primary key and increases monotonically. A trade with an earlier
    exchange timestamp still goes at the end. Existing rows keep their
    positions throughout replay and live delivery.
    
    Loading a disordered file may require [positional insertion](../../../zdf_db/src/ZdfDBRead.cc#L612).
    Complete those inserts before subscribing to the affected dataframe.
    Concurrent positional edits fall outside the live export contract.
    Consecutive offsets alone cannot identify a repeated trade after an
    edit. The adapter needs no edit generation under this contract.
    
    ### Completion and failure
    
    For either output path, the adapter reports completion to the local
    application. A source error or retention gap ends the subscription
    with an error. A gap includes the expected and observed offsets.
    Use Zi's existing error path for output failures.
    
    [Arrow IPC](https://arrow.apache.org/docs/format/Columnar.html#ipc-streaming-format)
    allows a stream to end by closing between batches. A remote reader
    cannot infer producer success from a close alone. Applications that
    require explicit confirmation must provide it through their transport
    or application protocol. The adapter adds no private IPC messages.
    
    ### Adapter checks
    
    Test the adapter by holding the last historical batch across an idle
    period. Append one trade on a new venue and verify that it arrives once
    and the retained batch still resolves its original labels. With empty
    history, verify that the first live row reaches the waiting consumer.
    Pause and resume from the application and check row order. Purge
    unread rows during a second pause and verify the offset error.
    
    Load a disordered file before subscribing. Verify ordered replay, then
    append a trade whose exchange timestamp predates the last replayed trade.
    Check that it arrives once at the next offset. At a batch boundary,
    exercise clean completion, a source failure and a lost connection.
    Check the local completion and Zi error paths independently of what
    the remote reader can infer from the bytes it received.
    
    *Drafted with EGM*
        67        ZmRef<SymSeries>, ZmRef<StrSeries>, ZmRef<ByteSeries>>;
        68
        69      struct SeriesInfo {
        70        const ZfVField    *field = nullptr;
        71        unsigned        slot = 0;
        72        Codec::T        codec = Codec::Plain;
        73        bool        primary = false;
        74        SeriesRef        series;
        75        Offset        start = 0;
        76
        77        unsigned valueType() const;
        78        Offset end() const;
        79      };
        80
        81      using SeriesList = ZtArray<SeriesInfo, ZtArrayHeapID<"Zdf.SeriesList">>;
        82
        83      static Event describe(const ZfVSchema *, SeriesList &);
        84
        85      ~DataFrame();
        86    #ifdef ZmObject_DEBUG
        87      bool deref(const void *referrer = nullptr) const;
        88    #else
        89      bool deref() const;
        90    #endif
        91      using TaskFn = ZmFn<void(), ZmFnHeapID<"Zdf.Frame.Task">>;
        92      void run(TaskFn) const;
        93      void invoke(TaskFn) const;
        94      bool invoked() const;
        95      bool opened() const;
        96      Event reopenError() const;
        97
        98      const FrameKey &key() const { return m_key; }
        99      const ZfVTuple *constants() const { return m_constants; }
       100      const ZfVField *idField() const { return m_idField; }
       101      Shard shard() const { return m_shard; }
       102      ZuSemVer version() const { return m_version; }
       103      ZuTime epoch() const { return m_epoch; }
       104      ZfFactory *factory() { return &m_factory; }
       105      const ZfVSchema *schema() const { return &m_factory; }
       106      const SeriesList &seriesList() const { return m_series; }
       107      Offset count() const { return m_series[0].end(); }
       108      Offset start(SeriesIndex index) const { return m_series[index].start; }
       109      SeriesIndex seriesIndex(ZuCSpan id) const;
       110      // A component reference retains the series independently of the frame.
       111      SeriesRef series(SeriesIndex i) const {
       112        return i < m_series.length() ? m_series[i].series : SeriesRef{};
       113      }
       114      template <typename S> ZmRef<S> series(SeriesIndex i) const {
       115        if (i >= m_series.length()) return {};
       116        const auto &entry = m_series[i].series;
       117        if (entry.template is<ZmRef<S>>()) return entry.template p<ZmRef<S>>();
       118        return {};
       119      }
       120
       121      void read(Offset first, ZuSpan<const ReadSeries>, ReadDoneFn) const;
       122      void readBy(SeriesIndex, SeriesValue, ZuSpan<const ReadSeries>, ReadDoneFn) const;
       123      void readTime(ZuTime, ZuSpan<const ReadSeries>, ReadDoneFn) const;
       124      using LocateFn = ZmFn<void(Offset, LocateResult), ZmFnHeapID<"Zdf.Frame.LocateFn">>;
       125      void locate(SeriesIndex, SeriesValue, LocateFn) const;
       126      void locateTime(ZuTime, LocateFn) const;
       127      ZmRef<FollowCtrl> follow(
       128        Offset first, ZuSpan<const SeriesIndex>, TupleFn, CaughtUpFn = {}, ErrorFn = {});
       129      ZmRef<FollowCtrl> followBy(
       130        SeriesIndex, SeriesValue, ZuSpan<const SeriesIndex>,
       131        TupleFn, CaughtUpFn = {}, ErrorFn = {});
       132      ZmRef<FollowCtrl> followTime(
       133        ZuTime, ZuSpan<const SeriesIndex>, TupleFn, CaughtUpFn = {}, ErrorFn = {});
       134
       135      // The subscriber supplies reusable buffers and keeps them alive through stop completion.
       136      ZmRef<FollowCtrl> follow(
       137        Offset first, ZuSpan<const ReadSeries>, BatchFn, CaughtUpFn = {}, ErrorFn = {});
       138      ZmRef<FollowCtrl> followBy(
       139        SeriesIndex, SeriesValue, ZuSpan<const ReadSeries>, BatchFn, CaughtUpFn = {}, ErrorFn = {});
       140      ZmRef<FollowCtrl> followTime(
       141        ZuTime, ZuSpan<const ReadSeries>, BatchFn, CaughtUpFn = {}, ErrorFn = {});
       142
       143      // An explicit schema describes the object passed through the void pointer.
       144      using ReadyFn = ZmFn<void(ZmRef<DFWriter>), ZmFnHeapID<"Zdf.Frame.ReadyFn">>;
       145      using TimeFn = ZmFn<ZuTime(const void *), ZmFnHeapID<"Zdf.Frame.TimeFn">>;
       146      using ObjectFn = ZmFn<void(Offset, ZuTime, const void *), ZmFnHeapID<"Zdf.Frame.ObjectFn">>;
       147      using ScanFn = ZmFn<Event(Offset, ZuTime, const void *), ZmFnHeapID<"Zdf.Frame.ScanFn">>;
       148
       149      bool write(ZfVSchema *, ReadyFn, ErrorFn = {});
       150      bool write(ZfVSchema *, SeriesIndex, TimeFn, ReadyFn, ErrorFn);
       151      void scan(ZfVSchema *, Offset, Offset, ScanFn, ReadDoneFn);
       152
       153    private:
       568        m_native = w.m_native;
       569        return *this;
       570      }
       571      ~FrameWriter() { stop(); }
       572      explicit operator bool() const { return bool(m_writer); }
       573      bool stopped() const { return !m_writer || m_writer->stopped(); }
       574      bool failed() const { return m_writer && m_writer->failed(); }
       575
       576      bool write(const Object &tuple) {
       577        if (!m_writer) return false;
       578        if constexpr (ZuIsBase<Object, ZfVTuple>{} || ZuIsSame<Object, ZfVTuple>{})
       579          return m_writer->write(tuple.schema, &tuple);
       580        else {
       581          if constexpr (ZfReflected<Object>{})
       582        if (m_native) return m_writer->writeNative(m_schema, tuple);
       583          return m_writer->write(m_schema, &tuple);
       584        }
       585      }
       586      void insertAt(Offset rank, const Object &tuple, DFWriter::InsertFn fn) {
       587        if (!m_writer) { fn(ZeEXCEPT(Error, "Zdf", "writer is closed")); return; }
       588        if constexpr (ZuIsBase<Object, ZfVTuple>{} || ZuIsSame<Object, ZfVTuple>{})
       589          m_writer->insertAt(rank, tuple.schema, &tuple, ZuMv(fn));
       590        else
       591          m_writer->insertAt(rank, m_schema, &tuple, ZuMv(fn));
       592      }
       593      void stop(StopFn done = {}) {
       594        auto writer = ZuMv(m_writer);
       595        if (writer) writer->stop(ZuMv(done));
       596        else done();
       597      }
       598
       599    private:
       600      ZmRef<DFWriter>    m_writer;
       601      const ZfVSchema    *m_schema = nullptr;
       602      bool            m_native = false;
       603    };
       604
       605    } // namespace Zdf
       383          }
       384          m_writers.push(BoundWriter{WriterRef{ZuMv(w)},
       385        [](const WriterRef &writer, const SeriesValue &value) {
       386          if constexpr (ZuIsSame<typename Ref::T, SymSeries::Writer>{})
       387            return writer.p<Ref>()->writeCode(value.p<int128_t>());
       388          else
       389            return writer.p<Ref>()->write(value.p<Value>());
       390        }});
       391          return true;
       392        });
       393        if (!claimed) {
       394          stop();
       395          return false;
       396        }
       397      }
       398      if (m_direct) m_staging.length(m_direct.length());
       399      else if (!m_labels) m_checkedValues.length(m_map.checkedFields().length(), false);
       400      m_pending = m_writers.length();
       401      for (unsigned j = 0; j < list.length() && !m_stopped; ++j) {
       402        const auto &info = list[j];
       403        info.series.cdispatch([this, j](auto, const auto &s) {
       404          using Series = typename ZuDecay<decltype(s)>::T;
       405          using Writer = typename Series::Writer;
       406          auto next = [self = ZmRef{this}, j](const auto &w) {
       407        if (w) self->ready();
       408        else if (!self->m_stopped)
       409          self->fail(j, ZeEXCEPT(Error, "Zdf", "writer preparation canceled"));
       410          };
       411          auto error = [self = ZmRef{this}, j](Event e) { self->fail(j, ZuMv(e)); };
       412          auto w = m_writers[j].ref.p<ZmRef<Writer>>();
       413          s->prepareWriter(ZuMv(w), ZuMv(next), ZuMv(error));
       414        });
       415      }
       416      return true;
       417    }
       418
       419    void DFWriter::ready()
       420    {
       421      if (!m_stopped && !--m_pending) {
       422        auto fn = ZuMv(m_ready);
       423        fn(this);
       424      }
       425    }
       426
       427    void DFWriter::stop(StopFn done)
       428    {
       429      if (m_inserting || m_stopRequested) {
       430        m_stopRequested = true;
       431        if (done) {
       432          m_stopFn = [first = ZuMv(m_stopFn), next = ZuMv(done)] {
       433        first();
       434        next();
       435          };
       436        }
       437        return;
       438      }
       439      if (m_stopped) {
       440        if (!m_pendingStop) done();
       441        else if (done) {
       442          m_stopFn = [first = ZuMv(m_stopFn), next = ZuMv(done)] {
       443        first();
       444        next();
       445          };
       446        }
       447        return;
       448      }
       449      ZmRef<DFWriter> self{this};
       450      m_stopped = true;
       451      m_ready = {};
       452      auto writers = ZuMv(m_writers);
       453      m_pendingStop = writers.length();
       454      if (!m_pendingStop) { m_error = {}; done(); return; }
       455      m_stopFn = ZuMv(done);
       456      for (auto &writer : writers)
       457        writer.ref.cdispatch([self](auto, const auto &w) {
       458          w->stop([self] {
       459        if (!--self->m_pendingStop) {
       460          self->m_error = {};
       461          auto fn = ZuMv(self->m_stopFn);
       462          fn();
       463        }
       464          });
       465        });
       466    }
       467
       468    void DFWriter::fail(Event event)
       469    {
       470      if (m_failed || (m_stopped && !m_pendingStop)) return;
       471      m_failed = true;
       472      auto fn = ZuMv(m_error);
       473      stop();
       474      fn(ZuMv(event));
       475    }
       476
       477    void DFWriter::fail(SeriesIndex index, Event event)
       478    {
       479      const auto &df = *m_map.m_df;
       480      const auto &info = df.seriesList()[index];
       481      fail(ZeEXCEPT(Error, "Zdf", ([
       482        key = df.m_encodedKey, field = FrameString{info.field->id}, event = ZuMv(event)
       483      ](auto &s) {
       484        s << key << ": " << field << ": " << event;
       485      })));
       486    }
       487
       488    bool DFWriter::write(const ZfVSchema *schema, const void *tuple)
       489    {
       490      if (m_stopped || m_inserting || m_stopRequested || m_failed) return false;
       491      ZmRef<DFWriter> self{this};
       492      if (schema != m_map.m_schema || !tuple) {
       493        fail(ZeEXCEPT(Error, "Zdf", "tuple schema does not match writer schema"));
       494        return false;
       495      }
       496      auto df = m_map.m_df.ptr();
       497      ZmAssert(df->invoked());
       498      if (!df->opened()) { fail(df->reopenError()); return false; }
       499      if (df->m_writing) return false;
       500      const auto offset = df->count();
       501      if (m_labels || m_direct) {
       502        df->m_writing = true;
       503        auto values = ZtScratch(Values, m_writers.length());
       504        auto error = prepare(tuple, offset, values, m_staging);
       505        if (!error) error = appendTuple(offset, values);
       506        const bool notify = !error && df->following();
       507        auto data = ZtScratch(DirectSlots, notify && m_direct ? m_writers.length() : 0);
       508        if (notify && m_direct) bindDirect(values, data, offset);
       509        clearLabels(notify ? &values : nullptr);
       510        df->m_writing = false;
       511        if (error) {
       512          if (!m_stopped) fail(ZuMv(error));
       513          return false;
       514        }
       515        if (notify) df->notify(offset, values, data);
       516        return true;
       517      }
       518      auto external = m_timeFn ? m_timeFn(tuple) : ZuTime{};
       519      if (m_stopped) return false;
       520      df->m_writing = true;
       521      const auto &checked = m_map.checkedFields();
       522      for (unsigned j = 0; j < checked.length(); ++j) {
       523        const auto i = checked[j];
       524        const auto &f = m_map.m_fields[i];
       525        const auto raw = f.field->get.get<TC::UInt128>(tuple, f.slot);
       526        if (m_stopped) {
       527          df->m_writing = false;
       528          return false;
       529        }
       530        if (raw == ZuCmp<uint128_t>::null()) {
       531          m_checkedValues[j] = ZuCmp<int128_t>::null();
       532        } else if (raw > uint128_t(ZuCmp<int128_t>::maximum())) {
       533          df->m_writing = false;
       534          fail(i, ZeEXCEPT(Error, "Zdf", ([offset](auto &s) {
    zdf/src/ZdfString.hh:75:    bool write(ZuCSpan);
    zdf/src/ZdfString.hh:85:      return m_writer->write(code);
    zdf/src/ZdfString.hh:161:  bool write(WriteFn, ErrorFn);
    zdf/src/ZdfSeries.hh:386:  bool write(Value);
    zdf/src/ZdfSeries.hh:953:  bool write(WriteFn fn, ErrorFn errorFn) {
    zdf/src/ZdfSeries.hh:1106:      if (writer->write(value)) fn(rank + 1);
    zdf/src/ZdfSeries.hh:1227:      if (encoder.write(framed)) continue;
    zdf/src/ZdfSeries.hh:1235:      if (!encoder.write(framed)) return 0;
    zdf/src/ZdfSeries.hh:1287:    ok = offset ? encoder.write(null) : encoder.write(edit->direct.frame);
    zdf/src/ZdfSeries.hh:1288:    while (ok && encoder.offset() < remaining && encoder.write(null)) { }
    zdf/src/ZdfSeries.hh:1292:    ok = encoder.write(offset ? ZuCmp<PValue>::null() : raw(edit->value));
    zdf/src/ZdfSeries.hh:1294:      ok = encoder.write(ZuCmp<PValue>::null());
    zdf/src/ZdfSeries.hh:1560:      if (!encoder.write(entry, payload)) return false;
    zdf/src/ZdfSeries.hh:1574:      return writeBlock(writer, [value_](Encoder &encoder) { return encoder.write(value_); });
    zdf/src/ZdfSeries.hh:1640:  bool write(Writer *writer, Value value) {
    zdf/src/ZdfSeries.hh:2573:inline bool Writer__<Decoder, PValue>::write(Value value)
    zdf/src/ZdfSeries.hh:2582:  return m_series->write(static_cast<Writer<Decoder> *>(this), value);
    zarrow/src/ZarrowConvert.cc:247:  auto validity = body.buffer(nulls ? bits : 0, bits, 1, Heap::IPC);
    zarrow/src/ZarrowConvert.cc:248:  if (validity.is<ZeException>()) return validity.p<ZeException>();
    zarrow/src/ZarrowConvert.cc:249:  auto valid = validity.p<Buffer>().bytes();
    zarrow/src/ZarrowConvert.cc:251:    if (valid.length() != bits) return error(Error::Invalid, "IPC validity", "bitmap size");
    zarrow/src/ZarrowConvert.cc:255:      return error(Error::Invalid, "IPC validity", "bitmap null count");
    zarrow/src/ZarrowConvert.cc:259:  bool dict = layout.index;
    zarrow/src/ZarrowConvert.cc:260:  auto input = unsigned(dict ? layout.index : layout.width);
    zarrow/src/ZarrowConvert.cc:261:  auto output = dict ? unsigned(sizeof(int32_t)) : width(layout.type);
    zarrow/src/ZarrowConvert.cc:265:    (!dict && (layout.tag == Wire::Type::Int ||
    zarrow/src/ZarrowConvert.cc:267:    (dict && input == sizeof(int32_t) && layout.indexSigned));
    zarrow/src/ZarrowConvert.cc:273:  if (compatible && !dict) return Array::fixed(layout.type, rows, ZuMv(buffer));
    zarrow/src/ZarrowConvert.cc:277:  if (dict) {
    zarrow/src/ZarrowConvert.cc:283:      return error(Error::Invalid, "IPC dictionary", "index", i);
    zarrow/src/ZarrowConvert.cc:296:      return error(Error::Invalid, "IPC dictionary", "index", i);
    zarrow/src/ZarrowConvert.cc:315:Result<> encode(Wire::Body &body, Codecs &codecs, const Array &col)
    zarrow/src/ZarrowConvert.cc:319:  Allocation validity;
    zarrow/src/ZarrowConvert.cc:324:      validity = allocate(Heap::IPC, count);
    zarrow/src/ZarrowConvert.cc:325:      memset(validity.bytes.data(), 0xff, count);
    zarrow/src/ZarrowConvert.cc:326:      if (rows & 7) validity.bytes[count - 1] = (1U<<(rows & 7)) - 1;
    zarrow/src/ZarrowConvert.cc:328:    validity.bytes[i>>3] &= ~(1U<<(i & 7));
    zarrow/src/ZarrowConvert.cc:332:  auto ok = append(body, codecs, validity.bytes);
    zarrow/src/ZarrowConvert.cc:336:  if (col.dictionary()) return append(body, codecs, values);
    zarrow/src/ZarrowDictionary.cc:10:DictionaryRef find(const Dicts &dicts, int64_t id)
    zarrow/src/ZarrowDictionary.cc:12:  for (const auto &entry : dicts) if (entry.id == id) return entry.labels;
    zarrow/src/ZarrowDictionary.cc:22:    return error(Error::Overflow, "IPC dictionary", "delta extent");
    zarrow/src/ZarrowDictionary.cc:38:Result<> dictionary(
    zarrow/src/ZarrowDictionary.cc:39:  const Wire::Binding &binding, Dicts &dicts, Wire::Table header,
    zarrow/src/ZarrowDictionary.cc:45:  if (!rec) return error(Error::Invalid, "IPC dictionary", "missing values");
    zarrow/src/ZarrowDictionary.cc:49:  if (!layout.index) return error(Error::Invalid, "IPC dictionary", "unknown ID", id);
    zarrow/src/ZarrowDictionary.cc:52:  auto slot = dicts.data();
    zarrow/src/ZarrowDictionary.cc:53:  auto end = dicts.length() ? slot + dicts.length() : slot;
    zarrow/src/ZarrowDictionary.cc:56:  if (delta && !known) return error(Error::Invalid, "IPC dictionary", "delta without base", id);
    zarrow/src/ZarrowDictionary.cc:58:    return error(Error::Invalid, "IPC file dictionary", "duplicate base", id);
    zarrow/src/ZarrowDictionary.cc:63:    return error(Error::Overflow, "IPC dictionary", "label count", id);
    zarrow/src/ZarrowDictionary.cc:75:  else dicts.push(DictEntry{id, ZuMv(made.p<DictionaryRef>())});
    zarrow/src/ZarrowDictionary.cc:80:  const Wire::Binding &binding, const Dicts &dicts, Wire::Table header,
    zarrow/src/ZarrowDictionary.cc:95:    auto col = decode(body, field, nulls.p<uint64_t>(), field.index ? find(dicts, field.id) :
    zarrow/src/ZarrowStream.cc:37:  Dicts        m_dicts;
    zarrow/src/ZarrowStream.cc:119:  m_dicts = {};
    zarrow/src/ZarrowStream.cc:229:    return dictionary(m_binding, m_dicts, header, bytes, m_codecs, false);
    zarrow/src/ZarrowStream.cc:230:  auto decoded = record(m_binding, m_dicts, header, bytes, m_codecs);
    zarrow/src/ZarrowStream.cc:249:    left[i].dictionary != right[i].dictionary || left[i].ordered != right[i].ordered ||
    zarrow/src/ZarrowStream.cc:293:Result<> Writer::write(RecordBatch batch, DoneFn done)
    zarrow/src/ZarrowStream.cc:301:  Wire::Blocks dictBlocks, recBlocks;
    zarrow/src/ZarrowStream.cc:308:    if (col.dictionary()) {
    zarrow/src/ZarrowStream.cc:310:      auto base = find(m_dicts, key);
    zarrow/src/ZarrowStream.cc:328:      return error(Error::Invalid, "IPC file writer", "dictionary replacement", key);
    zarrow/src/ZarrowStream.cc:333:      Wire::Body dict;
    zarrow/src/ZarrowStream.cc:334:      dict.codec = m_codec;
    zarrow/src/ZarrowStream.cc:336:      auto ok = encode(dict, m_codecs, suffix);
    zarrow/src/ZarrowStream.cc:338:      auto frame = Wire::batchFrame(dict, suffix.rows(), true, key, delta);
    zarrow/src/ZarrowStream.cc:340:      ok = block(frames, dictBlocks, offset, ZuMv(frame.p<Buffer>()));
    zarrow/src/ZarrowStream.cc:346:    auto ok = encode(body, m_codecs, col);
    zarrow/src/ZarrowStream.cc:355:    for (auto &entry : m_dicts) if (entry.id == change.id) {
    zarrow/src/ZarrowStream.cc:360:    if (!found) m_dicts.push(ZuMv(change));
    zarrow/src/ZarrowStream.cc:362:  if (dictBlocks.length()) m_dictBlocks.append(dictBlocks.data(), dictBlocks.length());
    zarrow/src/ZarrowStream.cc:375:    auto footer = Wire::footer(*m_schema, m_dictBlocks, m_recBlocks, m_codec);
    zarrow/src/ZarrowStream.cc:420:    m_dicts = {};
    zarrow/src/ZarrowStream.cc:421:    m_dictBlocks = {};
    zarrow/src/ZarrowStream.cc:455:Result<> StreamWriter::write(RecordBatch batch, DoneFn done)
    zarrow/src/ZarrowStream.cc:458:  return impl->write(ZuMv(batch), ZuMv(done));
    7:cuDF is primarily a **library**. It also defines an in-memory data representation, based on Apache Arrow, and provides serialization facilities. It has no equivalent of a standard `.parquet` file format.
    14:| Apache Arrow | In-memory interchange | Standardized columnar memory layout |
    15:| NVIDIA cuDF | GPU-accelerated dataframe processing | Arrow-compatible GPU memory |
    74:This already supports bounded bulk decoding into caller-provided memory, with optional reader reuse.
    98:This is already a column-oriented bulk extraction interface.
    269:Zdf bulk column readers
    299:The current Zdf bulk-read architecture is already a strong foundation for cuDF integration. I see no need to redesign the series or dataframe abstractions to accommodate it.
    000_init
     M TODO.md
     M zcomp/lz4/UPSTREAM.md
    ?? arc/zcomp/001_sizing_api_audit/2026-12-17_DRIFT_REPORT.md
    ?? arc/zdf/013_zcomp/
    ?? arc/zdf_cuda/
    ✓ • 0ms

## Activity

    $ nl -ba zarrow/src/ZarrowConvert.cc | sed -n '156,191p;259,275p;315,392p'; nl -ba zarrow/src/ZarrowStream.cc | sed -n '293,372p'; nl -ba zdf/src/ZdfRead.cc | sed -n '117,211p;388,427p;455,557p'; rg -n -C 5 'class ZdfAPI TimeSeries|ZuTime time\(|ZuDecimal decimal\(|invalid time|timestamp|time offset' zdf/src/{Zdf.cc,ZdfSeries.hh}; rg -n 'Array::(fixed|copy|indices)|RecordBatch::(make|own)|null\(|width\(' zarrow/src/Zarrow.cc; cat arc/zdf/002_compat/{clickhouse,questdb}.md | cut -c1-220
       156      auto limit = uint128_t(ZuDecimal::maximum());
       157      if (value > limit) return {};
       158      for (; shift > 0; --shift) {
       159        if (value > limit/10) return {};
       160        value *= 10;
       161      }
       162      return ZuDecimal{ZuDecimal::Unscaled{neg ? -int128_t(value) : int128_t(value)}};
       163    }
       164
       165    static constexpr int64_t nanos[] = {1000000000, 1000000, 1000, 1};
       166    static constexpr int64_t dayMillis = 86400000;
       167
       168    static bool asTime(const Wire::Layout &layout, int64_t v, ZuTime &time)
       169    {
       170      if (layout.tag == Wire::Type::Date) {
       171        if (layout.param) {
       172          if (v%dayMillis) return false;
       173          v /= 1000;
       174        } else v *= 86400;
       175        time = ZuTime{v, 0};
       176        return true;
       177      }
       178      auto ns = int128_t(v)*nanos[layout.param];
       179      if (layout.tag == Wire::Type::Time && (ns < 0 || ns >= int128_t(86400)*nanos[0]))
       180        return false;
       181      int128_t sec = ns/nanos[0];
       182      int64_t rem = ns%nanos[0];
       183      if (rem < 0) {
       184        --sec;
       185        rem += nanos[0];
       186      }
       187      if (sec == INT64_MIN && !rem) { time.null(); return true; }
       188      if (sec <= INT64_MIN || sec > INT64_MAX) return false;
       189      time = ZuTime{int64_t(sec), rem};
       190      return true;
       191    }
       259      bool dict = layout.index;
       260      auto input = unsigned(dict ? layout.index : layout.width);
       261      auto output = dict ? unsigned(sizeof(int32_t)) : width(layout.type);
       262      if (rows > SIZE_MAX/output || (input && rows > SIZE_MAX/input))
       263        return error(Error::Overflow, "IPC array", "row count");
       264      bool compatible = !valid && (
       265        (!dict && (layout.tag == Wire::Type::Int ||
       266        (layout.tag == Wire::Type::Float && input == sizeof(double)))) ||
       267        (dict && input == sizeof(int32_t) && layout.indexSigned));
       268      auto bytes = input ? rows*input : bits;
       269      auto wire = body.buffer(bytes, bytes, compatible ? output : 1, compatible ? heap : Heap::IPC);
       270      if (wire.is<ZeException>()) return wire.p<ZeException>();
       271      auto &buffer = wire.p<Buffer>();
       272      auto src = buffer.bytes();
       273      if (compatible && !dict) return Array::fixed(layout.type, rows, ZuMv(buffer));
       274
       275      Allocation dst;
       315    Result<> encode(Wire::Body &body, Codecs &codecs, const Array &col)
       316    {
       317      auto rows = col.rows();
       318      auto count = (rows + 7)>>3;
       319      Allocation validity;
       320      uint64_t nulls = 0;
       321      for (uint64_t i = 0; i < rows; ++i) {
       322        if (!col.null(i)) continue;
       323        if (!nulls) {
       324          validity = allocate(Heap::IPC, count);
       325          memset(validity.bytes.data(), 0xff, count);
       326          if (rows & 7) validity.bytes[count - 1] = (1U<<(rows & 7)) - 1;
       327        }
       328        validity.bytes[i>>3] &= ~(1U<<(i & 7));
       329        ++nulls;
       330      }
       331      body.nodes.push(Wire::Node{int64_t(rows), int64_t(nulls)});
       332      auto ok = append(body, codecs, validity.bytes);
       333      if (ok.is<ZeException>()) return ok;
       334      auto type = col.type();
       335      auto values = col.values();
       336      if (col.dictionary()) return append(body, codecs, values);
       337      switch (type) {
       338        case ZfFieldTC::String: case ZfFieldTC::Bytes: {
       339          if (col.offsetBase()) {
       340        auto rebased = allocate(Heap::IPC, values.length());
       341        auto offsets = col.values<int32_t>();
       342        for (uint64_t i = 0; i <= rows; ++i)
       343          Zfb::write<int32_t>(rebased.bytes.data() + (i<<2), offsets[i] - col.offsetBase());
       344        ok = append(body, codecs, rebased.bytes);
       345          } else ok = append(body, codecs, values);
       346          if (ok.is<ZeException>()) return ok;
       347          return append(body, codecs, col.payload());
       348        }
       349        case ZfFieldTC::Bool: {
       350          auto packed = allocate(Heap::IPC, count);
       351          if (count) memset(packed.bytes.data(), 0, count);
       352          for (uint64_t i = 0; i < rows; ++i)
       353        if (values[i] == 1) setBit(packed.bytes, i);
       354          return append(body, codecs, packed.bytes);
       355        }
       356        case ZfFieldTC::Time: {
       357          auto out = allocate(Heap::IPC, rows<<3);
       358          auto times = col.values<ZuTime>();
       359          for (uint64_t i = 0; i < rows; ++i) {
       360        const auto &time = times[i];
       361        int128_t ns = *time ? int128_t(time.sec())*nanos[0] + time.nsec() : 0;
       362        if (ns < INT64_MIN || ns > INT64_MAX)
       363          return error(Error::Overflow, "IPC timestamp", "nanosecond range", i);
       364        Zfb::write<int64_t>(out.bytes.data() + (i<<3), ns);
       365          }
       366          return append(body, codecs, out.bytes);
       367        }
       368        default: return append(body, codecs, values);
       369      }
       370    }
       371
       372    } // Zarrow
       293    Result<> Writer::write(RecordBatch batch, DoneFn done)
       294    {
       295      auto schema = batch.schema();
       296      if (m_active || m_closed || !m_schema || !schema || !matches(*m_schema, *schema) ||
       297          batch.borrowed() || batch.rows() > INT64_MAX)
       298        return error(Error::Invalid, "IPC writer", "batch ownership, schema or writer state");
       299      Frames frames;
       300      Dicts changes;
       301      Wire::Blocks dictBlocks, recBlocks;
       302      uint64_t offset = m_offset;
       303      Wire::Body body;
       304      body.codec = m_codec;
       305      int64_t id = 0;
       306      for (const auto &col : batch.columns()) {
       307        auto key = id++;
       308        if (col.dictionary()) {
       309          auto current = col.labels();
       310          auto base = find(m_dicts, key);
       311          if (!current && !base) {
       312        auto empty = Array::copy(ZuSpan<const ZuCSpan>{});
       313        if (empty.is<ZeException>()) return empty.p<ZeException>();
       314        auto made = Dictionary::make(ZuMv(empty.p<Array>()), schema->fields()[key].ordered);
       315        if (made.is<ZeException>()) return made.p<ZeException>();
       316        current = ZuMv(made.p<DictionaryRef>());
       317          }
       318          if (current && current.ptr() != base.ptr()) {
       319        const auto &labels = current->labels();
       320        uint64_t first = 0;
       321        bool delta = false;
       322        if (base && labels.rows() >= base->labels().rows()) {
       323          const auto &old = base->labels();
       324          while (first < old.rows() && old.bytes(first) == labels.bytes(first)) ++first;
       325          delta = first == old.rows();
       326        }
       327        if (base && !delta && m_file)
       328          return error(Error::Invalid, "IPC file writer", "dictionary replacement", key);
       329        if (!delta || first != labels.rows()) {
       330          if (!delta) first = 0;
       331          auto sliced = labels.slice(first, labels.rows() - first);
       332          if (sliced.is<ZeException>()) return sliced.p<ZeException>();
       333          Wire::Body dict;
       334          dict.codec = m_codec;
       335          const auto &suffix = sliced.p<Array>();
       336          auto ok = encode(dict, m_codecs, suffix);
       337          if (ok.is<ZeException>()) return ok;
       338          auto frame = Wire::batchFrame(dict, suffix.rows(), true, key, delta);
       339          if (frame.is<ZeException>()) return frame.p<ZeException>();
       340          ok = block(frames, dictBlocks, offset, ZuMv(frame.p<Buffer>()));
       341          if (ok.is<ZeException>()) return ok;
       342        }
       343        changes.push(DictEntry{key, ZuMv(current)});
       344          }
       345        }
       346        auto ok = encode(body, m_codecs, col);
       347        if (ok.is<ZeException>()) return ok;
       348      }
       349      auto frame = Wire::batchFrame(body, batch.rows(), false, 0, false);
       350      if (frame.is<ZeException>()) return frame.p<ZeException>();
       351      auto ok = block(frames, recBlocks, offset, ZuMv(frame.p<Buffer>()));
       352      if (ok.is<ZeException>()) return ok;
       353      for (auto &change : changes) {
       354        bool found = false;
       355        for (auto &entry : m_dicts) if (entry.id == change.id) {
       356          entry = ZuMv(change);
       357          found = true;
       358          break;
       359        }
       360        if (!found) m_dicts.push(ZuMv(change));
       361      }
       362      if (dictBlocks.length()) m_dictBlocks.append(dictBlocks.data(), dictBlocks.length());
       363      if (recBlocks.length()) m_recBlocks.append(recBlocks.data(), recBlocks.length());
       364      m_offset = offset;
       365      return submit(ZuMv(frames), ZuMv(batch), ZuMv(done));
       366    }
       367
       368    Result<> Writer::finish(DoneFn done)
       369    {
       370      if (!m_schema || m_active || m_closed)
       371        return error(Error::Invalid, "IPC writer", "finishing state");
       372      Frames frames;
       117      auto index = timeIndex(*this);
       118      if (index == NoSeries || !*time) {
       119        fn(0, readError("invalid dataframe time index or key"));
       120        return;
       121      }
       122      const auto &info = seriesList()[index];
       123      SeriesValue key;
       124      if (!timeKey(info, time, key)) {
       125        auto end = seriesEnd(info);
       126        fn(end, end);
       127        return;
       128      }
       129      locate(index, ZuMv(key), ZuMv(fn));
       130    }
       131
       132    void DirectSelection::init(const DataFrame &frame, ZuSpan<const ReadSeries> selection)
       133    {
       134      const auto &list = frame.seriesList();
       135      auto direct = [&list](SeriesIndex i) {
       136        return list[i].series.cdispatch([](auto, const auto &series) {
       137          using Series = typename ZuDecay<decltype(series)>::T;
       138          return bool(Series::Direct);
       139        });
       140      };
       141      for (const auto &entry : selection)
       142        if (direct(entry.p<0>())) {
       143          m_entries.length(selection.length(), false);
       144          break;
       145        }
       146      if (!m_entries) return;
       147      using Slots = ZtArray<unsigned, ZtArrayHeapID<"Zdf.Read.DirectSlots">>;
       148      auto slots = ZtScratch(Slots, list.length());
       149      slots.length(list.length(), false);
       150      for (auto &slot : slots) slot = NoSeries;
       151      for (unsigned i = 0; i < selection.length(); ++i) {
       152        const auto &entry = selection[i];
       153        if (!direct(entry.p<0>())) {
       154          m_entries[i] = {i, NoSeries};
       155          continue;
       156        }
       157        auto &first = slots[entry.p<0>()];
       158        if (first == NoSeries) {
       159          first = i;
       160          m_entries[i] = {i, m_runs++};
       161        } else {
       162          m_entries[i] = m_entries[first];
       163        }
       164      }
       165    }
       166
       167    struct ReadJoin : public ZmHeap<ReadJoin>, public ZmObject {
       168    friend inline ZuStringT<"Zdf.ReadJoin"> ZmHeapID(ReadJoin *);
       169
       170      ZmRef<const DataFrame>    frame;
       171      ReadDoneFn            fn;
       172      Event                error;
       173      ReadRange            range;
       174      uint64_t            pending;
       175      struct Copy {
       176        SeriesBuffer          source;
       177        SeriesBuffer          dest;
       178      };
       179      using Copies = ZtArray<Copy, ZtArrayHeapID<"Zdf.Read.Copies">>;
       180      Copies            copies;
       181      DeliveryRuns            pins;
       182      DeliveryRuns            *receiver;
       183
       184      ReadJoin(
       185        const DataFrame *frame_, ReadDoneFn fn_, ReadRange range_,
       186        uint64_t pending_, DeliveryRuns *receiver_)
       187      :
       188        frame{frame_}, fn{ZuMv(fn_)}, range{range_}, pending{pending_}, receiver{receiver_}
       189      { }
       190
       191      void complete() {
       192        if (--pending) return;
       193        if (!error && !receiver && !pins.valid())
       194          error = readError("dataframe read block save aborted");
       195        if (error) {
       196          pins.clear();
       197          fn(ZuMv(error));
       198          return;
       199        }
       200        for (const auto &copy : copies)
       201          copy.source.cdispatch([&copy, count = range.filled](auto, auto src) {
       202        auto dest = copy.dest.p<decltype(src)>();
       203        if (src.data() == dest.data()) return;
       204        for (Offset i = 0; i < count; ++i) dest[i] = src[i];
       205          });
       206        // Replay may deliver after this completion returns.
       207        if (receiver) *receiver = ZuMv(pins);
       208        fn(range);
       209        pins.clear();
       210      }
       211
       388      for (const auto &entry : selection) {
       389        auto n = entry.p<1>().cdispatch([](auto, auto span) { return span.length(); });
       390        if (!n) return;
       391        if (n < m_capacity) m_capacity = n;
       392      }
       393      m_selection = Selection{selection};
       394      m_valid = true;
       395    }
       396
       397    FollowCtrl::~FollowCtrl() = default;
       398
       399    void FollowCtrl::pause() {
       400      if (m_frame) ZmAssert(m_frame->invoked());
       401      m_paused = true;
       402    }
       403
       404    void FollowCtrl::resume() {
       405      if (!m_frame) return;
       406      ZmAssert(m_frame->invoked());
       407      ZmRef<FollowCtrl> hold{this};
       408      m_paused = false;
       409      pump();
       410    }
       411
       412    void FollowCtrl::seek(Offset first) {
       413      if (!m_frame) return;
       414      ZmAssert(m_frame->invoked());
       415      ZmRef<FollowCtrl> hold{this};
       416      m_index = NoSeries;
       417      m_impossible = false;
       418      m_next = first == MaxOffset && m_valid ? end() : first;
       419      discard();
       420      m_repositioned = m_pending;
       421      pump();
       422    }
       423
       424    Offset FollowCtrl::stop(StopFn fn) {
       425      ZmRef<FollowCtrl> hold{this};
       426      if (m_frame) ZmAssert(m_frame->invoked());
       427      if (fn) m_stopFn = ZuMv(fn);
       455      if (!m_stopped || m_pending || m_delivering) return;
       456      auto frame = ZuMv(m_frame);
       457      m_selection.null();
       458      m_buffers.null();
       459      m_deliver = {};
       460      m_batch = {};
       461      m_caughtUpFn = {};
       462      m_error = {};
       463      if (auto fn = ZuMv(m_stopFn)) fn();
       464    }
       465
       466    void FollowCtrl::fail(ZeException error) {
       467      auto fn = ZuMv(m_error);
       468      stop();
       469      if (fn) fn(ZuMv(error));
       470    }
       471
       472    void FollowCtrl::notify() {
       473      if (!m_frame) return;
       474      ZmAssert(m_frame->invoked());
       475      if (m_frame->m_writing) return;
       476      if (m_delivering) {
       477        m_notified = true;
       478        return;
       479      }
       480      ZmRef<FollowCtrl> hold{this};
       481      pump();
       482    }
       483
       484    void FollowCtrl::start() {
       485      if (m_stopped) return;
       486      auto &frame = *m_frame;
       487      ZmAssert(frame.invoked());
       488      const auto &list = frame.seriesList();
       489      if (!frame.opened()) { fail(frame.reopenError()); return; }
       490      if (!m_valid) {
       491        fail(readError("invalid dataframe follow selection or callback"));
       492        return;
       493      }
       494      if (m_batch) m_buffers.initCursors(m_selection.length());
       495      else m_buffers.init(m_selection, [&list](SeriesIndex i) { return list[i].valueType(); });
       496      m_direct.init(frame, m_selection);
       497      m_pins.init(m_direct.runs());
       498
       499      ref(); // the active list holds a reference until stop
       500      m_linked = true;
       501      m_nextReader = frame.m_readers;
       502      if (m_nextReader) m_nextReader->m_prev = this;
       503      frame.m_readers = this;
       504
       505      m_started = true;
       506      pump();
       507    }
       508
       509    Offset FollowCtrl::end() const {
       510      const auto &list = m_frame->seriesList();
       511      auto end = m_index == NoSeries ? MaxOffset : seriesEnd(list[m_index]);
       512      for (const auto &entry : m_selection)
       513        if (auto offset = seriesEnd(list[entry.p<0>()]); offset < end) end = offset;
       514      return end;
       515    }
       516
       517    void FollowCtrl::locate() {
       518      const auto &info = m_frame->seriesList()[m_index];
       519      m_searchEnd = info.end();
       520      m_pending = true;
       521      locateSeries(info, m_next, m_searchEnd, m_key,
       522        {ZmRef<FollowCtrl>{this}, ZmFnPtr<&FollowCtrl::located>{}});
       523    }
       524
       525    void FollowCtrl::located(Offset, LocateResult result) {
       526      m_pending = false;
       527      if (m_stopped) {
       528        settle();
       529        return;
       530      }
       531      if (m_repositioned) {
       532        m_repositioned = false;
       533        pump();
       534        return;
       535      }
       536      if (result.type()) {
       537        fail(ZuMv(result.p<1>()));
       538        return;
       539      }
       540      m_next = result.p<0>();
       541      m_matched = m_next != m_searchEnd;
       542      pump();
       543    }
       544
       545    void FollowCtrl::load(Offset first, Offset count) {
       546      m_pending = true;
       547      m_base = first;
       548      m_limit = first + count;
       549      ReadJoin::read(*m_frame, first, m_limit, m_selection,
       550        {ZmRef<FollowCtrl>{this}, ZmFnPtr<&FollowCtrl::loaded>{}}, &m_buffers, &m_pins, &m_direct);
       551    }
       552
       553    void FollowCtrl::loaded(ReadResult result) {
       554      m_pending = false;
       555      if (m_stopped) {
       556        discard();
       557        settle();
    zdf/src/ZdfSeries.hh-1641-    if (!canWrite()) return false;
    zdf/src/ZdfSeries.hh-1642-    if constexpr (Decimal) {
    zdf/src/ZdfSeries.hh-1643-      if (ZuUnlikely(m_timeSeries ?
    zdf/src/ZdfSeries.hh-1644-      !validTimeOffset(value) : *value && !ZuDecimal::valid(value.value))) {
    zdf/src/ZdfSeries.hh-1645-    ZmRef<Writer> hold{writer};
    zdf/src/ZdfSeries.hh:1646:    hold->fail(error(m_timeSeries ? "timestamp out of range" : "decimal out of range",
    zdf/src/ZdfSeries.hh-1647-      count()));
    zdf/src/ZdfSeries.hh-1648-    return false;
    zdf/src/ZdfSeries.hh-1649-      }
    zdf/src/ZdfSeries.hh-1650-    }
    zdf/src/ZdfSeries.hh-1651-    return wrote(writer, write_(writer, value));
    --
    zdf/src/ZdfSeries.hh-2034-
    zdf/src/ZdfSeries.hh-2035-  static ZuDecimal decimalOffset(int64_t offset) {
    zdf/src/ZdfSeries.hh-2036-    return ZuDecimal{ZuDecimal::Unscaled{int128_t(offset) * NanoScale}};
    zdf/src/ZdfSeries.hh-2037-  }
    zdf/src/ZdfSeries.hh-2038-
    zdf/src/ZdfSeries.hh:2039:  ZuTime time(ZuDecimal offset) const {
    zdf/src/ZdfSeries.hh-2040-    if (ZuUnlikely(!validTimeOffset(offset))) return {};
    zdf/src/ZdfSeries.hh-2041-    return time(int64_t(offset.value / NanoScale));
    zdf/src/ZdfSeries.hh-2042-  }
    zdf/src/ZdfSeries.hh-2043-
    zdf/src/ZdfSeries.hh:2044:  ZuTime time(int64_t offset) const {
    zdf/src/ZdfSeries.hh-2045-    return ZuTime{offset / NanoScale, offset % NanoScale} + m_epoch;
    zdf/src/ZdfSeries.hh-2046-  }
    zdf/src/ZdfSeries.hh-2047-
    zdf/src/ZdfSeries.hh-2048-private:
    zdf/src/ZdfSeries.hh-2049-  ZuTime        m_epoch;
    --
    zdf/src/Zdf.cc-166-      case TC::Float:
    zdf/src/Zdf.cc-167-    if (delta || delta2) return fieldError(field->id, "invalid floating-point codec");
    zdf/src/Zdf.cc-168-    info.codec = Codec::Float;
    zdf/src/Zdf.cc-169-    break;
    zdf/src/Zdf.cc-170-      case TC::Time:
    zdf/src/Zdf.cc:171:    if (delta2) return fieldError(field->id, "invalid time codec");
    zdf/src/Zdf.cc-172-    info.codec = Codec::Time;
    zdf/src/Zdf.cc-173-    info.primary = props & Prop::Index();
    zdf/src/Zdf.cc-174-    if (info.primary && haveTime)
    zdf/src/Zdf.cc:175:      return fieldError(field->id, "duplicate primary timestamp");
    zdf/src/Zdf.cc-176-    haveTime |= info.primary;
    zdf/src/Zdf.cc-177-    break;
    zdf/src/Zdf.cc-178-      default:
    zdf/src/Zdf.cc-179-    return fieldError(field->id, "unsupported series type");
    zdf/src/Zdf.cc-180-    }
    --
    zdf/src/Zdf.cc-333-{
    zdf/src/Zdf.cc-334-  ZmAssert(invoked());
    zdf/src/Zdf.cc-335-  if (!opened()) { error(reopenError()); return true; }
    zdf/src/Zdf.cc-336-  if (m_writing) return false;
    zdf/src/Zdf.cc-337-  if (bool(provider) != (time != NoSeries)) {
    zdf/src/Zdf.cc:338:    error(ZeEXCEPT(Error, "Zdf", "invalid external timestamp provider"));
    zdf/src/Zdf.cc-339-    return true;
    zdf/src/Zdf.cc-340-  }
    zdf/src/Zdf.cc-341-  Mapping map{this, schema, true, time};
    zdf/src/Zdf.cc-342-  if (map.m_error) { error(ZuMv(map.m_error)); return true; }
    zdf/src/Zdf.cc-343-  const auto offset = count();
    --
    zdf/src/Zdf.cc-597-    SeriesValue value;
    zdf/src/Zdf.cc-598-    if (info.codec == DataFrame::Codec::Time) {
    zdf/src/Zdf.cc-599-      auto time = f.field ? f.field->get.get<TC::Time>(tuple, f.slot) : external;
    zdf/src/Zdf.cc-600-      int64_t nsec;
    zdf/src/Zdf.cc-601-      if (!info.series.p<ZmRef<TimeSeries>>()->timeOffset(time, nsec))
    zdf/src/Zdf.cc:602:    return fieldError(info.field->id, "invalid timestamp offset");
    zdf/src/Zdf.cc-603-      value = TimeSeries::decimalOffset(nsec);
    zdf/src/Zdf.cc-604-    } else if (f.field->type->code == TC::UInt128) {
    zdf/src/Zdf.cc-605-      auto raw = f.field->get.get<TC::UInt128>(tuple, f.slot);
    zdf/src/Zdf.cc-606-      if (raw == ZuCmp<uint128_t>::null()) value = ZuCmp<int128_t>::null();
    zdf/src/Zdf.cc-607-      else if (raw <= uint128_t(ZuCmp<int128_t>::maximum())) value = int128_t(raw);
    --
    zdf/src/Zdf.cc-965-    const auto &info = m_df->seriesList()[inputs[i].p<0>()];
    zdf/src/Zdf.cc-966-    auto value = ReadBatch::value(inputs[i], pos, live);
    zdf/src/Zdf.cc-967-    ZuTime time;
    zdf/src/Zdf.cc-968-    if (info.codec == DataFrame::Codec::Time && *value.p<ZuDecimal>()) {
    zdf/src/Zdf.cc-969-      time = info.series.p<ZmRef<TimeSeries>>()->time(value.p<ZuDecimal>());
    zdf/src/Zdf.cc:970:      if (!*time) return fieldError(info.field->id, "invalid timestamp offset");
    zdf/src/Zdf.cc-971-    }
    zdf/src/Zdf.cc-972-    if (!field.field) external = time;
    zdf/src/Zdf.cc-973-    else if (!field.set(field, object, ZuMv(value), time))
    zdf/src/Zdf.cc-974-      return fieldError(field.field->id, "integer value outside the projected field range");
    zdf/src/Zdf.cc-975-  }
    121:unsigned width(int type)
    171:    if ((!width(field.type) && !variable(field.type)) ||
    211:Result<Array> Array::fixed(int type, uint64_t rows, Buffer values)
    213:  unsigned size = width(type);
    221:      if (data[i] > 1 && data[i] != ZuCmp<uint8_t>::null())
    286:Result<Array> Array::copy(int type, ZuSpan<const ZuBSpan> values)
    291:Result<Array> Array::copy(ZuSpan<const ZuCSpan> values)
    296:Result<Array> Array::indices(uint64_t rows, Buffer codes, DictionaryRef labels)
    304:    if (ZuCmp<int32_t>::null(code)) continue;
    306:    labels->labels().null(code))
    325:bool Array::null(uint64_t row) const
    328:  if (m_dict) return ZuCmp<int32_t>::null(values<int32_t>()[row]);
    336:    else return ZuCmp<T>::null(v);
    345:    if (ZuCmp<int32_t>::null(code)) return {};
    365:    unsigned size = m_dict ? sizeof(int32_t) : width(m_type);
    399:Result<RecordBatch> RecordBatch::make(SchemaRef schema, uint64_t rows, Columns columns)
    439:void RecordBatch::own()
    # ClickHouse
    
    **Medium feasibility for one HTTP analytics workload.** The official JavaScript client can send rows and receive query results as `JSONEachRow`. This gives Z an end-to-end target using HTTP, one predeclared event table a
    
    ## Customer interfaces and migration
    
    - **Feed.** HTTP and native clients submit inserts and then send encoded rows or blocks. A deployment may also consume Kafka through a table engine or connector. For that path, identify who owns the consumer group, offse
    - **Query.** Native and HTTP interfaces accept SQL and can deliver one query's result in blocks. Configured HTTP handlers can also expose a fixed parameterized query at a named URL. Its callers depend on the path, parame
    - **Migration.** Capture table, view and materialized-view definitions. Export typed partitions or time ranges as Native or Parquet, map types to Zdf and reconcile per-partition row counts and aggregates. For a Kafka-fed
    
    ## First client workflow
    
    Model an ordinary, single-node MergeTree table with numeric `ts_ms Int64`, `device_id Int32` and `value Float64`. Configure synchronous inserts and disable insert deduplication for this workload. Accept the driver's HTTP
    
    Use Zhttp for the exchange, ZfJSON for the declared row shape and one Zdf frame with a locally generated primary write time and the three SQL columns. Scan the visible offsets, filter on `device_id` and the supplied `ts_
    
    ## Where the effort grows
    
    - **Inserts and reads.** MergeTree sorts rows within data parts and merges parts. A late block can be accepted and later read in key order. In the Zdf layout a late block appends at the tail. An index on `(device_id, ts_
    - **Types and SQL.** A wider workload requires `DateTime64` scales and zones, `Nullable`, strings, full-width unsigned numbers, arrays, casts and aggregation rules. BI tools may query `system.tables` and `system.columns`
    - **Native clients.** Revision-dependent Hello and Query packets, typed columnar Data blocks, compression, exceptions, progress, cancellation and end-of-stream framing require codecs and a session state machine. Native-f
    
    ## Interoperability decision
    
    Run the same `@clickhouse/client` insert and query against the reference table and Z, including an empty range, duplicate rows, a 64-bit timestamp above JavaScript's safe integer limit supplied as a decimal string, and a
    # QuestDB
    
    **High feasibility for fixed-table ingestion, including late trades, followed by a small HTTP query.** An official QuestDB sender can emit text InfluxDB Line Protocol (ILP) over HTTP. A reader can retrieve rows with thei
    
    ## Customer interfaces and migration
    
    - **Feed.** Inventory the sender's protocol and version. Text ILP over HTTP, legacy ILP/TCP, and QWP binary ingress have different framing and delivery behavior. Current QWP documents WebSocket ingress and UDP ingestion.
    - **Query.** Clients can pull SQL over PGWire or HTTP. QWP WebSocket egress streams the results of a submitted SQL query. Test its result batches and completion separately from any application-level subscription that pro
    - **Migration.** Export by partition or event-time range through CSV or Parquet. Record designated timestamp and precision, symbol columns, partitioning and deduplication keys alongside the exported values. Preserve thos
    
    ## First client workflow
    
    Predeclare a table with a designated timestamp, a ticker of type `SYMBOL` and a double price. Use a QuestDB sender configured for HTTP and `protocol_version=1` to write a single-table batch using `POST /write`. Append ea
    
    Serve a URL-encoded HTTP query such as `SELECT ts, ticker, price FROM trades WHERE ts >= '2025-01-01' AND ts < '2025-01-02' ORDER BY ts`. Use the route for the chosen peer release. Current REST documentation calls it `GE
    
    ## Storage fit and semantic differences from InfluxDB
    
    Map the ticker through a persistent, reversible symbol dictionary to a numeric Zdf column. Store price as a double and designated time `ts` as a secondary field. On the owning shard, `DataFrame<O, true>` with `write(row)
    
    QuestDB normally accepts out-of-order writes and merges them into designated-time order. Equal timestamps alone do not identify a duplicate row. With deduplication enabled, the configured upsert keys, which include desig
    
    ## Broader compatibility and proof
    
    PGWire requires driver startup, type metadata and prepared-statement behavior. ILP/TCP has different acknowledgment behavior from HTTP. SQL workloads using `SAMPLE BY`, `LATEST ON` and `ASOF JOIN` require time alignment,
    
    Run the pinned sender and identical REST reads against QuestDB and Z. Use multiple symbols, two rows sharing a timestamp, and timestamps either side of a microsecond boundary. Compare the flushed batch, timestamp strings
    ✓ • 0ms

## Assistant

The current APIs are asymmetric. `zdf` reads and follows batches into caller-provided buffers, while its dataframe writer accepts one tuple at a time. I also found an earlier `zdf_arrow` proposal. I’ll check its ownership and conversion assumptions against the implemented writer.

## Activity

    $ nl -ba zarrow/src/Zarrow.cc | sed -n '117,141p;208,231p;260,348p;388,457p'; nl -ba zdf/src/ZdfRead.cc | sed -n '216,316p;578,735p'; nl -ba zdf/src/ZdfSeries.hh | sed -n '2001,2046p'; nl -ba zarrow/src/ZarrowStream.cc | sed -n '259,298p;385,437p'; cat arc/zdf/002_compat/{influxdb,timescaledb,victoriametrics,kdb}.md | cut -c1-150; head -55 docs/testing.md; rg -n 'df_arrow|ZdfArrow|zdf_arrow' --glob '!arc/**' --glob '!build/**' | head -48; ls -a arc/zdf_cuda/000_init; ls -a zdf/src
       117        default: return decltype(fn.template operator()<int8_t>()){};
       118      }
       119    }
       120
       121    unsigned width(int type)
       122    {
       123      return fixedType(type, []<typename T>() -> unsigned { return sizeof(T); });
       124    }
       125
       126    unsigned alignment(int type)
       127    {
       128      return fixedType(type, []<typename T>() -> unsigned { return alignof(T); });
       129    }
       130
       131    bool utf8(ZuBSpan bytes)
       132    {
       133      static constexpr unsigned minimum[] = {0, 0, 0x80, 0x800, 0x10000};
       134      const auto end = bytes.length();
       135      for (uint64_t i = 0; i < end;) {
       136        auto data = bytes.data() + i;
       137        uint32_t point;
       138        unsigned n = ZuUTF8::in(data, end - i, point);
       139        if (!n || point < minimum[n] || point > 0x10ffff ||
       140        (point >= 0xd800 && point <= 0xdfff)) return false;
       141        for (unsigned j = 1; j < n; ++j)
       208      return SchemaRef{schema};
       209    }
       210
       211    Result<Array> Array::fixed(int type, uint64_t rows, Buffer values)
       212    {
       213      unsigned size = width(type);
       214      auto data = values.bytes();
       215      if (!size) return error(Error::Unsupported, "array", "fixed type");
       216      if (rows > SIZE_MAX/size || data.length() != rows*size ||
       217          (rows && uintptr_t(data.data())%alignment(type)))
       218        return error(Error::Invalid, "array", "fixed buffer extent or alignment");
       219      if (type == ZfFieldTC::Bool)
       220        for (uint64_t i = 0; i < rows; ++i)
       221          if (data[i] > 1 && data[i] != ZuCmp<uint8_t>::null())
       222        return error(Error::Invalid, "array", "boolean value", i);
       223      if (type == ZfFieldTC::Decimal) {
       224        auto decimal = reinterpret_cast<const ZuDecimal *>(data.data());
       225        for (uint64_t i = 0; i < rows; ++i)
       226          if (*decimal[i] && !ZuDecimal::valid(decimal[i].value))
       227        return error(Error::Overflow, "array", "decimal coefficient", i);
       228      } else if (type == ZfFieldTC::Time) {
       229        auto times = reinterpret_cast<const ZuTime *>(data.data());
       230        for (uint64_t i = 0; i < rows; ++i)
       231          if (*times[i] && (times[i].nsec() < 0 || times[i].nsec() >= 1000000000))
       260    }
       261
       262    template <typename T> static Result<Array> copyVariable(int type, ZuSpan<const T> values)
       263    {
       264      if (!variable(type)) return error(Error::Unsupported, "array", "variable type");
       265      if (values.length() >= SIZE_MAX/sizeof(int32_t))
       266        return error(Error::Overflow, "array", "offset count");
       267      uint64_t length = 0;
       268      for (const auto &value : values) {
       269        if (value.length() > INT32_MAX - length)
       270          return error(Error::Overflow, "array", "payload size", &value - values.data());
       271        length += value.length();
       272      }
       273      auto offsets = allocate(Heap::Batch, (values.length() + 1)<<2);
       274      auto payload = allocate(Heap::Batch, length);
       275      auto off = reinterpret_cast<int32_t *>(offsets.bytes.data());
       276      off[0] = 0;
       277      uint64_t i = 0;
       278      for (const auto &value : values) {
       279        if (value) memcpy(payload.bytes.data() + off[i], value.data(), value.length());
       280        off[i + 1] = off[i] + value.length();
       281        ++i;
       282      }
       283      return Array::variable(type, values.length(), offsets.view(), payload.view());
       284    }
       285
       286    Result<Array> Array::copy(int type, ZuSpan<const ZuBSpan> values)
       287    {
       288      return copyVariable(type, values);
       289    }
       290
       291    Result<Array> Array::copy(ZuSpan<const ZuCSpan> values)
       292    {
       293      return copyVariable(ZfFieldTC::String, values);
       294    }
       295
       296    Result<Array> Array::indices(uint64_t rows, Buffer codes, DictionaryRef labels)
       297    {
       298      auto result = fixed(ZfFieldTC::Int32, rows, ZuMv(codes));
       299      if (result.is<ZeException>()) return result.p<ZeException>();
       300      auto array = ZuMv(result.p<Array>());
       301      auto values = array.values<int32_t>();
       302      for (uint64_t i = 0; i < rows; ++i) {
       303        int32_t code = values[i];
       304        if (ZuCmp<int32_t>::null(code)) continue;
       305        if (!labels || code < 0 || uint64_t(code) >= labels->labels().rows() ||
       306        labels->labels().null(code))
       307          return error(Error::Invalid, "dictionary array", "code or label", i);
       308      }
       309      array.m_type = ZfFieldTC::String;
       310      array.m_labels = ZuMv(labels);
       311      array.m_dict = true;
       312      return array;
       313    }
       314
       315    DictionaryRef Array::labels() const
       316    {
       317      return DictionaryRef{static_cast<const Dictionary *>(m_labels.ptr())};
       318    }
       319
       320    bool Array::borrowed() const
       321    {
       322      return m_values.borrowed() || m_payload.borrowed();
       323    }
       324
       325    bool Array::null(uint64_t row) const
       326    {
       327      if (row >= m_rows) return true;
       328      if (m_dict) return ZuCmp<int32_t>::null(values<int32_t>()[row]);
       329      if (Zarrow::variable(m_type)) {
       330        auto off = values<int32_t>();
       331        return off[row] == off[row + 1];
       332      }
       333      return fixedType(m_type, [data = values(), row]<typename T>() {
       334        const auto &v = reinterpret_cast<const T *>(data.data())[row];
       335        if constexpr (ZuIsSame<T, ZuTime>{} || ZuIsSame<T, ZuDecimal>{}) return !*v;
       336        else return ZuCmp<T>::null(v);
       337      });
       338    }
       339
       340    ZuBSpan Array::bytes(uint64_t row) const
       341    {
       342      if (row >= m_rows) return {};
       343      if (m_dict) {
       344        int32_t code = values<int32_t>()[row];
       345        if (ZuCmp<int32_t>::null(code)) return {};
       346        return static_cast<const Dictionary *>(m_labels.ptr())->labels().bytes(code);
       347      }
       348      if (!Zarrow::variable(m_type)) return {};
       388    }
       389
       390    Result<DictionaryRef> Dictionary::make(Array labels, bool ordered)
       391    {
       392      if (labels.type() != ZfFieldTC::String || labels.dictionary() ||
       393          labels.rows() > INT32_MAX)
       394        return error(Error::Invalid, "dictionary", "label layout");
       395      labels.own(Heap::Dictionary);
       396      return DictionaryRef{new Dictionary{ZuMv(labels), ordered}};
       397    }
       398
       399    Result<RecordBatch> RecordBatch::make(SchemaRef schema, uint64_t rows, Columns columns)
       400    {
       401      if (!schema || schema->fields().length() != columns.length())
       402        return error(Error::Invalid, "record batch", "schema or column count");
       403      auto fields = schema->fields();
       404      for (uint64_t i = 0; i < fields.length(); ++i) {
       405        const auto &col = columns[i];
       406        const auto &field = fields[i];
       407        if (field.type != col.type() || col.rows() != rows ||
       408        field.dictionary != col.dictionary())
       409          return error(Error::Invalid, "record batch", "column layout", i);
       410        if (col.dictionary()) {
       411          auto labels = col.labels();
       412          if (labels && labels->ordered() != field.ordered)
       413        return error(Error::Invalid, "record batch", "dictionary ordering", i);
       414        }
       415      }
       416      return RecordBatch{ZuMv(schema), rows, ZuMv(columns)};
       417    }
       418
       419    Result<RecordBatch> RecordBatch::slice(uint64_t first, uint64_t count) const
       420    {
       421      if (!m_schema || !range(m_rows, first, count))
       422        return error(Error::Invalid, "record batch slice", "row range", first);
       423      Columns columns;
       424      columns.size(m_columns.length());
       425      for (const auto &col : m_columns) {
       426        auto slice = col.slice(first, count);
       427        if (slice.is<ZeException>()) return slice.p<ZeException>();
       428        columns.push(ZuMv(slice.p<Array>()));
       429      }
       430      return RecordBatch{m_schema, count, ZuMv(columns)};
       431    }
       432
       433    bool RecordBatch::borrowed() const
       434    {
       435      for (const auto &col : m_columns) if (col.borrowed()) return true;
       436      return false;
       437    }
       438
       439    void RecordBatch::own()
       440    {
       441      if (!borrowed()) return;
       442      using Ranges = ZtArray<Buffer *, BatchHeap>;
       443      auto ranges = ZtScratch(Ranges, m_columns.length()<<1);
       444      for (auto &col : m_columns) col.borrowedRanges([&ranges](Buffer &buffer) {
       445        ranges.push(&buffer);
       446      });
       447      auto start = [](const Buffer *buffer) { return uintptr_t(buffer->bytes().data()); };
       448      ZuSort(ranges.data(), ranges.length(), [start](const Buffer *a, const Buffer *b) {
       449        return ZuCmp<uintptr_t>::cmp(start(a), start(b));
       450      });
       451      uint64_t first = 0;
       452      while (first < ranges.length()) {
       453        auto address = start(ranges[first]);
       454        auto end = address + ranges[first]->bytes().length();
       455        uint64_t next = first + 1;
       456        while (next < ranges.length() && start(ranges[next]) < end) {
       457          auto upper = start(ranges[next]) + ranges[next]->bytes().length();
       216          const auto &actual = result.p<0>();
       217          if (!error && (actual.filled != count || actual.next != next))
       218        error = ZeEXCEPT(Error, "Zdf", ([
       219          key = ZeString{frame->m_encodedKey}, first = range.next - range.filled
       220        ](auto &s) { s << key << " projected read changed range at offset " << first; }));
       221        }
       222        complete();
       223      }
       224
       225      static void read(
       226        const DataFrame &frame, Offset first, Offset end,
       227        ZuSpan<const ReadSeries> selection, ReadDoneFn fn,
       228        ReadBatch *batch = nullptr, DeliveryRuns *receiver = nullptr,
       229        const DirectSelection *bindings = nullptr);
       230    };
       231
       232    void ReadJoin::read(
       233      const DataFrame &frame, Offset first, Offset end,
       234      ZuSpan<const ReadSeries> selection, ReadDoneFn fn,
       235      ReadBatch *batch, DeliveryRuns *receiver, const DirectSelection *bindings)
       236    {
       237      if (!frame.opened()) { fn(frame.reopenError()); return; }
       238      auto head = Offset{0};
       239      auto capacity = MaxOffset;
       240      const auto &list = frame.seriesList();
       241      for (const auto &entry : selection) {
       242        const auto &info = list[entry.p<0>()];
       243        if (auto offset = retained(info); offset > head) head = offset;
       244        if (auto offset = seriesEnd(info); offset < end) end = offset;
       245        auto length = entry.p<1>().cdispatch(
       246          [](auto, auto span) -> Offset { return span.length(); });
       247        if (length < capacity) capacity = length;
       248      }
       249      if (first == MaxOffset) first = end;
       250      else if (first < head) first = head;
       251      auto count = first < end ? end - first : 0;
       252      if (capacity < count) count = capacity;
       253      if (!count) {
       254        fn(ReadRange{0, first});
       255        return;
       256      }
       257
       258      DirectSelection local;
       259      if (!bindings) {
       260        local.init(frame, selection);
       261        bindings = &local;
       262      }
       263      ZmRef<ReadJoin> join = new ReadJoin{
       264        &frame, ZuMv(fn), {count, first + count}, selection.length() + 1, receiver
       265      };
       266      if (*bindings) join->pins.init(bindings->runs());
       267      for (unsigned i = 0; i < selection.length(); ++i) {
       268        const auto &entry = selection[i];
       269        if (*bindings && bindings->primary(i) != i) {
       270          join->copies.push(Copy{selection[bindings->primary(i)].p<1>(), entry.p<1>()});
       271          join->complete();
       272          continue;
       273        }
       274        const auto &info = list[entry.p<0>()];
       275        info.series.cdispatch([
       276          &info, &entry, &join, first, count, batch, bindings, i
       277        ](auto, const auto &series) {
       278          using Series = typename ZuDecay<decltype(series)>::T;
       279          using Value = typename Series::Value;
       280          auto dest = entry.p<1>().p<ZuSpan<Value>>();
       281          Offset prefix = first < info.start ? info.start - first : 0;
       282          if (prefix > count) prefix = count;
       283          for (Offset i = 0; i < prefix; ++i)
       284        dest[i] = ZuCmp<Value>::null();
       285          if (prefix == count) {
       286        join->complete();
       287        return;
       288          }
       289          auto physical = first + prefix - info.start;
       290          auto length = count - prefix;
       291          auto cursor = batch ? batch->cursor<typename Series::Reader>(i) : nullptr;
       292          ReadDoneFn done = [join, next = physical + length, length](ReadResult result) {
       293        join->done(length, next, ZuMv(result));
       294          };
       295          if constexpr (Series::Direct)
       296        series->readSpans(
       297          physical, {dest.data() + prefix, length}, ZuMv(done),
       298          cursor, join->pins[bindings->slot(i)]);
       299          else
       300        series->read(physical, {dest.data() + prefix, length}, ZuMv(done), cursor);
       301        });
       302      }
       303      join->complete();
       304    }
       305
       306    void DataFrame::read(
       307      Offset first, ZuSpan<const ReadSeries> selection, ReadDoneFn fn) const
       308    {
       309      ZmAssert(invoked());
       310      if (!checkRead(*this, selection)) {
       311        fn(readError("invalid dataframe read selection"));
       312        return;
       313      }
       314      ReadJoin::read(*this, first, MaxOffset, selection, ZuMv(fn));
       315    }
       316
       578
       579    void FollowCtrl::deliver(Offset offset, unsigned pos, ZuSpan<const SeriesValue> live) {
       580      if (!m_pins.valid()) {
       581        fail(readError("dataframe follow block save aborted"));
       582        return;
       583      }
       584      m_delivering = true;
       585      if (m_batch) {
       586        m_next = m_buffered;
       587        m_batch(*this, ReadRange{m_next - offset, m_next});
       588      } else {
       589        m_next = offset + 1;
       590        m_deliver(*this, offset, pos, live);
       591      }
       592      m_delivering = false;
       593      if (m_next >= m_buffered) m_pins.clear();
       594      settle();
       595    }
       596
       597    void FollowCtrl::caughtUp() {
       598      m_caughtUp = true;
       599      if (!m_caughtUpFn) return;
       600      m_delivering = true;
       601      m_caughtUpFn();
       602      m_delivering = false;
       603      settle();
       604    }
       605
       606    // Fill the same buffers as replay and retain direct payloads for the posted flush.
       607    void FollowCtrl::append(
       608      Offset offset, ZuSpan<const SeriesValue> tuple, ZuSpan<const DirectSlot> data)
       609    {
       610      if (m_next >= m_buffered) m_base = m_buffered = m_next;
       611      auto pos = offset - m_base;
       612      for (unsigned i = 0; i < m_selection.length(); ++i) {
       613        auto &entry = m_selection[i];
       614        auto index = entry.p<0>();
       615        if (data && data[index].pin.row() && m_direct.primary(i) == i) {
       616          // A batch can start partway through a block, even after a null prefix.
       617          auto &pins = m_pins[m_direct.slot(i)];
       618          if (!pins || data[index].first) pins.pin(data[index].pin.row());
       619        }
       620        const auto &value = tuple[index];
       621        entry.p<1>().dispatch([pos, &value](auto, auto span) {
       622          span[pos] = value.p<typename decltype(span)::T>();
       623        });
       624      }
       625      ++m_buffered;
       626      if (m_buffered - m_base == m_capacity) {
       627        pump();
       628      } else if (!m_flushPosted) {
       629        m_flushPosted = true;
       630        m_frame->run({ZmRef{this}, [](FollowCtrl *self) {
       631          self->m_flushPosted = false;
       632          self->pump();
       633        }});
       634      }
       635    }
       636
       637    void FollowCtrl::onTuple(
       638      Offset offset, ZuSpan<const SeriesValue> tuple, ZuSpan<const DirectSlot> data)
       639    {
       640      if (m_stopped || m_paused || m_pending) return;
       641      if (!m_frame->opened()) { fail(m_frame->reopenError()); return; }
       642      if (m_delivering) {
       643        m_notified = true;
       644        return;
       645      }
       646      auto next = m_batch && m_buffered > m_next ? m_buffered : m_next;
       647      if (m_caughtUp && next == offset && !m_impossible &&
       648          (m_index == NoSeries ||
       649           (m_matched && offset < seriesEnd(m_frame->seriesList()[m_index])))) {
       650        if (data) {
       651          for (const auto &entry : m_selection) {
       652        auto row = data[entry.p<0>()].pin.row();
       653        if (row && row->state() == ZdbRowState::Aborted) {
       654          fail(readError("dataframe follow block save aborted"));
       655          return;
       656        }
       657          }
       658        }
       659        if (m_batch) { append(offset, tuple, data); return; }
       660        m_notified = false;
       661        deliver(offset, 0, tuple);
       662        if (!m_notified && m_next == offset + 1) return;
       663      }
       664      pump();
       665    }
       666
       667    void FollowCtrl::pump() {
       668      if (m_stopped || !m_started) return;
       669      if (!m_frame->opened()) { fail(m_frame->reopenError()); return; }
       670      if (m_pumping || m_delivering) return;
       671      m_pumping = true;
       672      while (!m_stopped && !m_paused && !m_pending) {
       673        if (!m_frame->opened()) { fail(m_frame->reopenError()); break; }
       674        if (m_index != NoSeries && !m_matched) {
       675          if (m_impossible) {
       676        if (!m_caughtUp) caughtUp();
       677        break;
       678          }
       679          if (m_searchEnd == MaxOffset) {
       680        locate();
       681        continue;
       682          }
       683          if (!m_caughtUp) {
       684        caughtUp();
       685        continue;
       686          }
       687          if (seriesEnd(m_frame->seriesList()[m_index]) > m_searchEnd) {
       688        locate();
       689        continue;
       690          }
       691          break;
       692        }
       693
       694        const auto &list = m_frame->seriesList();
       695        auto first = m_next;
       696        auto head = m_index == NoSeries ? 0 : retained(list[m_index]);
       697        for (const auto &entry : m_selection)
       698          if (auto offset = retained(list[entry.p<0>()]); offset > head) head = offset;
       699        if (first < head) {
       700          first = m_next = head;
       701          // A bulk callback always starts at slot zero. Refill after a purge.
       702          if (m_batch || first >= m_buffered) discard();
       703        }
       704        if (first < m_buffered) {
       705          deliver(first, first - m_base);
       706          continue;
       707        }
       708        auto limit = m_caughtUp ? end() : m_replayEnd;
       709        if (first < limit) {
       710          auto count = limit - first;
       711          load(first, count < m_capacity ? count : m_capacity);
       712          continue;
       713        }
       714        m_buffers.release();
       715        if (m_caughtUp) break;
       716        caughtUp();
       717      }
       718      m_pumping = false;
       719    }
       720
       721    void DataFrame::drain(Dispatch *dispatch) {
       722      if (dispatch->prev) drain(dispatch->prev);
       723      while (auto reader = dispatch->next) {
       724        ZmRef<FollowCtrl> hold{reader};
       725        dispatch->next = reader->m_nextReader;
       726        reader->onTuple(dispatch->offset, dispatch->tuple, dispatch->data);
       727      }
       728    }
       729
       730    void DataFrame::notify(
       731      Offset offset, ZuSpan<const SeriesValue> tuple, ZuSpan<const DirectSlot> data)
       732    {
       733      Dispatch dispatch{m_dispatch, m_readers, offset, tuple, data};
       734      m_dispatch = &dispatch;
       735      drain(&dispatch);
      2001    };
      2002
      2003    using StrSeries = Series<StrDecoder>;
      2004    using ByteSeries = Series<ByteDecoder>;
      2005
      2006    class TimeSeries : public Series<DeltaDecoder<DecimalDecoder>> {
      2007      using Base = Series<DeltaDecoder<DecimalDecoder>>;
      2008
      2009    friend Store;
      2010
      2011      TimeSeries(Store *store, ZdbRowRef<DB::Series> dbSeries) :
      2012        Base{store, ZuMv(dbSeries), true}
      2013      {
      2014        m_epoch = this->dbSeries()->data().epoch.as_time();
      2015      }
      2016
      2017    public:
      2018      virtual ~TimeSeries() = default;
      2019
      2020      static constexpr SeriesType::T Type = SeriesType::Time;
      2021
      2022      ZuTime epoch() const { return m_epoch; }
      2023
      2024      // The common time origin is inclusive. Any difference between two accepted
      2025      // offsets is also representable by the signed delta encoder.
      2026      bool timeOffset(ZuTime time, int64_t &offset) const {
      2027        if (ZuUnlikely(!*time || !*m_epoch)) return false;
      2028        auto ns = (int128_t(time.sec()) - m_epoch.sec()) * NanoScale +
      2029          time.nsec() - m_epoch.nsec();
      2030        if (ZuUnlikely(ns < 0 || ns > ZuCmp<int64_t>::maximum())) return false;
      2031        offset = int64_t(ns);
      2032        return true;
      2033      }
      2034
      2035      static ZuDecimal decimalOffset(int64_t offset) {
      2036        return ZuDecimal{ZuDecimal::Unscaled{int128_t(offset) * NanoScale}};
      2037      }
      2038
      2039      ZuTime time(ZuDecimal offset) const {
      2040        if (ZuUnlikely(!validTimeOffset(offset))) return {};
      2041        return time(int64_t(offset.value / NanoScale));
      2042      }
      2043
      2044      ZuTime time(int64_t offset) const {
      2045        return ZuTime{offset / NanoScale, offset % NanoScale} + m_epoch;
      2046      }
       259      if (codec != Compression::Plain) {
       260        auto plugin = m_codecs.get(codec);
       261        if (plugin.is<ZeException>()) return plugin.p<ZeException>();
       262      }
       263      auto frame = Wire::schemaFrame(*schema, codec, m_file);
       264      if (frame.is<ZeException>()) return frame.p<ZeException>();
       265      Frames frames;
       266      m_schema = ZuMv(schema);
       267      m_codec = codec;
       268      if (m_file) {
       269        frames.push(copy(Heap::IPC, magic));
       270        m_offset += sizeof(magic);
       271      }
       272      m_offset += frame.p<Buffer>().bytes().length();
       273      frames.push(ZuMv(frame.p<Buffer>()));
       274      return submit(ZuMv(frames), {}, ZuMv(done));
       275    }
       276
       277    Result<> Writer::block(
       278      Frames &frames, Wire::Blocks &blocks, uint64_t &offset, Buffer frame)
       279    {
       280      auto data = frame.bytes();
       281      if (data.length() > INT64_MAX - offset)
       282        return error(Error::Overflow, "IPC writer", "file offset");
       283      if (m_file) {
       284        auto meta = Zfb::read<uint32_t>(data.data() + 4) + 8;
       285        if (meta > INT32_MAX) return error(Error::Overflow, "IPC writer", "metadata size");
       286        blocks.push(Wire::Block{int64_t(offset), int32_t(meta), int64_t(data.length() - meta)});
       287      }
       288      offset += data.length();
       289      frames.push(ZuMv(frame));
       290      return {};
       291    }
       292
       293    Result<> Writer::write(RecordBatch batch, DoneFn done)
       294    {
       295      auto schema = batch.schema();
       296      if (m_active || m_closed || !m_schema || !schema || !matches(*m_schema, *schema) ||
       297          batch.borrowed() || batch.rows() > INT64_MAX)
       298        return error(Error::Invalid, "IPC writer", "batch ownership, schema or writer state");
       385      return submit(ZuMv(frames), {}, ZuMv(done));
       386    }
       387
       388    Result<> Writer::submit(Frames frames, RecordBatch batch, DoneFn done)
       389    {
       390      m_frames = ZuMv(frames);
       391      m_batch = ZuMv(batch);
       392      m_done = ZuMv(done);
       393      m_next = 0;
       394      m_active = true;
       395      m_result = {};
       396      pump();
       397      return {};
       398    }
       399
       400    void Writer::pump()
       401    {
       402      if (m_pumping || m_waiting || !m_active) return;
       403      ZmRef<Writer> self{this};
       404      m_pumping = true;
       405      while (!m_waiting && !m_cancelled && !m_result.is<ZeException>() &&
       406          m_next < m_frames.length()) {
       407        m_waiting = true;
       408        m_output(m_frames[m_next++], DoneFn{self, [](Writer *writer, Result<> result) {
       409          writer->completed(ZuMv(result));
       410        }});
       411      }
       412      m_pumping = false;
       413      if (m_waiting) return;
       414      if (m_cancelled) m_result = error(Error::Cancelled, "IPC writer", "write cancelled");
       415      if (m_result.is<ZeException>()) m_closed = true;
       416      m_frames = {};
       417      m_batch = {};
       418      m_active = false;
       419      if (m_closed) {
       420        m_dicts = {};
       421        m_dictBlocks = {};
       422        m_recBlocks = {};
       423      }
       424      auto done = ZuMv(m_done);
       425      if (done) done(m_result);
       426    }
       427
       428    void Writer::completed(Result<> result)
       429    {
       430      m_waiting = false;
       431      m_result = ZuMv(result);
       432      pump();
       433    }
       434
       435    void Writer::cancel()
       436    {
       437      m_closed = true;
    # InfluxDB
    
    **A Zdf server is feasible quickly for an existing InfluxDB OSS 2.x writer that sends numeric telemetry.** A useful read/write target is one configure
    
    ## Customer interfaces and migration
    
    - **Feed.** Telegraf and other clients post line-protocol batches directly to the write API. The observable contract includes precision, token scope,
    - **Query.** Flux over HTTP and the v1-compatible InfluxQL endpoint serve pull queries. Bucket and authorization management also have structured HTTP
    - **Migration.** Build a per-bucket importer for line protocol exported by `influxd inspect export-lp`. Map bucket identity, retention and v1 database
    
    ## First client workflow
    
    1. Accept `POST /api/v2/write?org=…&bucket=…&precision=…`, validate the token for the configured bucket, decode batched text lines and return the OSS
    2. Configure a database/retention-policy mapping to the bucket. Serve the bounded v1 `GET /query` request used by that reader, for example `SELECT "us
    
    ## Storage fit and remaining work
    
    Map (bucket, measurement, canonical tag set, field key) to a stable short ID in a Zdb catalog. Per field, append local write time, point timestamp and
    
    A duplicate point is identified by measurement, tag set and timestamp within the bucket. Incoming fields replace overlapping fields and preserve the o
    
    ## Broader compatibility and proof
    
    OSS 1.x adds `/write` database/retention-policy conventions and a larger InfluxQL surface. OSS 2.x native queries use Flux and annotated CSV with grou
    
    Run the same Telegraf batch against OSS 2.x and Z, then issue the same InfluxQL read. Include escaped tags, two series, precision conversion, the over
    # TimescaleDB
    
    **Low feasibility for a rapidly built standalone replacement.** TimescaleDB applications connect to PostgreSQL and use extension objects through ordin
    
    ## Customer interfaces and migration
    
    - **Feed.** Drivers use SQL inserts and PostgreSQL's COPY protocol. For `COPY FROM STDIN`, the SQL command opens a transfer and the client sends a seq
    - **Query.** Clients pull SQL results over simple or extended PGWire. A customer can also subscribe with `LISTEN` and receive asynchronous `NOTIFY` ch
    - **Migration.** Inventory schema, hypertables, functions and policies from a logical dump. Export logical rows with `COPY (SELECT … FROM hypertable)
    
    ## Smallest useful workload
    
    Use a fixed table with `ts timestamptz`, `device_id integer` and `value double precision`. Append rows with locally assigned primary write time, retai
    
    ```sql
    SELECT time_bucket(INTERVAL '5 minutes', ts) AS bucket, avg(value)
    FROM readings
    WHERE device_id = $1 AND ts >= $2 AND ts < $3
    GROUP BY bucket ORDER BY bucket;
    ```
    
    | Route | Z reuse and work required | What a client could rely on |
    | --- | --- | --- |
    | Standalone Z server | Ztcp/Ztls can carry the bytes. Implement startup/authentication, session parameters, simple and extended query state, type OID
    | PostgreSQL-hosted reader | Write a foreign data wrapper that exposes Zdf columns to PostgreSQL, with a service boundary or bridge to Zdf's asynchron
    
    The existing ZdbPQ module **connects out** through libpq to store Zdb's reflected rows. Pointing it at PostgreSQL stores Zdf's block payloads there. I
    
    ## Where compatibility becomes a database project
    
    Hypertable creation and introspection, chunk routing, indexes and constraints, late inserts and updates, and continuous aggregate refreshes are observ
    
    ## Interoperability decision
    
    Replay the same parameterized driver query against a pinned PostgreSQL/TimescaleDB pair and the candidate. Compare column names, OIDs, text and binary
    # VictoriaMetrics
    
    **Medium feasibility for a single-node Prometheus receiver with raw sample export.** Millisecond timestamps paired with double values are a close matc
    
    ## Customer interfaces and migration
    
    - **Feed.** Prometheus Remote Write streams batches into the server. VictoriaMetrics also has bulk import endpoints, including JSON lines and its nati
    - **Query.** Dashboards pull MetricsQL results. Other tools call label and series discovery or stream raw samples from an export endpoint without eval
    - **Migration.** To support existing `vmctl vm-native` workflows, implement the destination native-import endpoint and encoding. A smaller migration t
    
    ## First client workflow
    
    Accept `POST /api/v1/write` from Prometheus configured for Remote Write 1.0 scalar samples. Handle the version/content headers, **Snappy block** decom
    
    Implement the single-node `/api/v1/export` JSON-lines read with `match[]`, `start` and `end` for an exact metric/label selector, for example `cpu_usag
    
    ## Storage fit and remaining work
    
    Canonicalize the complete label set including `__name__`, persist it against a short immutable series ID, and compare full identities on hash collisio
    
    Preserve the Prometheus stale-marker NaN bit pattern at ingress. Verify it through compression, reload and the selected upstream read behavior. Use a
    
    ## Broader compatibility and proof
    
    Prometheus-compatible `/api/v1/query` and `/api/v1/query_range` evaluate expressions at instants or regular steps. Raw stored samples alone cannot ans
    
    Send an identical scrape fixture through Prometheus to single-node VictoriaMetrics and Z. Use two targets sharing some labels, include a disappearing
    # kdb+
    
    **Medium feasibility for a fixed trade table over native q IPC. Low feasibility for a general kdb+ replacement.** An unchanged q client can open a TCP
    
    ## Customer interfaces and migration
    
    - **Feed.** Producers may insert synchronously or send asynchronous typed `.u.upd` messages to a tickerplant. Match the site's table schemas, function
    - **Query.** A q IPC client can pull a typed table by sending q text or invoking a named function with typed arguments. A tickerplant client can inste
    - **Migration.** Read historical partitions through the source q process and send bounded typed table batches into Zdf. Resolve enumerated symbols aga
    
    ## First client workflow
    
    Use a single kdb+ 4.x process as the reference, with an unkeyed `trade` table containing timestamp, symbol, float and long columns. The following q cl
    
    ```q
    / On the reference server
    trade:([]ts:`timestamp$();sym:`symbol$();px:`float$();sz:`long$())
    
    / On the client, with either server listening on port 5010
    h:hopen `:localhost:5010
    batch:(2025.01.02D10:00:02.000000000 2025.01.02D10:00:01.000000000;`IBM`IBM;101.5 100.5;10 20j)
    h (`insert;`trade;batch)
    h "select ts,sym,px,sz from trade where sym=`IBM"
    h "select ts,px from trade where sym=`IBM,ts<2025.01.02D10:00:02.000000000"
    ```
    
    ## What Z supplies and what the server needs
    
    - **IPC session.** Use Ztcp for the listener, receive buffers and replies. Implement the q credentials/capability handshake and eight-byte message hea
    - **Storage and time.** Use a fixed Zdf frame with a locally generated primary write time. Keep the q timestamp as a separate signed nanosecond value
    - **Visibility and replay.** A synchronous insert must expose its rows to the next query on that connection. Publish complete batches, preserving the
    
    ## Where the estimate changes
    
    For a tickerplant feed, capture the actual application calls first. The KX tick scripts implement feed updates, symbol-filtered subscriptions, publica
    
    ## Interoperability decision
    
    Run the same q client against both servers. Compare the insert result, exact table values and `meta` on the returned tables, including an empty result
    # Testing Z
    
    See [dependencies.md](dependencies.md) for build requirements and optional test
    peers. Module `test/`, `itest/`, `interop/`, and `bench/` directories contain
    unit tests, integration tests, interoperability tooling, and benchmarks.
    Their READMEs describe individual entry points and coverage.
    
    Run `pnpm --dir tools/zverify test` for the Node.js Vitest suites. See the
    [Node.js guide](node.md#tests-and-lint) for installing dependencies and linting.
    
    ## Build and run
    
    Test suites need Node.js 22.12 or later and zprove. Configuration reuses a
    working installation of zprove. With local scope, configuration can install
    it under `deps/pnpm` or `deps/npm`. System and user scope use the current
    user's global package prefix. See the
    [zprove installation instructions](https://github.com/kaldron-labs/zprove#install)
    to install the command yourself.
    
    For a build environment that pins the runner, provision Z's locked release:
    
    ```sh
    export ZPROVE_JS=$(scripts/install-zprove)
    ```
    
    Use `--cache DIRECTORY` to choose an archive staging directory and `--offline`
    to reuse the pinned release without fetching. `ZPROVE_JS` selects an exact CLI
    for CMake and CTest.
    
    From the repository root, after installing dependencies:
    
    ```sh
    ./zconfig.sh --components foundation
    make
    make test
    make itest
    ```
    
    Select components such as SQLite or GTK explicitly when their dependencies
    are available. `./zconfig.sh -h` lists all switches. Plain `make` builds production
    targets using the module dependency graph and an eight-job GNU Make jobserver
    by default. `make test` runs the enabled modules' unit suites in order and
    stops at the first failing suite. Make and CTest each invoke zprove once per
    suite with all selected test programs. zprove schedules them, reads TAP from
    stdout, and captures stderr in a separate log for each program.
    `make itest` runs the unit suites first, followed by the enabled integration
    and interoperability suites.
    Run `make test` or `make itest` in a module directory to select that module.
    Run `make test` in a module's `test`, `itest`, or `interop` directory to
    select that suite alone.
    Optional interoperability and benchmark targets have their own prerequisites;
    a passing default suite does not imply that every optional peer was exercised.
    
    Build and run specific suites with native CMake and CTest.
    
    .
    ..
    init.md
    .
    ..
    CMakeLists.txt
    EGM.md
    LICENSE.GCC-exception-3.1
    LICENSE.GPL-3.0
    NOTICE.txt
    Zdf.cc
    Zdf.hh
    ZdfBlk.hh
    ZdfBytes.hh
    ZdfCompress.hh
    ZdfLib.cc
    ZdfLib.hh
    ZdfRead.cc
    ZdfRead.hh
    ZdfScale.hh
    ZdfSchema.hh
    ZdfSeries.cc
    ZdfSeries.hh
    ZdfStats.hh
    ZdfStatsTree.hh
    ZdfStore.cc
    ZdfStore.hh
    ZdfString.cc
    ZdfString.hh
    ZdfTest.hh
    ZdfTypes.hh
    ✓ • 0ms

## Activity

    $ nl -ba zarrow/src/Zarrow.cc | sed -n '94,121p;234,263p'; rg 'Zdf\b|[Aa]rrow|[Bb]ulk' arc/zdf_cuda/000_init/init.md | head -30 | cut -c1-170; nl -ba arc/zdf/002_compat/feed_inputs.md | sed -n '24,38p' | cut -c1-160; nl -ba zdf/src/ZdfString.hh | sed -n '48,116p'; nl -ba zdf/src/ZdfRead.cc | sed -n '747,809p'; cat zarrow/interop/README.md | head -74; cat zdf/test/README.md | head -45; nl -ba zarrow/README.md | head -74; sed -n '162,214p' docs/io.md; git status --short; ls -l scripts/zverify; head -75 arc/zdf/017_api_review/index.md; rg -n '^(## User|## Assistant)|^.{0,80}([Ii] want|should `?zdf|[Ii] agree|[Ii] don.t want|[Tt]he reason)' arc/zarrow/000_init/goal.md | tail -35
        94        "invalid input", "unsupported layout", "overflow", "codec", "cancelled", "I/O"
        95      };
        96      return ZeEXCEPT(Error, "Zarrow", ([kind, op, msg, at](auto &s) {
        97        s << op << ": " << names[kind] << ": " << msg;
        98        if (at != uint64_t(-1)) s << " at " << at;
        99      }));
       100    }
       101
       102    template <typename Fn> static auto fixedType(int type, Fn fn)
       103    {
       104      using namespace ZfFieldTC;
       105      switch (type) {
       106        case Int8: return fn.template operator()<int8_t>();
       107        case Bool: case UInt8: return fn.template operator()<uint8_t>();
       108        case Int16: return fn.template operator()<int16_t>();
       109        case UInt16: return fn.template operator()<uint16_t>();
       110        case Int32: return fn.template operator()<int32_t>();
       111        case UInt32: return fn.template operator()<uint32_t>();
       112        case Int64: return fn.template operator()<int64_t>();
       113        case UInt64: return fn.template operator()<uint64_t>();
       114        case Float: return fn.template operator()<double>();
       115        case Decimal: return fn.template operator()<ZuDecimal>();
       116        case Time: return fn.template operator()<ZuTime>();
       117        default: return decltype(fn.template operator()<int8_t>()){};
       118      }
       119    }
       120
       121    unsigned width(int type)
       234      return Array{type, rows, ZuMv(values)};
       235    }
       236
       237    Result<Array> Array::variable(int type, uint64_t rows, Buffer offsets, Buffer payload)
       238    {
       239      if (!Zarrow::variable(type)) return error(Error::Unsupported, "array", "variable type");
       240      auto off = offsets.bytes();
       241      auto data = payload.bytes();
       242      if (rows >= SIZE_MAX/sizeof(int32_t) || off.length() != ((rows + 1)<<2) ||
       243          uintptr_t(off.data())%alignof(int32_t) || data.length() > INT32_MAX)
       244        return error(Error::Invalid, "array", "offset or payload extent");
       245      auto ptr = reinterpret_cast<const int32_t *>(off.data());
       246      int32_t prev = ptr[0];
       247      if (prev < 0 || uint64_t(prev) > data.length())
       248        return error(Error::Invalid, "array", "initial offset");
       249      for (uint64_t i = 0; i < rows; ++i) {
       250        int32_t next = ptr[i + 1];
       251        if (next < prev || uint64_t(next) > data.length())
       252          return error(Error::Invalid, "array", "offset", i);
       253        if (type == ZfFieldTC::String && !utf8(subspan(data, prev, next - prev)))
       254          return error(Error::Invalid, "array", "UTF-8", i);
       255        prev = next;
       256      }
       257      Array result{type, rows, ZuMv(offsets), payload.slice(ptr[0], prev - ptr[0])};
       258      result.m_offsetBase = ptr[0];
       259      return result;
       260    }
       261
       262    template <typename T> static Result<Array> copyVariable(int type, ZuSpan<const T> values)
       263    {
        24
        25    ### What goes in the message body?
        26
        27    AMQP 0-9-1 routes opaque bytes and supports both publish/subscribe and work queues. Producer and consumer agree on the body encoding. ClickHouse's Rabbit
        28
        29    | Destination | Representative batch the database accepts | How a dataframe maps to it |
        30    | --- | --- | --- |
        31    | InfluxDB OSS 2.x | Newline-separated line-protocol points in an HTTP write | Map columns to measurement, tags, typed fields and timestamp. Lines can ha
        32    | TimescaleDB | PostgreSQL COPY text, CSV or binary tuples | The target table and COPY column list supply the schema. Binary COPY carries one tuple per r
        33    | ClickHouse | Native column blocks, Arrow IPC stream (`ArrowStream`), Parquet, or `JSONEachRow` | Native and ArrowStream carry typed columns. JSONEachRo
        34    | QuestDB | QWP binary table blocks on supported versions, or ILP rows | A QWP ingress message can contain multiple table blocks with contiguous values p
        35    | VictoriaMetrics | Prometheus Remote Write protobuf batches or VM JSON lines | Map a frame to labeled numeric series. Each VM JSON line contains one met
        36    | kdb+ 4.x | Serialized q table or list of typed column vectors as a q IPC call argument | Send a typed table to `insert`, or send the columns expected b
        37
        38    For a **new Zdf dataframe feed** where both endpoints are under our control, Arrow IPC streaming is a candidate for typed column batches. An independentl
        48      using LocateFn = Codes::LocateFn;
        49      static constexpr SeriesType::T Type = SeriesType::Sym;
        50      enum { Direct = Codes::Direct };
        51
        52      ~SymSeries();
        53
        54    private:
        55      struct Pending {
        56        int128_t              code;
        57        ZuCSpan              text;
        58        DictString              owned;
        59      };
        60
        61    public:
        62      class ZdfAPI Writer : public ZmHeap<Writer>, public ZmObject {
        63      friend SymSeries;
        64      friend DFWriter;
        65      friend inline ZuStringT<"Zdf.Sym.Writer"> ZmHeapID(Writer *);
        66
        67        Writer(SymSeries *series, ZmRef<Codes::Writer> writer) :
        68          m_series{series}, m_writer{ZuMv(writer)} { }
        69
        70      public:
        71        using Value = ZuCSpan;
        72        SymSeries *series() const { return m_writer->series() ? m_series.ptr() : nullptr; }
        73        Offset offset() const { return m_writer->offset(); }
        74        bool failed() const { return m_writer->failed(); }
        75        bool write(ZuCSpan);
        76        bool insertAt(Offset, ZuCSpan, LocateFn);
        77        void stop(StopFn fn = {}) { m_writer->stop(m_series->retain(ZuMv(fn))); }
        78
        79      private:
        80        Codes::Writer *physical() const { return m_writer; }
        81        Event prepare(ZuCSpan, Pending &, Offset);
        82        bool commit(Pending &);
        83        bool writeCode(int128_t code) {
        84          ZmRef<Writer> hold{this};
        85          return m_writer->write(code);
        86        }
        87        bool insertCode(Offset rank, int128_t code, LocateFn fn, Offset gap) {
        88          return m_writer->insertAt_(rank, code, ZuMv(fn), gap);
        89        }
        90
        91        ZmRef<SymSeries>          m_series;
        92        ZmRef<Codes::Writer>      m_writer;
        93      };
        94      using WriteFn = ZmFn<void(ZmRef<Writer>), ZmFnHeapID<"Zdf.Sym.WriteFn">>;
        95
        96      class ZdfAPI Reader : public ZmHeap<Reader>, public ZmObject {
        97      friend SymSeries;
        98      friend Read;
        99      friend inline ZuStringT<"Zdf.Sym.Reader"> ZmHeapID(Reader *);
       100
       101        Reader(const SymSeries *, Offset);
       102
       103      public:
       104        using Value = ZuCSpan;
       105        struct Ctrl {
       106          Reader                &reader;
       107          using Fn = ZmFn<bool(Ctrl &, ZuCSpan), ZmFnHeapID<"Zdf.Sym.ReadFn">>;
       108
       109          auto ref() const { return ZmRef<Reader>{&reader}; }
       110          void fn(Fn);
       111          void errorFn(ErrorFn);
       112          void seekFwd(Offset);
       113          void seekRev(Offset);
       114          void pause() { reader.pause(); }
       115          Offset stop(StopFn fn = {}) { return reader.stop(ZuMv(fn)); }
       116          void purge();
       747        if (index >= frame->seriesList().length()) return {};
       748        const auto &field = *frame->seriesList()[index].field;
       749        const auto &type = *field.type;
       750        auto dst = factory.addType(type.code, type.props, type.info);
       751        auto out = factory.addField(dst, field.id, field.props);
       752        if (!out) return {};
       753        out->ndp = field.ndp;
       754        out->keys = field.keys;
       755      }
       756      factory.finish();
       757      DataFrame::Mapping map{frame, &factory, false, NoSeries};
       758      if (map.m_error) return {};
       759      return [schema = ZuMv(schema), map = ZuMv(map), fn = ZuMv(fn)](
       760        FollowCtrl &ctrl, Offset offset, unsigned n, ZuSpan<const SeriesValue> live
       761      ) {
       762        auto tuple = ZfLocal(&schema->factory);
       763        ZuTime time;
       764        auto error = map.populate(ctrl.m_selection, n, live, tuple.ptr(), time);
       765        if (!!error) ctrl.fail(ZuMv(error));
       766        else fn(ctrl, offset, *tuple);
       767      };
       768    }
       769
       770    ZmRef<FollowCtrl> DataFrame::follow(
       771      Offset first, ZuSpan<const SeriesIndex> selection,
       772      TupleFn fn, CaughtUpFn caughtUp, ErrorFn error)
       773    {
       774      return follow_(first,
       775        new FollowCtrl{this, selection, FollowCtrl::project(this, selection, ZuMv(fn))},
       776        ZuMv(caughtUp), ZuMv(error));
       777    }
       778
       779    ZmRef<FollowCtrl> DataFrame::followBy(
       780      SeriesIndex index, SeriesValue key, ZuSpan<const SeriesIndex> selection,
       781      TupleFn fn, CaughtUpFn caughtUp, ErrorFn error)
       782    {
       783      return followBy_(index, ZuMv(key),
       784        new FollowCtrl{this, selection, FollowCtrl::project(this, selection, ZuMv(fn))},
       785        ZuMv(caughtUp), ZuMv(error));
       786    }
       787
       788    ZmRef<FollowCtrl> DataFrame::followTime(
       789      ZuTime time, ZuSpan<const SeriesIndex> selection,
       790      TupleFn fn, CaughtUpFn caughtUp, ErrorFn error)
       791    {
       792      return followTime_(time,
       793        new FollowCtrl{this, selection, FollowCtrl::project(this, selection, ZuMv(fn))},
       794        ZuMv(caughtUp), ZuMv(error));
       795    }
       796
       797    ZmRef<FollowCtrl> DataFrame::follow(
       798      Offset first, ZuSpan<const ReadSeries> selection,
       799      BatchFn fn, CaughtUpFn caughtUp, ErrorFn error)
       800    {
       801      return follow_(first, new FollowCtrl{this, selection, ZuMv(fn)}, ZuMv(caughtUp), ZuMv(error));
       802    }
       803
       804    ZmRef<FollowCtrl> DataFrame::followBy(
       805      SeriesIndex index, SeriesValue key, ZuSpan<const ReadSeries> selection,
       806      BatchFn fn, CaughtUpFn caughtUp, ErrorFn error)
       807    {
       808      return followBy_(index, ZuMv(key), new FollowCtrl{this, selection, ZuMv(fn)},
       809        ZuMv(caughtUp), ZuMv(error));
    # Independent Arrow IPC peer
    
    Build the peer as a separate CMake project with an Apache Arrow C++ SDK
    that has Zstandard and LZ4 Frame support.
    
    ```sh
    cmake -S zarrow/interop/peer -B build/zarrow-peer
    cmake --build build/zarrow-peer
    build/zarrow-peer/zarrowpeer version
    ```
    
    Select `--interop-modules zarrow` in the Z build. Run from the repository
    root with the build directory selected during configuration.
    
    ```sh
    cmake --build "$Z_BUILD_DIR" --target zarrow-interop-tests
    ZARROW_PEER="$PWD/build/zarrow-peer/zarrowpeer" \
      ctest --test-dir "$Z_BUILD_DIR" -L '^zarrow-interop$' --no-tests=error --output-on-failure
    ```
    
    The driver exchanges IPC files with the peer in both directions for every
    stream or file and codec combination. It maps the peer's Arrow file and
    reads its last batch by index. The peer checks Arrow values, codec
    metadata and the presence of both compressed and raw fallback buffers.
    The driver removes its generated files and requires the external peer
    and both build-tree codec modules for an explicitly selected run.
    # Zdf tests
    
    Run the registered unit tests with the in-memory backend.
    
    ```sh
    make -C zdf test
    ```
    
    | Program | Coverage |
    | --- | --- |
    | `ZdfCompressTest` | Exact prefix and payload bytes for both integer and decimal histograms, signed predictor wrap, short-buffer retry, and resume for each predictor mode |
    | `ZdfStoreTest` | Catalog opens across two shards, native and runtime integer conversions, projection bounds, timestamp providers, epoch defaults, and schema compatibility |
    | `ZdfOpenFailureTest` | Startup scan, catalog lookup, integer and decimal block-index failures, block-save failures, and contention for the last usable series ID |
    | `ZdfSeriesTest` | Integer and decimal reads, later-block lookup, resumed append, purge and abort recovery, cold block failures, and reader cancellation |
    | `ZdfTest` | Typed buffers and keys, retention, direct writer notifications, reentrant appends, and repair |
    | `ZdfFloatTest` | Mixed integer and floating-point projections, indexed continuations, and native, runtime and bulk subscribers |
    | `ZdfStatsTest` | Incremental statistics, including count and extrema |
    
    `ZdfFloatTest` follows an index into unequal buffers, pauses during
    replay and checks consecutive offsets across the captured replay end.
    It covers full and partial live batches, nested writes, zero-capacity
    rejection and cancellation with a pending flush. `ZdfTest` follows a
    timestamp into label and integer buffers across an implicit null prefix.
    
    The integer series tests cover nulls, both usable signed 128-bit limits,
    wrapping predictor differences and a difference with the null bit pattern.
    For plain, delta and delta-of-delta encoding they force byte-limited and
    4,096-value rollover independently, then check resumed writes and `locate()`
    across block boundaries. Duplicate keys return the earliest retained match
    after payload eviction, purge and writer reacquisition.
    
    The insertion tests exercise all 252 combinations of codec, position, run
    shape, source block state and count capacity through the public series
    writer. A live writer inserts before its first stop. The reload path reopens
    the series, evicts its cached payload and checks for a backing-store read.
    Each case checks the edited values immediately and after reopen, then appends
    and verifies the final sequence after a second reopen. Separate cases check
    byte-limited splits, saturated physical repeat codes, an empty series, an
    exact block seam, a historical split ahead of a live tail, and insertion on
    both sides of the retained boundary after purge.
    
    The dataframe tests round-trip nulls and usable limits for every signed and
    unsigned integer field through native objects and runtime tuples. A non-null
    `UInt128` above the signed 128-bit maximum reports the field and logical
    offset before any series advances or subscriber receives a tuple. The tests
         1    # Zarrow
         2
         3    Zarrow builds native record batches and exchanges them as Apache Arrow IPC
         4    streams and files. Link `Z::arrow` and include `<zof/Zarrow.hh>`. Select
         5    `arrow` in `zconfig` to build the library. The component needs the Z
         6    foundation, Zfb and Zcomp.
         7
         8    ## Values
         9
        10    | Arrow type | Native value | Arrow export |
        11    | --- | --- | --- |
        12    | Bool | Byte with false, true and the unsigned-byte null sentinel | Bool |
        13    | Integers through 64 bits | Matching signed or unsigned width | Matching integer |
        14    | Float16, Float32, Float64 | `double` | Float64 |
        15    | Decimal32, Decimal64, Decimal128, Decimal256 | `ZuDecimal` | Decimal128(38,18) |
        16    | Date32, Date64, Time32, Time64, Timestamp | `ZuTime` | Timestamp(ns, UTC) |
        17    | Duration | Signed nanoseconds | Int64 |
        18    | Utf8, LargeUtf8, Binary, LargeBinary | Int32 offsets and payload | Utf8 or Binary |
        19    | Dictionaries of Utf8 or LargeUtf8 | Int32 codes and immutable label dictionary | Int32 dictionary of Utf8 |
        20
        21    Import applies the native null sentinels. Arrow NaNs, empty string or
        22    binary values, empty dictionary labels and null dictionary labels become
        23    null. Signed zero survives. Decimal rescaling truncates excess fractional
        24    digits toward zero and maps out-of-range coefficients to null. An unzoned
        25    timestamp is interpreted as UTC. Zarrow reports unsupported types such as
        26    nested fields, extensions, calendar intervals and native 128-bit integers
        27    when binding the schema. Timestamp export requires the instant to fit signed
        28    64-bit nanoseconds.
        29
        30    `Schema::make` copies names and metadata. A schema addresses columns by
        31    ordinal and permits duplicate names. Use `Array::fixed` or `Array::variable`
        32    for existing buffers and `Array::copy` for transient text or binary spans.
        33    Use `RecordBatch::make` to validate the column types and lengths.
        34
        35    ## Reading and retention
        36
        37    A reader moves a batch into its callback. Compatible raw buffers borrow
        38    input bytes through callback return. Converted and decompressed allocations
        39    move with the batch. A slice shares compatible backing.
        40
        41    ```cpp
        42    Zarrow::RecordBatch saved;
        43    Zarrow::BatchFn consume{[&saved](Zarrow::RecordBatch batch) {
        44      if (!batch.rows()) return;
        45
        46      auto venue = batch.columns()[1].text(0);
        47      // Read venue now, or copy just this value into an owning string.
        48      ZtString<ZtStringHeapID<"Example.Venue">> ownedVenue{venue};
        49
        50      batch.own();
        51      saved = ZuMv(batch);
        52    }};
        53    ```
        54
        55    Call `own()` before retaining a batch or slice beyond the callback.
        56    It detaches borrowed buffers and leaves owned allocations in place.
        57    `StreamReader::feed` accepts arbitrary fragments. Call `finish()` on
        58    transport EOF. Use `FileReader` with an owned bounded image or a path and
        59    published length. Indexed reads decode the selected record directly. A
        60    callback can close the file reader while its input remains stable.
        61
        62    ## Writing and codecs
        63
        64    The writers accept an `OutputFn` and a fixed schema. The sink receives
        65    immutable output storage and a completion callback. A writer accepts one
        66    operation at a time. The sink retains its buffer through partial writes and
        67    settles the completion once. The writer retains the submitted batch until
        68    settlement. Call `finish()` to emit the stream terminator or complete the
        69    file footer. Publish the file after that operation completes.
        70
        71    Pass `Compression::Plain`, `Compression::Lz4` or `Compression::Zstd`.
        72    Configure paths to the corresponding installed Zcomp modules through
        73    `Options::lz4` and `Options::zstd`. Plain IPC and raw fallback reads need
        74    no codec module. The IPC body uses complete LZ4 or Zstandard frames.
    2. (in the rx thread continuation) post a teardown continuation on the tx thread to drain tx activity
    3. (in the tx thread continuation) complete the teardown and release object ownership
    - do NOT block except in the main thread, this is async continuation code
    - I/O buffers, queued lambdas etc. are populous short-lived objects owned by fewer longer-lived objects such as connections/links/sessions/streams
      - populous short-lived objects should not hold reference counts back to their owners, this anti-pattern:
        - causes reference-count churn in the owner
        - risks ownership cycles
      - such back-pointers should be raw pointers (example: `ZiIOBuf::owner`)
      - owners are responsible for draining all activity using orderly teardown as described above, ensuring that objects with stale backpointers cannot outlive their owners
    
    ### Slow Receivers
    If a slow receiver causes backpressure on a sender that sustains faster sending, the sender's tx buffer capacity will eventually be exceeded. With the kernel TCP stack, the limit is the usual socket buffer size. With `zutcp`, the limit is the tx buffer pool size. In either case, exceeding tx buffer capacity should close the connection. Do NOT implement blocking/waiting/propagating backpressure onwards - a slow receiver should NOT disrupt tx to other receivers.
     M TODO.md
     M zcomp/lz4/UPSTREAM.md
    ?? arc/zcomp/001_sizing_api_audit/2026-12-17_DRIFT_REPORT.md
    ?? arc/zdf/013_zcomp/
    ?? arc/zdf_cuda/
    -rwxr-xr-x 1 ubuntu ubuntu 438 Dec 17 18:53 scripts/zverify
    # 017 · Zdf public API review, December 10–16
    
    Compared the public Zdf headers before December 10 (`94d419cce`) with
    the December 16 implementation (`a59ccb610`), the phase decisions and
    repository callers. The review covers the dataframe, series and store
    interfaces. External applications may have additional callers.
    
    The [read contract](../../../zdf_db/README.md#reading-rows-and-columns)
    limits borrowing to callback execution. The separate owning tuple read
    and its two wrapper classes were removed along with their dedicated
    test cases.
    
    ## Naming follow-up
    
    Both [series overloads](../../../zdf_db/src/ZdfDBColumn.hh#L609) now use
    `locate()` for a single offset search, consistent with
    [`DataFrame::locate()`](../../../zdf_db/src/ZdfDBTable.hh#L121). The callback
    aliases are `LocateFn` and the result is `LocateResult`. The series
    callback receives the result alone. The dataframe callback also receives
    the captured end. `seek()` and `find()` still start readers.
    
    [`DataFrame::key()`](../../../zdf_db/src/ZdfDBTable.hh#L94) now returns the
    namespace and name as a `const FrameKey &`. Applications can pass it
    directly to `openDF()`. The [length-prefixed encoding](../../../zdf_db/src/ZdfDBStore.cc#L211)
    stays private to Zdf for shard routing, caching, component series names
    and diagnostics.
    
    ## Direct dataframe operations
    
    Applications call `read<T>()`, `follow<T>()` and `write<T>()` directly on
    the dataframe. The default object is the dataframe's `ZfVTuple`.
    The overloads taking `ZfVSchema *` support either native objects or runtime
    tuples. The [reader and writer](../../../zdf_db/src/ZdfDBTable.hh) keep the mapping
    private. Followers retain it through the delivery callback. Read schemas
    select fields by ID. Writers still require a complete ordered match.
    This replaces the public binding classes and their factory methods.
    
    ## Offline insertion
    
    Inserting before the end requires exclusive access to the dataframe and
    its series. The loader finishes reads and stops subscriptions first.
    Zdf no longer counts reads, defers insertion until they finish, checks
    frame edit flags in the read path or rewinds followers. The public
    notification switch and frame edit queries were removed.
    
    A [tail insertion](../../../zdf_db/src/ZdfDBColumn.hh#L990) uses the series
    writer's append path. The dataframe writer validates ordered keys before
    writing and [notifies followers](../../../zdf_db/src/ZdfDBTable.cc#L848) after the
    tuple is complete. The callback can run inline. As with other appends,
    stop the writer to drain local saves.
    
    ## Public API cleanup
    
    [DataFrame::compatible()](../../../zdf_db/src/ZdfDBTable.hh#L324) is private.
    [Catalog opens](../../../zdf_db/src/ZdfDBStore.cc#L653) and
    [tuple mappings](../../../zdf_db/src/ZdfDBTable.cc#L280) share the comparison of field
    IDs, types, codecs, time roles, index properties and enum or flags maps.
    
    [DataFrame::locate()](../../../zdf_db/src/ZdfDBRead.cc#L98) remains public.
    A file or recovery loader can find a logical insertion rank by an indexed
    [sequence number](../../../zdf_db/test/ZdfFloatTest.cc#L198), even without
    a timestamp. Zdf accounts for the series start. For a primary timestamp,
    `locateTime()` accepts a `ZuTime`, as in
    [Parquet import](../../../zdf_pq/src/ZdfPq.cc#L382). Either search returns
    a rank for `insertAt()`. A loader with a known rank can insert directly.
    
    `FrameWriter` is a value. Use `writer.write(tuple)` and `writer.stop()`.
    The self-returning `operator->()` was removed.
    
    ## Standalone insertion
    
    The [standalone writer](../../../zdf_db/src/ZdfDBColumn.hh#L346) exposes only
    `insertAt(rank, value, done)`. The [`nullGap` argument](../../../zdf_db/src/ZdfDBColumn.hh#L360)
    is private.
    [Dataframe insertion](../../../zdf_db/src/ZdfDBTable.cc#L814) uses this argument
    3:## User
    7:## Assistant
    1247:## Assistant
    3328:## Assistant
    3598:## Assistant
    ✓ • 0ms

## Activity

    $ tail -85 arc/zarrow/000_init/goal.md | cut -c1-212; cat arc/zdf_cuda/000_init/init.md | head -40 | cut -c1-126; rg -n '^(##|[A-Z].+Zdf)' arc/zarrow/000_init/plan.md | head -50; rg -n '([Bb]ulk|[Aa]rrow|[Dd]ataframe)' zdf/TODO | head -30; cat scripts/zverify; rg -n 'Zarrow|Zdf' cmake/ZTargets.cmake; rg -n '.+' arc/zdf/002_compat/victoriametrics.md | grep -i 'stale'
    
    **Backpressure.** Arrow's C Stream interface uses blocking pull iteration. Its bridge should wait on the consuming thread, with bounded outstanding batches. The Zdf shard must remain asynchronous.
    
    **Concurrent insertion.** Zdf currently [pins individual finite reads](zdf/src/ZdfRead.cc#L297), while [positional insertion](zdf/src/Zdf.cc#L618) can shift subsequent offsets. A multi-batch scan needs explicit c
    
    Live following also needs documented replay semantics because [Zdf rewinds followers after late insertion](zdf/src/ZdfRead.cc#L608).
    
    ## 7. Module organization
    
    I would separate the general Arrow implementation from the Zdf binding.
    
    ```text
    zarrow/
      src/
        Zarrow.hh
        ZarrowSchema.hh
        ZarrowArray.hh
        ZarrowBatch.hh
        ZarrowC.hh
        ZarrowIPC.hh
        ZarrowIPC.cc
        ZarrowFile.hh
        ZarrowFile.cc
      test/
      interop/
    
    zdf_arrow/
      src/
        ZdfArrow.hh
        ZdfArrow.cc
        ZdfArrowRead.cc
        ZdfArrowWrite.cc
      test/
      itest/
      interop/
    ```
    
    The dependency graph would be:
    
    ```text
               ZdfArrow
               /      \
             Zdf      Zarrow
              │        /   \
             Zdb     Zfb    Zi
    ```
    
    This also makes Arrow available to other Z applications independently of Zdf.
    
    ## 8. Relationship to Parquet and cuDF
    
    This complements the existing [Parquet adapter](zdf_pq/README.md) and the previous [cuDF analysis](arc/zdf/009_cudf/analysis.md).
    
    ```text
                             Zdf
                          /       \
                     ZdfPq       ZdfArrow
                       │             │
                    Parquet       Zarrow
                                 /   |   \
                             IPC   C Data  C Stream
                                     │
                             External analytics
    ```
    
    Arrow becomes the common in-memory interchange representation. Parquet remains useful for compressed archival storage.
    
    A future GPU adapter could reuse the Arrow type mapping and batch construction, with device-specific allocation and transfer handled separately.
    
    ## 9. Implementation sequence
    
    | Phase | Deliverable |
    |---|---|
    | 0 | Arrow schema, arrays, record batches and validity bitmaps |
    | 1 | C Data Interface and Zdf bounded projection export |
    | 2 | Asynchronous scans, C Stream Interface and batch import |
    | 3 | Native uncompressed IPC stream reader and writer using Zfb |
    | 4 | IPC files, memory-mapped reads and Zdf load/save |
    | 5 | Live following, additional types and performance optimization |
    
    I would use Apache Arrow C++ or PyArrow solely as an optional independent interoperability test peer, following the existing [`zdf_pq/interop`](zdf_pq/interop/README.md) precedent. Production builds would acquire
    
    **My recommendation is to start with `Zarrow`'s in-memory representation and C Data Interface.** That delivers useful interoperability immediately, establishes the ownership and conversion contracts, and provides
    
    The production implementation can remain entirely within Z, with no changes to Zdf's compressed storage format.
    1. create an empty skeleton module `zdf_cuda` / `ZdfCUDA` that depends on `zdf`
    2. using `../cudf` as a reference and mapping `table` to `ZdfCUDA::DataFrame`, `column` to `ZdfCUDA::Series`, populate `zdf_cu
      - cuDF format in-memory
    7:## Overview
    35:## The Problem
    48:## Goals
    110:## Non-Goals
    128:## Technical Plan
    130:### One batch model for live and stored data
    159:### Native API and ownership
    173:#### Callback lifetimes
    229:### Import and export
    279:### Strings and dictionary versions
    313:### IPC metadata, streams and files
    363:### Compression with Zcomp
    396:### Live shared memory and teardown
    442:### Heap accounting
    459:## Alternatives Considered
    466:### Library and ownership
    475:### Representation
    485:## Detailed Implementation Plan
    503:### 1. Share a native batch without Zdf
    546:An ordinary consumer must link without Zdf, a codec plugin, an Apache
    549:### 2. Exchange normalized columns through a plain stream
    605:### 3. Retain dictionary versions and seek in files
    635:### 4. Deliver live batches and exercise compressed IPC
    689:### 5. Verify independently and publish the interface
    #!/usr/bin/env node
    import { spawnSync } from 'node:child_process';
    
    process.env.ZVERIFY_ROOT = "/home/ubuntu/src/z";
    const result = spawnSync("/usr/bin/node",
      ["/home/ubuntu/src/z/deps/pnpm/zverify/pnpm-42cfe88f20460ca6dc94/cli", ...process.argv.slice(2)], { stdio: 'inherit' });
    if (result.error) console.error(result.error.message);
    if (result.signal) process.kill(process.pid, result.signal);
    process.exitCode = result.status ?? 1;
    21:Preserve the Prometheus stale-marker NaN bit pattern at ingress. Verify it through compression, reload and the selected upstream read behavior. Use a counted read or an explicit marker representation so a data NaN cannot be mistaken for the legacy Zdf callback's historical-end sentinel. Choose an explicit policy matching the reference settings for duplicate samples, deduplication interval and reads during retries. With deduplication disabled, an indiscriminate timestamp upsert would change raw storage behavior. Independent senders and backfills can arrive out of order even when one sender orders a series. Append those samples at the next offsets. For raw export, filter on the wire sample timestamp. A secondary index can accelerate sample-time range requests over long histories. [Remote Write stale markers and ordering](https://prometheus.io/docs/specs/prw/remote_write_spec/) · [Zdf read interfaces](../../../zdf_db/README.md#reading-and-aligning-columns) · [VictoriaMetrics deduplication](https://docs.victoriametrics.com/victoriametrics/#deduplication)
    25:Prometheus-compatible `/api/v1/query` and `/api/v1/query_range` evaluate expressions at instants or regular steps. Raw stored samples alone cannot answer them. Even a selector needs lookback and staleness behavior. Rates require range windows and counter-reset handling. Joins, rollups and MetricsQL extensions expand the evaluator further. Grafana also uses label and series discovery. Remote Write 2.0, native histograms and the VictoriaMetrics cluster's tenant-specific insert/select paths are separate compatibility commitments. [Prometheus query API](https://prometheus.io/docs/prometheus/latest/querying/api/) · [MetricsQL](https://docs.victoriametrics.com/victoriametrics/metricsql/) · [Cluster API](https://docs.victoriametrics.com/victoriametrics/cluster-victoriametrics/)
    ✓ • 0ms

## Activity

    $ sed -n '103,169p;459,484p' arc/zarrow/000_init/plan.md; nl -ba zdf/src/Zdf.cc | sed -n '119,185p;243,303p'; rg -n -i 'epoch|direct|binding|zdf|series' zdf_pq/src/ZdfPq.cc | tail -46; nl -ba zdf/README.md | sed -n '368,391p'; rg -n 'size_t|.+' zarrow/src/ZarrowConvert.cc | head -70; ls -al arc/zdf | tail -9; git log -3 --oneline; cat docs/build.md | sed -n '129,150p'; scripts/zverify --help | head -56
       its workspace. Zarrow supplies input and output spans and handles
       Arrow framing, lengths, padding and the choice to store a buffer
       uncompressed. Verify that plain IPC works without either plugin.
       The plugins use [in-tree Z ports](../../zcomp/000_init/plan.md)
       of the C algorithms. Zarrow adds no direct dependency on `libzstd`
       or `liblz4`.
    
    ## Non-Goals
    
    - Lossless reconstruction of the input Arrow representation after
      normalization is out of scope. `zarrow` owns Arrow validity conversion,
      canonical Z values and IPC framing. Codec implementations remain
      in Zcomp.
    - Recording into Zdf is outside this plan. In the other direction, the
      separate `zdf_arrow` adapter owns [replay and live follow from Zdf](design_draft.md#live-follow),
      projection, Zdf epoch conversion and series decompression. This plan
      leaves Zdf storage, readers and writers unchanged.
    - Applications decide admission, memory budgets, batch retention and
      any queueing. Transports coordinate live shared-memory reuse and
      remote confirmation. The library owns format bounds and local errors.
    - The release excludes the Arrow C interfaces, shared heap allocation,
      GPU exchange, Parquet conversion, query
      execution and full coverage of Arrow types and extensions.
    - No compatibility shims or migration of earlier storage formats.
    
    ## Technical Plan
    
    ### One batch model for live and stored data
    
    Add the `arrow` component in [the component registry](../../../cmake/ZComponents.cmake).
    Install `<zof/Zarrow.hh>` and export `Z::arrow`. Use the existing Z
    foundation, `fb` and `comp`. Keep the codec plugins selectable at
    deployment. The subscriber must build with `df` and `db` deselected.
    
    ```text
    publisher ── Arrow IPC over a stream or shared memory ──┐
    IPC file ── selected block and its dictionaries ────────┤
                                                           v
                             verify metadata and ranges → decode buffers
                                                           |
                                                normalize to Z values
                                                           |
    native Z columns ── build ───────────────────────→ RecordBatch
                                                           |
                             ┌─────────────────────────────┼─────────────┐
                             v                             v             v
                       live consumer                 IPC writer     recorder
                       (Zarrow only)                 stream/file    (+ Zdf)
    ```
    
    The recorder receives the same normalized batch as any other consumer.
    The subscriber can also connect to an independent Arrow publisher that
    has never used Zdf. The transport supplies bytes and ownership guarantees.
    It handles discovery, attachment and notification. The Arrow reader
    handles a schema, dictionary updates, batches and completion.
    
    ### Native API and ownership
    
    Expose these types in `Zarrow`. Keep the wire schema and conversion
    instructions private to the reader and writer.
    
    | Proposed API | Contract |
    | --- | --- |
    | `Schema`, `Field` | Hold ordered field names, normalized [Z field types](../../../zf/src/ZfStruct.hh), dictionary attributes and compatible key/value metadata. Address columns by ordinal so duplicate names remain distinct. |
    | `Array`, `Dictionary` | Provide typed read-only values, null tests and string or byte spans. A dictionary array holds signed 32-bit codes and an immutable label dictionary. |
    | `RecordBatch` | Hold the schema, row count and equal-length arrays. Validate types, ranges and lengths at construction. `slice(first, count)` checks bounds and preserves each buffer's ownership. |
    | `StreamReader` | Accept ordered byte ranges with their owners through `feed`. Publish the normalized schema once, then invoke a batch callback for each complete record batch. Expose `finish` for transport EOF and `cancel` for local cancellation. |
    ## Alternatives Considered
    
    The [reviewed design](design_draft.md#alternatives-considered) chose
    one batch model for Z components and IPC. Zarrow pays for that choice
    by maintaining the supported wire layouts and testing both directions
    against an independent implementation.
    
    ### Library and ownership
    
    | Alternative | Benefit | Reason for rejection |
    | --- | --- | --- |
    | Link an external Arrow runtime | Reuse existing readers, writers and type coverage. | Rejected by author: vertical integration and heap tracking require a single path through Z allocation, Zfb and Zi. An external C++ runtime also violates the dependency policy. |
    | Build only a Zdf exporter | Ship the first trade export with less code. | Rejected by author: a live subscriber must be able to receive a feed directly from a shared-memory publisher without installing Zdf. |
    | Keep separate native and IPC batch models | Optimize each layout independently. | Rejected by author: a second batch would duplicate ownership rules and could force copies even for compatible columns. Private wire metadata suffices for conversion. |
    | Call the external Zstandard and LZ4 C libraries directly | Access each library's full codec API. | Rejected by author: Zcomp already supplies both frame formats, reusable worker instances and tracked workspaces. Direct integration would duplicate setup and accounting. |
    
    ### Representation
    
    | Alternative | Benefit | Reason for rejection |
    | --- | --- | --- |
    | Retain Arrow values until a consumer requests Z values | Preserve distinctions such as valid NaN versus null for re-export. | Rejected by author: every consumer must receive normalized Z values on first delivery. This deliberately loses distinctions that Z sentinels cannot express. |
    | Preserve every offset and dictionary index width | Borrow more mapped buffers and address larger payloads. | Rejected by author: signed 32-bit offsets and indices give consumers one layout. Import pays for conversion and rejects overflow. |
    | Encode 128-bit integers as tagged Decimal256 | Carry the full integer range between peers that preserve the tag. | Rejected by author: losing the tag changes the interpretation. Every decimal follows the same `ZuDecimal` rule. |
    | Convert calendar intervals to nanoseconds | Accept more SQL column types. | Rejected by author: months and local days can require calendar context. Fixed durations alone give an unambiguous elapsed time. |
    | Preserve unzoned clock readings as a distinct timestamp type | Preserve the publisher's uncertainty about the time zone. | Rejected by author: the Z representation uses one UTC convention. A producer sending local clock readings must resolve them first. |
    
       119      auto slot = m_factory.lookup(id);
       120      return slot >= 0 ? m_slots[slot] : NoSeries;
       121    }
       122
       123    static Event fieldError(ZuCSpan field, const char *reason)
       124    {
       125      return ZeEXCEPT(Error, "Zdf", ([id = FrameString{field}, reason](auto &s) {
       126        s << id << ": " << reason;
       127      }));
       128    }
       129
       130    Event DataFrame::describe(const ZfVSchema *schema, SeriesList &list)
       131    {
       132      if (!schema || !schema->allocFn)
       133        return ZeEXCEPT(Error, "Zdf", "unfinished dataframe schema");
       134      bool haveTime = false;
       135      for (unsigned i = 0; i < schema->fields.length(); ++i) {
       136        auto field = schema->fields[i];
       137        if (!(field->props & Prop::Series())) continue;
       138        auto props = field->props | field->type->props;
       139        auto delta = bool(props & Prop::Delta());
       140        auto delta2 = bool(props & Prop::Delta2());
       141        if (delta && delta2) return fieldError(field->id, "conflicting delta codecs");
       142        SeriesInfo info;
       143        info.field = field;
       144        info.slot = i;
       145        switch (field->type->code) {
       146          case TC::Int8: case TC::UInt8:
       147          case TC::Int16: case TC::UInt16:
       148          case TC::Int32: case TC::UInt32:
       149          case TC::Int64: case TC::UInt64:
       150          case TC::Int128: case TC::UInt128:
       151        info.codec = delta2 ? Codec::IntDelta2 : delta ? Codec::IntDelta : Codec::Int;
       152        break;
       153          case TC::Decimal:
       154        info.codec = delta2 ? Codec::Delta2 : delta ? Codec::Delta : Codec::Plain;
       155        break;
       156          case TC::String:
       157        if (delta || delta2 || (props & Prop::Index()))
       158          return fieldError(field->id, "strings cannot use Index, Delta or Delta2");
       159        info.codec = field->keys ? Codec::Sym : Codec::Str;
       160        break;
       161          case TC::Bytes:
       162        if (delta || delta2 || (props & Prop::Index()))
       163          return fieldError(field->id, "bytes cannot use Index, Delta or Delta2");
       164        info.codec = Codec::Bytes;
       165        break;
       166          case TC::Float:
       167        if (delta || delta2) return fieldError(field->id, "invalid floating-point codec");
       168        info.codec = Codec::Float;
       169        break;
       170          case TC::Time:
       171        if (delta2) return fieldError(field->id, "invalid time codec");
       172        info.codec = Codec::Time;
       173        info.primary = props & Prop::Index();
       174        if (info.primary && haveTime)
       175          return fieldError(field->id, "duplicate primary timestamp");
       176        haveTime |= info.primary;
       177        break;
       178          default:
       179        return fieldError(field->id, "unsupported series type");
       180        }
       181        list.push(ZuMv(info));
       182      }
       183      return list ? Event{} : ZeEXCEPT(Error, "Zdf", "empty series list");
       184    }
       185
       243        f.field->set.set<Code>(o, f.slot, time);
       244          } else if constexpr (Code == TC::String) {
       245        f.field->set.set<Code>(o, f.slot, v.p<ZuCSpan>());
       246          } else if constexpr (Code == TC::Bytes) {
       247        f.field->set.set<Code>(o, f.slot, v.p<ZuBSpan>());
       248          } else if constexpr (Code == TC::Float) {
       249        f.field->set.set<Code>(o, f.slot, v.p<double>());
       250          } else if constexpr (Code == TC::Decimal) {
       251        f.field->set.set<Code>(o, f.slot, v.p<ZuDecimal>());
       252          } else {
       253        const auto value = v.p<int128_t>();
       254        using T = decltype(f.field->get.get<Code>(o, f.slot));
       255        T integer = ZuCmp<T>::null();
       256        if (!ZuNull(value)) {
       257          if constexpr (Code == TC::UInt128) {
       258            if (value < 0) return false;
       259          } else if (value < int128_t(ZuCmp<T>::minimum()) ||
       260                     value > int128_t(ZuCmp<T>::maximum())) {
       261            return false;
       262          }
       263          integer = T(value);
       264        }
       265        f.field->set.set<Code>(o, f.slot, integer);
       266          }
       267          return true;
       268        };
       269      }
       270    }
       271
       272    DataFrame::Mapping::Mapping(DataFrame *df, ZfVSchema *schema, bool writing, SeriesIndex time) :
       273      m_df{df}, m_schema{schema}
       274    {
       275      const bool externalTime = time != NoSeries;
       276      const bool project = !writing && !externalTime && schema != df->schema();
       277      const auto &list = df->seriesList();
       278      DataFrame::SeriesList candidate;
       279      m_error = DataFrame::describe(schema, candidate);
       280      if (!!m_error) return;
       281      if ((externalTime && (time >= list.length() || !list[time].primary)) ||
       282          (!project && candidate.length() + externalTime != list.length())) {
       283        m_error = ZeEXCEPT(Error, "Zdf", "incompatible tuple schema");
       284        return;
       285      }
       286      for (unsigned i = 0; i < candidate.length(); ++i) {
       287        auto &c = candidate[i];
       288        auto index = project ? df->seriesIndex(c.field->id) :
       289          i + unsigned(time != NoSeries && i >= time);
       290        if (!writing && index < list.length() && c.field->type->code == TC::String &&
       291        list[index].field->type->code == TC::String) c.codec = list[index].codec;
       292        if (index >= list.length() || !DataFrame::compatible(list[index], c)) {
       293          m_error = fieldError(c.field->id, "incompatible tuple field");
       294          return;
       295        }
       296        for (auto mapped : m_selection)
       297          if (mapped == index) {
       298        m_error = fieldError(c.field->id, "repeated output field");
       299        return;
       300          }
       301        Field field;
       302        field.field = c.field;
       303        field.slot = c.slot;
    7:#include <zof/ZdfPq.hh>
    12:#include <zof/ZdfStore.hh>
    14:#include "ZdfPqWire.hh"
    16:namespace ZdfPq {
    20:using namespace Zdf;
    22:namespace Role { enum { Time, ID, Constant, Series }; }
    24:struct Binding {
    31:friend inline ZuStringT<"ZdfPq.Import"> ZmHeapID(Import *);
    33:  using Layout = ZtArray<Binding, ZtArrayHeapID<"ZdfPq.Layout">>;
    34:  using Slots = ZtArray<unsigned, ZtArrayHeapID<"ZdfPq.ConstantSlots">>;
    49:    return ZeEXCEPT(Error, "ZdfPq", ([field = FrameString{name}, why](auto &s) {
    55:  static bool isSeries(const Binding &b) {
    56:    return b.role == Role::Time || b.role == Role::Series;
    91:      unsigned role = Role::Series;
    107:      m_layout.push(Binding{i, role, code});
    111:    ZuSort(m_layout.data(), m_layout.length(), [fields](const Binding &l, const Binding &r) {
    124:      const Binding *input = nullptr;
    132:      bool series = props & Prop::Series();
    133:      bool id = !series && (field->keys & 1);
    135:      input->code != field->type->code || series != isSeries(*input) ||
    153:      if (isSeries(b)) props |= Prop::Series();
    198:      auto epoch = self->m_options.epoch;
    199:      if (!epoch.type()) epoch = ZuTime{int64_t(1577836800)};
    202:    OpenMode::CreateIfMissing, epoch, self->m_tuple.ptr(),
    208:    auto index = frame.seriesIndex(m_options.time);
    209:    auto time = frame.series<TimeSeries>(index);
    212:    finish(ZeEXCEPT(Error, "ZdfPq", ([
    213:      time = m_timeValue, epoch = frame.epoch()
    215:      s << "event time " << time << " is outside the frame offset range at epoch " << epoch;
    220:  void fill(bool series) {
    224:      if (series != isSeries(b)) continue;
    333:    auto index = m_frame->seriesIndex(m_options.time);
    336:    auto series = m_frame->series<TimeSeries>(index);
    337:    series->read(end - start - 1, {&m_tailOffset, 1}, [
    338:      self = ZmRef{this}, series
    345:      self->m_tail = series->time(self->m_tailOffset);
    473:void load(Zi::Path path, Zdf::Store &store, LoadOptions options, LoadFn done)
    479:} // namespace ZdfPq
       368    ## Writing tuples
       369
       370    Acquire a writer on the dataframe shard. Use `write<Tick>()` for a native
       371    object or `write()` for a `ZfVTuple` using the dataframe's schema. The
       372    writer checks the complete ordered series list once at acquisition.
       373
       374    ```cpp
       375    Tick tick{100, ZuTime{"2026/12/16"}, 101.5, 20, "XNAS", "New order", {}};
       376    df->write<Tick>(
       377      [tick](Zdf::FrameWriter<Tick> writer) {
       378        if (writer.write(tick)) writer.stop([] { /* Writes have settled. */ });
       379      },
       380      [](ZeException error) { ZiLogEvent(ZuMv(error)); });
       381    ```
       382
       383    A busy series makes acquisition return false. An accepted request completes
       384    through its ready or error callback. The writer appends to each series in
       385    order. An error can leave an earlier series advanced. Followers
       386    receive only completed tuples. Repair a short series with its direct writer,
       387    stop that writer, and acquire a new dataframe writer once all logical ends agree.
       388
       389    Zdf stages symbol labels and direct text and binary values before
       390    advancing any series. It checks dictionary budgets, direct value
       391    lengths, integer conversions and timestamp offsets. A validation error
    1://  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    2://  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    4:// This code is licensed by the MIT license (see LICENSE for details)
    6:#include <math.h>
    8:#include "ZarrowIPC.hh"
    10:namespace Zarrow {
    12:static bool variable(const Wire::Layout &layout)
    13:{
    14:  return !layout.index && (layout.type == ZfFieldTC::String || layout.type == ZfFieldTC::Bytes);
    15:}
    17:unsigned buffers(const Wire::Layout &layout)
    18:{
    19:  return variable(layout) ? 3 : 2;
    20:}
    22:static bool bit(ZuBSpan span, uint64_t row)
    23:{
    24:  return span[row>>3] & (1U<<(row & 7));
    25:}
    27:static void setBit(ZuSpan<uint8_t> span, uint64_t row)
    28:{
    29:  span[row>>3] |= 1U<<(row & 7);
    30:}
    32:static int64_t signedInt(const uint8_t *p, unsigned size)
    33:{
    34:  switch (size) {
    35:    case 1: return int8_t(*p);
    36:    case 2: return Zfb::read<int16_t>(p);
    37:    case 4: return Zfb::read<int32_t>(p);
    38:    default: return Zfb::read<int64_t>(p);
    39:  }
    40:}
    42:static uint64_t unsignedInt(const uint8_t *p, unsigned size)
    43:{
    44:  switch (size) {
    45:    case 1: return *p;
    46:    case 2: return Zfb::read<uint16_t>(p);
    47:    case 4: return Zfb::read<uint32_t>(p);
    48:    default: return Zfb::read<uint64_t>(p);
    49:  }
    50:}
    52:static Result<Array> text(
    53:  const Wire::Layout &layout, uint64_t rows, ZuBSpan valid, BodyReader &body, unsigned heap)
    54:{
    55:  const auto size = unsigned(layout.width);
    56:  if (rows >= SIZE_MAX/size || rows >= SIZE_MAX/sizeof(int32_t))
    57:    return error(Error::Overflow, "IPC offsets", "row count");
    58:  auto n = (rows + 1)*size;
    59:  auto offsets = body.buffer(rows ? n : 0, n, size, heap);
    60:  if (offsets.is<ZeException>()) return offsets.p<ZeException>();
    61:  auto payload = body.buffer(0, INT64_MAX, 1, heap);
    62:  if (payload.is<ZeException>()) return payload.p<ZeException>();
    63:  auto &off = offsets.p<Buffer>(), &data = payload.p<Buffer>();
    64:  auto bytes = off.bytes();
    65:  if (bytes && bytes.length() != n)
    66:    return error(Error::Invalid, "IPC offsets", "offset extent");
    67:  auto get = [bytes, size](uint64_t i) {
    68:    return bytes ? signedInt(bytes.data() + i*size, size) : int64_t(0);
    69:  };
    70:  int64_t start = get(0), prev = start;
    71:  if (start < 0 || uint64_t(start) > data.bytes().length())
    72:    return error(Error::Invalid, "IPC offsets", "initial offset", 0);
    74:  uint64_t length = 0;
    75:  bool compact = false;
    76:  for (uint64_t i = 0; i < rows; ++i) {
    77:    auto next = get(i + 1);
    78:    if (next < prev || uint64_t(next) > data.bytes().length())
    79:      return error(Error::Invalid, "IPC offsets", "offset range", i);
    80:    if (valid && !bit(valid, i)) compact |= next != prev;
    81:    else {
    82:      uint64_t width = next - prev;
    drwxrwxr-x  2 ubuntu ubuntu 4096 Dec 16 19:37 011_strings
    drwxrwxr-x  2 ubuntu ubuntu 4096 Dec 16 21:38 012_csnappy
    drwxrwxr-x  2 ubuntu ubuntu 4096 Dec 16 22:17 013_zcomp
    drwxrwxr-x  3 ubuntu ubuntu 4096 Dec 17 19:06 014_bytes
    drwxrwxr-x  2 ubuntu ubuntu 4096 Dec 16 23:26 015_projected_tuples
    drwxrwxr-x  2 ubuntu ubuntu 4096 Dec 16 23:30 016_terminology
    drwxrwxr-x  2 ubuntu ubuntu 4096 Dec 17 13:07 017_api_review
    drwxrwxr-x  2 ubuntu ubuntu 4096 Dec 17 18:50 018_parquet_zcomp
    -rw-rw-r--  1 ubuntu ubuntu 1435 Dec 17 18:50 index.md
    425f6133e [zdb,zdb_sl] Name array heaps in database tests
    7d01be274 [zdb,zdb_sl] Align member and field declarations
    774998b9a verification skill improved
    The verifier removes its scratch directory after a successful run and keeps
    it on failure.
    
    Use `--components u --consumer u` for the standalone Zu SDK, or
    `--components mcp --consumer mcp` to verify the MCP and JSON-RPC consumers.
    Use `--components 'tcp;quic' --consumer network` for TCP, TLS, QUIC, and D-Bus.
    Use `--components 'tc_app;um' --consumer telemetry` for Ztc, ZtcApp, and Zum.
    Use `--components gtk --consumer gtk` for GTK or
    `--components db_sl_inspect --consumer sqlite-inspect` for the SQLite
    inspection extension. On Linux, `--components 'packet;utcp' --consumer packet`
    checks the installed AF_PACKET and AF_XDP plugins and the Zutcp API.
    On Linux, SDKs installed with `CMAKE_INSTALL_LIBDIR=lib64` place their CMake
    configuration in `share/cmake/zof` so `CMAKE_PREFIX_PATH` can find it.
    
    ### Module layout
    - The Z modules are bundles of libraries and programs
    - Every Z module is succinctly named `z*`, e.g. `zu`, `zdb`
    - Z libraries scope naming with a corresponding prefix, e.g. `Zu`, `Zdb`
    - Every Z module has these required subdirectories:
      - `src`: library and program source code
      - `test`: unit tests using `ZuTest`/`ZuTestUtil` and emitting TAP
    - A module may also have these optional subdirectories when it has content of
    Usage: zverify [OPTION]... [PATH ...]
           zverify --clean [--root CHECKOUT] [--json]
    Pass files or directories relative to the selected checkout.
    
    Verification:
          --root CHECKOUT      Select a checkout
          --change BASE        Check files changed since BASE
          --module ZMODULE     Select a module (repeatable)
          --apply              Apply eligible C++ repairs
          --clean              Remove previous logs from .zverify
          --json               Print the structured report
          --tap                Print TAP with one catalog plan per file
    
    Scheduling:
      -j, --jobs N             Run up to N checks concurrently (default: 1)
          --rules RULE         Schedule matching files with seq=GLOB or par=GLOB
          --reverse            Reverse the file order
      -s, --shuffle            Shuffle the file order
    
    Display:
      -c, --color              Enable color (disable with --nocolor)
          --count, --nocount   Enable or disable live counts
          --directives         Show assertions with TAP directives
      -x, --expand N           Use the expanded console width
      -f, --failures           Show failing assertions
          --formatter NAME     Select TAP::Formatter::Console or TAP::Formatter::File
          --normalize          Normalize displayed TAP assertions
      -o, --comments           Show TAP comments
      -p, --parse              Show all TAP parse errors
          --poll MS            Refresh live counts every MS milliseconds
      -q, --quiet              Suppress TAP details
      -Q, --QUIET              Show the summary only
          --timer              Show per-file elapsed times
          --utf, --noutf       Use Unicode or ASCII indicators
      -v, --verbose            Show TAP output
          --width N            Set the progress display width
    
    Configuration:
          --norc               Skip zprove's default options files
          --rc FILE            Load options from FILE
      -h, --help               Display this help and exit
    ✓ • 0ms

## Activity

    $ rg -n 'function\(|macro\(|closure|include\(' cmake/ZComponents.cmake; nl -ba zarrow/src/ZarrowStream.cc | sed -n '185,242p'; rg -n 'Zarrow|Arrow' zdf/src zdf_pq/src; rg -n '(Zdf|Zdb)' zarrow/src; nl -ba zdf/src/ZdfRead.cc | sed -n '815,861p'; rg -n 'Zarrow|zarrow' docs/dependencies.md; sed -n '1,90p' docs/testing.md | tail -38; rg '^##' docs/testing.md
    129:function(z_component_name input output)
    138:endfunction()
    140:function(z_visit_component name stack result)
    160:endfunction()
    162:function(z_resolve_components result)
    204:endfunction()
       185        return {};
       186          }
       187          m_need = 8 + m_meta;
       188          continue;
       189        }
       190        if (!m_kind) {
       191          auto result = Wire::frame(subspan(bytes, 8, m_meta));
       192          if (result.is<ZeException>()) return result.p<ZeException>();
       193          const auto &frame = result.p<Wire::Frame>();
       194          if (frame.body > SIZE_MAX - m_need)
       195        return error(Error::Overflow, "IPC stream", "message size");
       196          m_header = frame.header.data() - bytes.data();
       197          m_kind = frame.kind;
       198          m_need += frame.body;
       199          continue;
       200        }
       201        auto body = subspan(bytes, 8 + m_meta, m_need - 8 - m_meta);
       202        auto aligned = body && (uintptr_t(body.data()) & 7) ? copy(Heap::IPC, body) : Buffer{};
       203        auto result = message(Wire::Table{bytes.data() + m_header}, aligned.bytes() ?
       204          aligned.bytes() : body);
       205        if (result.is<ZeException>()) return result;
       206        if (m_staged) {
       207          m_staged = 0;
       208          if (m_stage.bytes.length() > ZmVHeap_DefltMax) m_stage = {};
       209        } else input = subspan(input, m_need, input.length() - m_need);
       210        m_need = 8;
       211        m_meta = 0;
       212        m_kind = 0;
       213      }
       214      return {};
       215    }
       216
       217    Result<> StreamReader::Impl::message(Wire::Table header, ZuBSpan bytes)
       218    {
       219      if (m_kind == Wire::Kind::Schema) {
       220        if (m_binding.schema) return error(Error::Invalid, "IPC stream", "second schema");
       221        auto bound = Wire::bind(header);
       222        if (bound.is<ZeException>()) return bound.p<ZeException>();
       223        m_binding = ZuMv(bound.p<Wire::Binding>());
       224        if (m_schema) m_schema(m_binding.schema);
       225        return {};
       226      }
       227      if (!m_binding.schema) return error(Error::Invalid, "IPC stream", "message before schema");
       228      if (m_kind == Wire::Kind::Dictionary)
       229        return dictionary(m_binding, m_dicts, header, bytes, m_codecs, false);
       230      auto decoded = record(m_binding, m_dicts, header, bytes, m_codecs);
       231      if (decoded.is<ZeException>()) return decoded.p<ZeException>();
       232      if (m_batch) m_batch(ZuMv(decoded.p<RecordBatch>()));
       233      return {};
       234    }
       235
       236    namespace Detail {
       237
       238    static constexpr uint8_t magic[8] = {'A', 'R', 'R', 'O', 'W', '1', 0, 0};
       239    static constexpr uint8_t eos[8] = {255, 255, 255, 255, 0, 0, 0, 0};
       240
       241    static bool matches(const Schema &a, const Schema &b)
       242    {
       815    {
       816      return followTime_(time, new FollowCtrl{this, selection, ZuMv(fn)},
       817        ZuMv(caughtUp), ZuMv(error));
       818    }
       819
       820    ZmRef<FollowCtrl> DataFrame::follow_(
       821      Offset first, ZmRef<FollowCtrl> ctrl, CaughtUpFn caughtUp, ErrorFn error)
       822    {
       823      ZmAssert(invoked());
       824      ctrl->m_caughtUpFn = ZuMv(caughtUp);
       825      ctrl->m_error = ZuMv(error);
       826      if (ctrl->m_valid) {
       827        ctrl->m_replayEnd = ctrl->end();
       828        ctrl->m_next = first == MaxOffset ? ctrl->m_replayEnd : first;
       829      }
       830      run([ctrl]() { ctrl->start(); });
       831      return ctrl;
       832    }
       833
       834    ZmRef<FollowCtrl> DataFrame::followBy_(
       835      SeriesIndex index, SeriesValue key, ZmRef<FollowCtrl> ctrl, CaughtUpFn caughtUp, ErrorFn error)
       836    {
       837      ZmAssert(invoked());
       838      if (!checkKey(*this, index, key)) ctrl->m_valid = false;
       839      ctrl->m_index = index;
       840      ctrl->m_key = ZuMv(key);
       841      return follow_(0, ZuMv(ctrl), ZuMv(caughtUp), ZuMv(error));
       842    }
       843
       844    ZmRef<FollowCtrl> DataFrame::followTime_(
       845      ZuTime time, ZmRef<FollowCtrl> ctrl, CaughtUpFn caughtUp, ErrorFn error)
       846    {
       847      ZmAssert(invoked());
       848      auto index = timeIndex(*this);
       849      if (index == NoSeries || !*time) ctrl->m_valid = false;
       850      else {
       851        ctrl->m_index = index;
       852        ctrl->m_impossible = !timeKey(seriesList()[index], time, ctrl->m_key);
       853      }
       854      auto first = ctrl->m_impossible ? MaxOffset : 0;
       855      return follow_(first, ZuMv(ctrl), ZuMv(caughtUp), ZuMv(error));
       856    }
       857
       858    } // namespace Zdf
    145:Zarrow uses Zfb and Zcomp with the Z foundation. Compressed IPC uses the
    147:SDK is used by the [separately built interoperability peer](../zarrow/interop/README.md).
    
    Build and run specific suites with native CMake and CTest.
    
    ```sh
    cmake --preset gcc-release -DZ_TEST_MODULES=zm -DZ_INTEGRATION_MODULES=zhttp
    cmake --build --preset gcc-release --target zm-unit-tests zhttp-integration-tests
    ctest --preset gcc-release -L '^(zm-unit|zhttp-integration)$' --output-on-failure
    ```
    
    Run an individual test with zprove. Use the generated entry point shown by
    `ctest -V` for tests with fixture-specific settings.
    
    ```sh
    zprove -- build/gcc-release/bin/ZmCacheTest
    zprove -l "$PWD/logs" -- build/gcc-release/bin/ZmCacheTest
    ```
    
    Run test executables from the configured build tree when debugging.
    
    ```sh
    gdb --args build/gcc-release/bin/ZtArrayTest
    valgrind --leak-check=full build/gcc-release/bin/ZtArrayTest
    ```
    
    Shared Valgrind suppression files live in `.valgrind/`. Valgrind does not
    automatically scan this directory; select files explicitly with
    `--suppressions=PATH` (relative to the working directory), or put those options
    in `~/.valgrindrc`, `$VALGRIND_OPTS`, or the current directory's `.valgrindrc`.
    It does not search parent directories for `.valgrindrc`. These reviewed
    exceptions remain opt-in.
    
    The Zu suppression applies to the intentional uninitialized read in
    `ZuCmpTest` on glibc/libstdc++. Use it for that executable.
    
    ```sh
    valgrind --vgdb=no --track-origins=yes --error-exitcode=99 --leak-check=full \
      --suppressions=.valgrind/zu.valgrind.supp build/clang-debug/bin/ZuCmpTest
    ```
    ## Build and run
    ## Environment and fixtures
    ## Zcomp codec tests
    ## Zarrow IPC tests
    ## Zpkt packet tests
    ## Zutcp TCP tests
    ## Logs and cleanup
    ## Test port allocations
    ✓ • 0ms

## Activity

    $ sed -n '124,215p' cmake/ZComponents.cmake; rg -n 'Zarrow IPC tests' docs/testing.md -A18; rg -n '^[A-Za-z]' zarrow/src/Zarrow.hh | head -37; rg -n 'df|db|arrow' cmake/ZComponents.cmake | head -36; cmake --version | head -2
    endforeach()
    foreach(role IN ITEMS unit integration interop benchmark)
      set(Z_ROLE_DEPENDENCIES_${role}_comp comp_snappy comp_lz4 comp_zstd)
    endforeach()
    
    function(z_component_name input output)
      if(input IN_LIST Z_COMPONENT_NAMES)
        set(name "${input}")
      elseif(input MATCHES "^z(.+)$" AND CMAKE_MATCH_1 IN_LIST Z_COMPONENT_NAMES)
        set(name "${CMAKE_MATCH_1}")
      else()
        message(FATAL_ERROR "Unknown Z component: ${input}")
      endif()
      set("${output}" "${name}" PARENT_SCOPE)
    endfunction()
    
    function(z_visit_component name stack result)
      if(name IN_LIST ${result})
        return()
      endif()
      if(name IN_LIST stack)
        list(APPEND stack "${name}")
        message(FATAL_ERROR "Cycle in Z components: ${stack}")
      endif()
      if(name IN_LIST z_disabled)
        message(FATAL_ERROR "Z component ${name} is disabled but required by selection ${stack}")
      endif()
      if(name IN_LIST Z_LINUX_COMPONENTS AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "Z component ${name} requires Linux")
      endif()
      list(APPEND stack "${name}")
      foreach(dependency IN LISTS Z_PUBLIC_${name} Z_PRIVATE_${name} Z_RUNTIME_${name})
        z_visit_component("${dependency}" "${stack}" "${result}")
      endforeach()
      list(APPEND "${result}" "${name}")
      set("${result}" "${${result}}" PARENT_SCOPE)
    endfunction()
    
    function(z_resolve_components result)
      set(z_disabled "")
      foreach(input IN LISTS Z_DISABLED_COMPONENTS)
        z_component_name("${input}" name)
        list(APPEND z_disabled "${name}")
      endforeach()
      set(z_resolved "")
      foreach(input IN LISTS Z_COMPONENTS)
        if(DEFINED Z_BUNDLE_${input})
          foreach(name IN LISTS Z_BUNDLE_${input})
            z_visit_component("${name}" "" z_resolved)
          endforeach()
        else()
          z_component_name("${input}" name)
          z_visit_component("${name}" "" z_resolved)
        endif()
      endforeach()
      foreach(role IN LISTS Z_BUILD_ROLES)
        z_role_enabled("${role}" enabled)
        if(NOT enabled)
          continue()
        endif()
        foreach(input IN LISTS ${Z_ROLE_SELECTOR_${role}})
          z_component_name("${input}" name)
          if(Z_CMAKE_MAKE_COMPONENT AND NOT name STREQUAL Z_CMAKE_MAKE_COMPONENT)
            continue()
          endif()
          z_visit_component("${name}" "" z_resolved)
          foreach(dependency IN LISTS Z_ROLE_DEPENDENCIES_${role}_${name})
            z_visit_component("${dependency}" "${role}:${name}" z_resolved)
          endforeach()
          foreach(selected IN LISTS z_resolved)
            foreach(dependency IN LISTS Z_ROLE_DEPENDENCIES_${role}_${name}_with_${selected})
              z_visit_component("${dependency}" "${role}:${name}" z_resolved)
            endforeach()
          endforeach()
        endforeach()
      endforeach()
      if(NOT z_resolved)
        message(FATAL_ERROR "Select at least one Z component in Z_COMPONENTS")
      endif()
      set("${result}" "${z_resolved}" PARENT_SCOPE)
    endfunction()
    168:## Zarrow IPC tests
    169-
    170-Select `--test-modules zarrow` for batches, conversions, dictionaries and
    171-IPC framing. Select `--integration-modules zarrow` for codec loading,
    172-ownership and shared-memory tests. The codec test receives the build-tree
    173-modules through `ZARROW_LZ4_MODULE` and `ZARROW_ZSTD_MODULE`. Select
    174-`--interop-modules zarrow` and set `ZARROW_PEER` to the absolute path of
    175-the separately built Arrow peer to run the full IPC matrix.
    176-
    177-```sh
    178-cmake --build "$Z_BUILD_DIR" --target zarrow-unit-tests zarrow-integration-tests zarrow-interop-tests
    179-ctest --test-dir "$Z_BUILD_DIR" -L '^zarrow-(unit|integration|interop)$' --no-tests=error --output-on-failure
    180-```
    181-
    182-[Peer setup and invocation](../zarrow/interop/README.md)
    183-
    184-## Zpkt packet tests
    185-
    186-Build `zpkt-unit-tests` and run the `zpkt-unit` CTest label for the plugin
    35:class ZiMultiplex;
    36:namespace Zcomp { struct Codec; }
    38:namespace Zarrow {
    40:template <typename T = void> using Result = ZuUnion<T, ZeException>;
    42:namespace Heap {
    46:ZarrowAPI uint64_t ownedBytes(unsigned heap);
    48:struct KeyValue {
    53:struct Field {
    61:using BatchHeap = ZtArrayHeapID<"Zarrow.Batch">;
    63:class ZarrowAPI Schema : public ZmHeap<Schema>, public ZmObject {
    64:friend inline ZuStringT<"Zarrow.Batch"> ZmHeapID(Schema *);
    65:friend ZmHeap<Schema>;
    67:public:
    74:private:
    83:using SchemaRef = ZmRef<const Schema>;
    85:class ZarrowAPI Buffer {
    86:public:
    97:private:
    102:class Dictionary;
    103:class RecordBatch;
    104:using DictionaryRef = ZmRef<const Dictionary>;
    106:class ZarrowAPI Array {
    107:friend Dictionary;
    108:friend RecordBatch;
    110:public:
    141:private:
    178:class ZarrowAPI Dictionary : public ZmHeap<Dictionary>, public ZmPolymorph {
    179:friend inline ZuStringT<"Zarrow.Dictionary"> ZmHeapID(Dictionary *);
    180:friend ZmHeap<Dictionary>;
    182:public:
    187:private:
    194:using Columns = ZtArray<Array, BatchHeap>;
    196:class ZarrowAPI RecordBatch {
    197:public:
    209:private:
    218:using BatchFn = ZmFn<void(RecordBatch), ZmFnHeapID<"Zarrow.BatchFn">>;
    220:using SchemaFn = ZmFn<void(SchemaRef), ZmFnHeapID<"Zarrow.SchemaFn">>;
    2:set(Z_COMPONENT_NAMES u m t e f i v fb pb grpc dbus db db_mem db_sl db_sl_inspect db_pq df df_pq arrow
    11:set(Z_BUNDLE_sqlite db_sl db_sl_inspect)
    12:set(Z_BUNDLE_postgres db_pq)
    15:set(Z_LINUX_COMPONENTS dbus pkt pkt_afp pkt_xdp pkt_dpdk pkt_sf pkt_mlx utcp)
    31:set(Z_PUBLIC_dbus i)
    32:set(Z_PUBLIC_db fb v)
    33:set(Z_SOURCE_db_mem zdb/src)
    34:set(Z_BINARY_db_mem zdb/mem)
    35:set(Z_PUBLIC_db_mem db)
    36:set(Z_ROLE_DEPENDENCIES_unit_db db_mem)
    37:set(Z_ROLE_DEPENDENCIES_integration_db db_mem)
    38:set(Z_ROLE_DEPENDENCIES_examples_db db_mem)
    39:set(Z_PUBLIC_db_sl db)
    40:set(Z_SOURCE_db_sl_inspect zdb_sl/src)
    41:set(Z_BINARY_db_sl_inspect zdb_sl/inspect)
    42:set(Z_PRIVATE_db_sl_inspect m)
    43:set(Z_ROLE_DEPENDENCIES_integration_db_sl db_mem db_sl_inspect)
    44:set(Z_PUBLIC_db_pq db)
    45:set(Z_ROLE_DEPENDENCIES_integration_db_pq db_mem)
    46:set(Z_PUBLIC_df db)
    47:set(Z_PRIVATE_df comp)
    48:set(Z_ROLE_DEPENDENCIES_unit_df db_mem comp_snappy comp_lz4 comp_zstd)
    49:set(Z_ROLE_DEPENDENCIES_integration_df db_sl comp_snappy comp_lz4 comp_zstd)
    50:set(Z_ROLE_DEPENDENCIES_examples_df db_mem)
    51:set(Z_PUBLIC_arrow i)
    52:set(Z_PRIVATE_arrow fb comp)
    53:set(Z_ROLE_DEPENDENCIES_integration_arrow comp_lz4 comp_zstd)
    54:set(Z_ROLE_DEPENDENCIES_interop_arrow comp_lz4 comp_zstd)
    55:set(Z_PUBLIC_df_pq df)
    56:set(Z_PRIVATE_df_pq comp)
    57:set(Z_RUNTIME_df_pq comp_snappy comp_lz4 comp_zstd)
    58:set(Z_ROLE_DEPENDENCIES_unit_df_pq db_mem)
    59:set(Z_ROLE_DEPENDENCIES_integration_df_pq db_sl)
    60:set(Z_ROLE_DEPENDENCIES_interop_df_pq db_sl)
    61:set(Z_EXPLICIT_ROLE_interop df_pq comp arrow)
    63:set(Z_PUBLIC_tc db)
    cmake version 4.2.3
    
    ✓ • 0ms

## Activity

    $ work=$(mktemp -d /tmp/zdf-arrow-check.XXXXXX)
        cat > "$work/resolve.cmake" <<'EOF'
        cmake_minimum_required(VERSION 3.25)
        include(cmake/ZComponents.cmake)
        function(check selected disabled)
          set(Z_COMPONENTS "${selected}")
          set(Z_DISABLED_COMPONENTS "${disabled}")
          z_resolve_components(resolved)
          message(STATUS "${selected} with [${disabled}] disabled => ${resolved}")
        endfunction()
        check(df arrow)
        check(arrow "df;db")
        check("df;arrow" "")
        list(APPEND Z_COMPONENT_NAMES df_arrow)
        set(Z_PUBLIC_df_arrow df arrow)
        check(df_arrow "")
        EOF
        cmake -P "$work/resolve.cmake"
    -- df with [arrow] disabled => u;m;t;e;f;i;fb;v;db;comp;df
    -- arrow with [df;db] disabled => u;m;t;e;f;i;fb;comp;arrow
    -- df;arrow with [] disabled => u;m;t;e;f;i;fb;v;db;comp;df;arrow
    -- df_arrow with [] disabled => u;m;t;e;f;i;fb;v;db;comp;df;arrow;df_arrow
    ✓ • 0ms

## Assistant

CMake resolves `df` with Arrow disabled and `arrow` with both `df` and `db` disabled. The stronger reason to keep them separate is how they handle data. Decimals and doubles can share buffers, while timestamps, integers and strings need conversion. I’ll record the recommendation and those conversion rules in the Zdf archive.

## Activity

    file changes: Completed · 2 changes
    Add: /home/ubuntu/src/z/arc/zdf/019_arrow_integration/index.md
    # 019 · Arrow integration and bulk operations
    
    **Keep Zdf's native bulk interface. Add an optional `zdf_arrow` adapter
    that depends on both `Z::df` and `Z::arrow`.** Offer
    [`Zarrow::RecordBatch`](../../../zarrow/src/Zarrow.hh#L196) for in-process
    interchange. Use Zarrow's IPC streams and files when exchanging bytes.
    This is a recommendation based on checkout `425f6133e`.
    
    ## Where Arrow helps
    
    The [feed comparison](../002_compat/feed_inputs.md#what-goes-in-the-message-body)
    identifies ClickHouse `ArrowStream` and new feeds controlled at both ends
    as natural uses. A broker message that must survive independent redelivery
    can contain a complete IPC stream with its schema, required dictionaries
    and batches. A continuous connection can amortize that setup across batches.
    Deployed ILP, PostgreSQL COPY, q IPC and Remote Write feeds still need
    their own codecs and acknowledgement rules. For example, distinguish a
    [Prometheus stale marker](../002_compat/victoriametrics.md#storage-fit-and-remaining-work)
    before Zarrow's NaN-to-null conversion loses that distinction.
    
    The case for making Zarrow mandatory is a common schema, slicing and
    ownership model for every consumer. Its build cost is modest. Running
    the [CMake resolver](../../../cmake/ZComponents.cmake#L46) with `arrow`
    disabled resolved `df`. With `df` and `db` disabled it resolved `arrow`.
    Selecting both added only `arrow` to the production dependencies of `df`.
    The [Apache Arrow SDK](../../../docs/dependencies.md#L145) is a test peer.
    
    The deciding cost is converting columns that callers can already consume
    directly. [Zdf bulk reads](../../../zdf_db/src/ZdfDBRead.cc#L232) fill selected,
    caller-owned spans at a common logical offset, including null prefixes for
    later series. A price-only subscriber can provide a `double` array. A
    subscriber comparing labels can read borrowed spans without packing UTF-8
    or building a second dictionary. Making every caller receive a record
    batch would also restrict which integer fields it could read.
    
    ## What the adapter would convert
    
    Bind the projection once from [series descriptors](../../../zdf_db/src/ZdfDBTable.hh#L69)
    and the [declared schema](../../../zdf_db/src/ZdfDBTable.cc#L130). Keep frame identity,
    constants, indexes, epoch and string storage policy under application and
    catalog control. An IPC dictionary alone says nothing about a Zdf key.
    
    | Zdf bulk value | Zarrow native batch | Conversion |
    | --- | --- | --- |
    | `double`, `ZuDecimal` | Same native types | Decode into aligned, adapter-owned arrays and wrap the filled prefix with [`Array::fixed`](../../../zarrow/src/Zarrow.cc#L211). IPC emits Float64 and Decimal128(38,18). |
    | `int128_t` | Signed or unsigned integer through 64 bits | Restore the declared width, sign and null sentinel with [range checks](../../../zdf_db/src/ZdfDBTable.cc#L253). Reject declared Int128 and UInt128 at binding by default. Decimal128(38,18) cannot carry their full range. |
    | Epoch-relative decimal seconds | `ZuTime` | Use [`TimeSeries::time`](../../../zdf_db/src/ZdfDBColumn.hh#L2024) for present values. Check signed Unix nanoseconds on IPC export. Zdf writes require a present time within the frame's offset range. |
    | Direct text and bytes | Int32 offsets and packed payload | [Copy spans](../../../zarrow/src/Zarrow.cc#L262) during delivery. Respect UTF-8 and Zdf's [4,093-byte direct value limit](../../../zdf/README.md#L152) on import. |
    | Symbol labels | Dictionary of UTF-8 with Int32 indices, or plain UTF-8 | Map by label. Keep a separate immutable dictionary version per projected symbol column and extend it as labels arrive. Zdf's [codes are private](../../../zdf_db/src/ZdfDBString.hh#L79). |
    
    [Zarrow normalizes input](../../../zarrow/README.md#values) before the
    adapter sees it. Empty text and binary, NaNs and sentinel collisions can
    become null. Decimal rescaling can truncate or overflow to null. A recorder
    cannot recover those distinctions from a batch. Zarrow handles [IPC validity
    and timestamp encoding](../../../zarrow/src/ZarrowConvert.cc#L315) and
    [dictionary deltas](../../../zarrow/src/ZarrowStream.cc#L308).
    
    ## Integration order
    
    1. **Export a bounded projection.** Follow the [Parquet adapter](../../../zdf_pq/README.md)
       precedent for an optional component. Fix the end offset for a finite
       scan, use [`read`, `readBy` or `readTime`](../../../zdf_db/src/ZdfDBTable.hh#L121)
       to start, then continue by offset. Build batches directly from the
       filled spans. Reuse this conversion for callbacks, files and streams.
    2. **Follow history into live appends.** Use [one bulk subscription](../../../zdf_db/README.md#following-batches)
       to avoid a gap. Keep caught-up local and the stream open. Compare
       `next - filled` with the expected offset to detect retention gaps.
       Finish offline positional inserts before subscribing. Keep late event
       time separate from ordered local write time for the live feed.
    3. **Record incoming batches.** Bind input ordinals to the complete writer
       schema once, rejecting ambiguous names. Resolve dictionary indices to
       labels. Acquire one [frame writer](../../../zdf_db/src/ZdfDBTable.hh#L576) on its
       shard and reuse a tuple across rows. Report the completed prefix and any
       failing row. [Series can advance independently](../../../zdf/README.md#L383).
       A batch conveys neither atomicity nor durable acknowledgement. If
       measurements justify bulk append, add a format-independent input to
       Zdf that preserves validation and completed-tuple notifications.
    
    The [IPC writer](../../../zarrow/src/ZarrowStream.cc#L293) rejects borrowed
    batches and permits one operation at a time. Give compatible buffers a real
    owner and pause the follower until completion before reusing them, or detach
    borrowed buffers with `own()`. Pausing never extends the lifetime of Zdf
    text or bytes. Bound outstanding rows and bytes. On import, own borrowed
    input before posting to another shard.
    
    The [original adapter proposal](../../zarrow/000_init/design_draft.md#live-follow)
    and [Zarrow scope](../../zarrow/000_init/plan.md#non-goals) anticipated this
    split. Verify it with a retained batch across dictionary growth, a pause
    across purge, a late live append during replay, and a failed import followed
    by reopen. Compare native reads, batch delivery and IPC separately for
    latency, allocations and bytes copied. No timings were measured here.
    Update { move_path: None }: /home/ubuntu/src/z/arc/zdf/index.md
    @@ -20 +20,2 @@
     - [018 · Parquet compression through Zcomp](018_parquet_zcomp/index.md) · 2026-12-17
    +- [019 · Arrow integration and bulk operations](019_arrow_integration/index.md) · 2026-12-17

## User

cmake and zconfig concens should not influence this analysis

## Activity

    $ scripts/zverify arc/zdf/index.md arc/zdf/019_arrow_integration/index.md; git diff --check -- arc/zdf/index.md; git diff -- arc/zdf/index.md; git diff --no-index --check /dev/null arc/zdf/019_arrow_integration/index.md; git status --short; cat arc/zdf/019_arrow_integration/index.md
    arc/zdf/019_arrow_integration/index.md ...
    Failed 1/7 subtests
    arc/zdf/013_zcomp:1:1: archive_index_entry: arc/zdf/index.md has no entry for arc/zdf/013_zcomp [proven, AGENTS.md#work-archive]
      related arc/zdf/index.md:1:1
    arc/zdf/013_zcomp:1:1: archive_index_file: Missing arc/zdf/013_zcomp/index.md [proven, AGENTS.md#work-archive]
    arc/zdf/019_arrow_integration/index.md:26:5: local_link_anchor: Fragment "L145" is absent from docs/dependencies.md for "../../../docs/dependencies.md#L145" [proven, arc/skills/000_new_environment/plan.md#deliver-the-documentation-integrity-checker]
      related docs/dependencies.md:1:1
    arc/zdf/019_arrow_integration/index.md:48:152: local_link_anchor: Fragment "L152" is absent from zdf/README.md for "../../../zdf/README.md#L152" [proven, arc/skills/000_new_environment/plan.md#deliver-the-documentation-integrity-checker]
      related zdf/README.md:1:1
    arc/zdf/019_arrow_integration/index.md:74:17: local_link_anchor: Fragment "L383" is absent from zdf/README.md for "../../../zdf/README.md#L383" [proven, arc/skills/000_new_environment/plan.md#deliver-the-documentation-integrity-checker]
      related zdf/README.md:1:1
    arc/zdf/index.md ......................... ok
    arc/zdf/013_zcomp ........................
    Failed 2/7 subtests
        (less 5 skipped subtests: 0 okay)
    
    Test Summary Report
    -------------------
    arc/zdf/019_arrow_integration/index.md (Wstat: 0 Tests: 7 Failed: 1)
      Failed test:  2
    arc/zdf/013_zcomp                     (Wstat: 0 Tests: 7 Failed: 2)
      Failed tests:  5-6
    Files=3, Tests=21, 14496ms wallclock (19972ms usr + 1259ms sys = 21231ms CPU)
    Result: FAIL
    diff --git a/arc/zdf/index.md b/arc/zdf/index.md
    index 0b11797dd..9791a2247 100644
    --- a/arc/zdf/index.md
    +++ b/arc/zdf/index.md
    @@ -18,3 +18,4 @@
     - [016 · Zdf terminology audit](016_terminology/index.md) · 2026-12-16
     - [017 · Zdf public API review](017_api_review/index.md) · 2026-12-17
     - [018 · Parquet compression through Zcomp](018_parquet_zcomp/index.md) · 2026-12-17
    +- [019 · Arrow integration and bulk operations](019_arrow_integration/index.md) · 2026-12-17
     M TODO.md
     M arc/zdf/index.md
     M zcomp/lz4/UPSTREAM.md
    ?? arc/zcomp/001_sizing_api_audit/2026-12-17_DRIFT_REPORT.md
    ?? arc/zdf/013_zcomp/
    ?? arc/zdf/019_arrow_integration/
    ?? arc/zdf_cuda/
    # 019 · Arrow integration and bulk operations
    
    **Keep Zdf's native bulk interface. Add an optional `zdf_arrow` adapter
    that depends on both `Z::df` and `Z::arrow`.** Offer
    [`Zarrow::RecordBatch`](../../../zarrow/src/Zarrow.hh#L196) for in-process
    interchange. Use Zarrow's IPC streams and files when exchanging bytes.
    This is a recommendation based on checkout `425f6133e`.
    
    ## Where Arrow helps
    
    The [feed comparison](../002_compat/feed_inputs.md#what-goes-in-the-message-body)
    identifies ClickHouse `ArrowStream` and new feeds controlled at both ends
    as natural uses. A broker message that must survive independent redelivery
    can contain a complete IPC stream with its schema, required dictionaries
    and batches. A continuous connection can amortize that setup across batches.
    Deployed ILP, PostgreSQL COPY, q IPC and Remote Write feeds still need
    their own codecs and acknowledgement rules. For example, distinguish a
    [Prometheus stale marker](../002_compat/victoriametrics.md#storage-fit-and-remaining-work)
    before Zarrow's NaN-to-null conversion loses that distinction.
    
    The case for making Zarrow mandatory is a common schema, slicing and
    ownership model for every consumer. Its build cost is modest. Running
    the [CMake resolver](../../../cmake/ZComponents.cmake#L46) with `arrow`
    disabled resolved `df`. With `df` and `db` disabled it resolved `arrow`.
    Selecting both added only `arrow` to the production dependencies of `df`.
    The [Apache Arrow SDK](../../../docs/dependencies.md#L145) is a test peer.
    
    The deciding cost is converting columns that callers can already consume
    directly. [Zdf bulk reads](../../../zdf_db/src/ZdfDBRead.cc#L232) fill selected,
    caller-owned spans at a common logical offset, including null prefixes for
    later series. A price-only subscriber can provide a `double` array. A
    subscriber comparing labels can read borrowed spans without packing UTF-8
    or building a second dictionary. Making every caller receive a record
    batch would also restrict which integer fields it could read.
    
    ## What the adapter would convert
    
    Bind the projection once from [series descriptors](../../../zdf_db/src/ZdfDBTable.hh#L69)
    and the [declared schema](../../../zdf_db/src/ZdfDBTable.cc#L130). Keep frame identity,
    constants, indexes, epoch and string storage policy under application and
    catalog control. An IPC dictionary alone says nothing about a Zdf key.
    
    | Zdf bulk value | Zarrow native batch | Conversion |
    | --- | --- | --- |
    | `double`, `ZuDecimal` | Same native types | Decode into aligned, adapter-owned arrays and wrap the filled prefix with [`Array::fixed`](../../../zarrow/src/Zarrow.cc#L211). IPC emits Float64 and Decimal128(38,18). |
    | `int128_t` | Signed or unsigned integer through 64 bits | Restore the declared width, sign and null sentinel with [range checks](../../../zdf_db/src/ZdfDBTable.cc#L253). Reject declared Int128 and UInt128 at binding by default. Decimal128(38,18) cannot carry their full range. |
    | Epoch-relative decimal seconds | `ZuTime` | Use [`TimeSeries::time`](../../../zdf_db/src/ZdfDBColumn.hh#L2024) for present values. Check signed Unix nanoseconds on IPC export. Zdf writes require a present time within the frame's offset range. |
    | Direct text and bytes | Int32 offsets and packed payload | [Copy spans](../../../zarrow/src/Zarrow.cc#L262) during delivery. Respect UTF-8 and Zdf's [4,093-byte direct value limit](../../../zdf/README.md#L152) on import. |
    | Symbol labels | Dictionary of UTF-8 with Int32 indices, or plain UTF-8 | Map by label. Keep a separate immutable dictionary version per projected symbol column and extend it as labels arrive. Zdf's [codes are private](../../../zdf_db/src/ZdfDBString.hh#L79). |
    
    [Zarrow normalizes input](../../../zarrow/README.md#values) before the
    adapter sees it. Empty text and binary, NaNs and sentinel collisions can
    become null. Decimal rescaling can truncate or overflow to null. A recorder
    cannot recover those distinctions from a batch. Zarrow handles [IPC validity
    and timestamp encoding](../../../zarrow/src/ZarrowConvert.cc#L315) and
    [dictionary deltas](../../../zarrow/src/ZarrowStream.cc#L308).
    
    ## Integration order
    
    1. **Export a bounded projection.** Follow the [Parquet adapter](../../../zdf_pq/README.md)
       precedent for an optional component. Fix the end offset for a finite
       scan, use [`read`, `readBy` or `readTime`](../../../zdf_db/src/ZdfDBTable.hh#L121)
       to start, then continue by offset. Build batches directly from the
       filled spans. Reuse this conversion for callbacks, files and streams.
    2. **Follow history into live appends.** Use [one bulk subscription](../../../zdf_db/README.md#following-batches)
       to avoid a gap. Keep caught-up local and the stream open. Compare
       `next - filled` with the expected offset to detect retention gaps.
       Finish offline positional inserts before subscribing. Keep late event
       time separate from ordered local write time for the live feed.
    3. **Record incoming batches.** Bind input ordinals to the complete writer
       schema once, rejecting ambiguous names. Resolve dictionary indices to
       labels. Acquire one [frame writer](../../../zdf_db/src/ZdfDBTable.hh#L576) on its
       shard and reuse a tuple across rows. Report the completed prefix and any
       failing row. [Series can advance independently](../../../zdf/README.md#L383).
       A batch conveys neither atomicity nor durable acknowledgement. If
       measurements justify bulk append, add a format-independent input to
       Zdf that preserves validation and completed-tuple notifications.
    
    The [IPC writer](../../../zarrow/src/ZarrowStream.cc#L293) rejects borrowed
    batches and permits one operation at a time. Give compatible buffers a real
    owner and pause the follower until completion before reusing them, or detach
    borrowed buffers with `own()`. Pausing never extends the lifetime of Zdf
    text or bytes. Bound outstanding rows and bytes. On import, own borrowed
    input before posting to another shard.
    
    The [original adapter proposal](../../zarrow/000_init/design_draft.md#live-follow)
    and [Zarrow scope](../../zarrow/000_init/plan.md#non-goals) anticipated this
    split. Verify it with a retained batch across dictionary growth, a pause
    across purge, a late live append during replay, and a failed import followed
    by reopen. Compare native reads, batch delivery and IPC separately for
    latency, allocations and bytes copied. No timings were measured here.
    ✓ • 14.68s

## Assistant

I’ll remove build configuration from the evaluation and base the recommendation on representation, conversion cost, ownership and feed compatibility.

## Activity

    file changes: Completed · 1 changes
    Update { move_path: None }: /home/ubuntu/src/z/arc/zdf/019_arrow_integration/index.md
    @@ -2,4 +2,4 @@
     
    -**Keep Zdf's native bulk interface. Add an optional `zdf_arrow` adapter
    -that depends on both `Z::df` and `Z::arrow`.** Offer
    +**Keep Zdf's native bulk interface. Add a `zdf_arrow` adapter that depends
    +on both Zdf and Zarrow.** Offer
     [`Zarrow::RecordBatch`](../../../zarrow/src/Zarrow.hh#L196) for in-process
    @@ -20,8 +20,10 @@
     
    -The case for making Zarrow mandatory is a common schema, slicing and
    -ownership model for every consumer. Its build cost is modest. Running
    -the [CMake resolver](../../../cmake/ZComponents.cmake#L46) with `arrow`
    -disabled resolved `df`. With `df` and `db` disabled it resolved `arrow`.
    -Selecting both added only `arrow` to the production dependencies of `df`.
    -The [Apache Arrow SDK](../../../docs/dependencies.md#L145) is a test peer.
    +## Should every bulk operation produce a record batch?
    +
    +The strongest case for a common batch is fan-out. A recorder, an analytics
    +consumer and an IPC publisher can share one schema and one owned batch.
    +They can retain or [slice](../../../zarrow/src/Zarrow.cc#L419) the same
    +columns. The adapter can build that batch once for all three. Zarrow's
    +native arrays already use Z sentinels. Only IPC output needs to construct
    +Arrow validity bitmaps.
     
    @@ -35,2 +37,8 @@
     
    +Adding Arrow overloads alongside native reads would preserve that fast
    +path. It would put projection, dictionary lifetime and conversion policy
    +inside Zdf without removing a conversion. An adapter can supply the same
    +destination buffers through the public API. Keep compressed block decoding,
    +alignment and subscription state in Zdf.
    +
     ## What the adapter would convert
    @@ -47,3 +55,3 @@
     | Epoch-relative decimal seconds | `ZuTime` | Use [`TimeSeries::time`](../../../zdf_db/src/ZdfDBColumn.hh#L2024) for present values. Check signed Unix nanoseconds on IPC export. Zdf writes require a present time within the frame's offset range. |
    -| Direct text and bytes | Int32 offsets and packed payload | [Copy spans](../../../zarrow/src/Zarrow.cc#L262) during delivery. Respect UTF-8 and Zdf's [4,093-byte direct value limit](../../../zdf/README.md#L152) on import. |
    +| Direct text and bytes | Int32 offsets and packed payload | [Copy spans](../../../zarrow/src/Zarrow.cc#L262) during delivery. Respect UTF-8 and Zdf's [4,093-byte direct value limit](../../../zdf_db/README.md#field-and-codec-mapping) on import. |
     | Symbol labels | Dictionary of UTF-8 with Int32 indices, or plain UTF-8 | Map by label. Keep a separate immutable dictionary version per projected symbol column and extend it as labels arrive. Zdf's [codes are private](../../../zdf_db/src/ZdfDBString.hh#L79). |
    @@ -73,3 +81,3 @@
        shard and reuse a tuple across rows. Report the completed prefix and any
    -   failing row. [Series can advance independently](../../../zdf/README.md#L383).
    +   failing row. [Series can advance independently](../../../zdf_db/README.md#writing-rows).
        A batch conveys neither atomicity nor durable acknowledgement. If

## Activity

    $ git diff --check -- arc/zdf/index.md; git diff --no-index --check /dev/null arc/zdf/019_arrow_integration/index.md; result=$?; if [ "$result" -gt 1 ]; then exit "$result"; fi
        cat arc/zdf/019_arrow_integration/index.md
        git status --short; ls -l arc/zdf/013_zcomp; rg -n 'class ZarrowAPI Buffer|Array::fixed|Int128|compatible|Bool' zarrow/src/Zarrow{.hh,.cc} | head -17
    # 019 · Arrow integration and bulk operations
    
    **Keep Zdf's native bulk interface. Add a `zdf_arrow` adapter that depends
    on both Zdf and Zarrow.** Offer
    [`Zarrow::RecordBatch`](../../../zarrow/src/Zarrow.hh#L196) for in-process
    interchange. Use Zarrow's IPC streams and files when exchanging bytes.
    This is a recommendation based on checkout `425f6133e`.
    
    ## Where Arrow helps
    
    The [feed comparison](../002_compat/feed_inputs.md#what-goes-in-the-message-body)
    identifies ClickHouse `ArrowStream` and new feeds controlled at both ends
    as natural uses. A broker message that must survive independent redelivery
    can contain a complete IPC stream with its schema, required dictionaries
    and batches. A continuous connection can amortize that setup across batches.
    Deployed ILP, PostgreSQL COPY, q IPC and Remote Write feeds still need
    their own codecs and acknowledgement rules. For example, distinguish a
    [Prometheus stale marker](../002_compat/victoriametrics.md#storage-fit-and-remaining-work)
    before Zarrow's NaN-to-null conversion loses that distinction.
    
    ## Should every bulk operation produce a record batch?
    
    The strongest case for a common batch is fan-out. A recorder, an analytics
    consumer and an IPC publisher can share one schema and one owned batch.
    They can retain or [slice](../../../zarrow/src/Zarrow.cc#L419) the same
    columns. The adapter can build that batch once for all three. Zarrow's
    native arrays already use Z sentinels. Only IPC output needs to construct
    Arrow validity bitmaps.
    
    The deciding cost is converting columns that callers can already consume
    directly. [Zdf bulk reads](../../../zdf_db/src/ZdfDBRead.cc#L232) fill selected,
    caller-owned spans at a common logical offset, including null prefixes for
    later series. A price-only subscriber can provide a `double` array. A
    subscriber comparing labels can read borrowed spans without packing UTF-8
    or building a second dictionary. Making every caller receive a record
    batch would also restrict which integer fields it could read.
    
    Adding Arrow overloads alongside native reads would preserve that fast
    path. It would put projection, dictionary lifetime and conversion policy
    inside Zdf without removing a conversion. An adapter can supply the same
    destination buffers through the public API. Keep compressed block decoding,
    alignment and subscription state in Zdf.
    
    ## What the adapter would convert
    
    Bind the projection once from [series descriptors](../../../zdf_db/src/ZdfDBTable.hh#L69)
    and the [declared schema](../../../zdf_db/src/ZdfDBTable.cc#L130). Keep frame identity,
    constants, indexes, epoch and string storage policy under application and
    catalog control. An IPC dictionary alone says nothing about a Zdf key.
    
    | Zdf bulk value | Zarrow native batch | Conversion |
    | --- | --- | --- |
    | `double`, `ZuDecimal` | Same native types | Decode into aligned, adapter-owned arrays and wrap the filled prefix with [`Array::fixed`](../../../zarrow/src/Zarrow.cc#L211). IPC emits Float64 and Decimal128(38,18). |
    | `int128_t` | Signed or unsigned integer through 64 bits | Restore the declared width, sign and null sentinel with [range checks](../../../zdf_db/src/ZdfDBTable.cc#L253). Reject declared Int128 and UInt128 at binding by default. Decimal128(38,18) cannot carry their full range. |
    | Epoch-relative decimal seconds | `ZuTime` | Use [`TimeSeries::time`](../../../zdf_db/src/ZdfDBColumn.hh#L2024) for present values. Check signed Unix nanoseconds on IPC export. Zdf writes require a present time within the frame's offset range. |
    | Direct text and bytes | Int32 offsets and packed payload | [Copy spans](../../../zarrow/src/Zarrow.cc#L262) during delivery. Respect UTF-8 and Zdf's [4,093-byte direct value limit](../../../zdf_db/README.md#field-and-codec-mapping) on import. |
    | Symbol labels | Dictionary of UTF-8 with Int32 indices, or plain UTF-8 | Map by label. Keep a separate immutable dictionary version per projected symbol column and extend it as labels arrive. Zdf's [codes are private](../../../zdf_db/src/ZdfDBString.hh#L79). |
    
    [Zarrow normalizes input](../../../zarrow/README.md#values) before the
    adapter sees it. Empty text and binary, NaNs and sentinel collisions can
    become null. Decimal rescaling can truncate or overflow to null. A recorder
    cannot recover those distinctions from a batch. Zarrow handles [IPC validity
    and timestamp encoding](../../../zarrow/src/ZarrowConvert.cc#L315) and
    [dictionary deltas](../../../zarrow/src/ZarrowStream.cc#L308).
    
    ## Integration order
    
    1. **Export a bounded projection.** Follow the [Parquet adapter](../../../zdf_pq/README.md)
       precedent for an optional component. Fix the end offset for a finite
       scan, use [`read`, `readBy` or `readTime`](../../../zdf_db/src/ZdfDBTable.hh#L121)
       to start, then continue by offset. Build batches directly from the
       filled spans. Reuse this conversion for callbacks, files and streams.
    2. **Follow history into live appends.** Use [one bulk subscription](../../../zdf_db/README.md#following-batches)
       to avoid a gap. Keep caught-up local and the stream open. Compare
       `next - filled` with the expected offset to detect retention gaps.
       Finish offline positional inserts before subscribing. Keep late event
       time separate from ordered local write time for the live feed.
    3. **Record incoming batches.** Bind input ordinals to the complete writer
       schema once, rejecting ambiguous names. Resolve dictionary indices to
       labels. Acquire one [frame writer](../../../zdf_db/src/ZdfDBTable.hh#L576) on its
       shard and reuse a tuple across rows. Report the completed prefix and any
       failing row. [Series can advance independently](../../../zdf_db/README.md#writing-rows).
       A batch conveys neither atomicity nor durable acknowledgement. If
       measurements justify bulk append, add a format-independent input to
       Zdf that preserves validation and completed-tuple notifications.
    
    The [IPC writer](../../../zarrow/src/ZarrowStream.cc#L293) rejects borrowed
    batches and permits one operation at a time. Give compatible buffers a real
    owner and pause the follower until completion before reusing them, or detach
    borrowed buffers with `own()`. Pausing never extends the lifetime of Zdf
    text or bytes. Bound outstanding rows and bytes. On import, own borrowed
    input before posting to another shard.
    
    The [original adapter proposal](../../zarrow/000_init/design_draft.md#live-follow)
    and [Zarrow scope](../../zarrow/000_init/plan.md#non-goals) anticipated this
    split. Verify it with a retained batch across dictionary growth, a pause
    across purge, a late live append during replay, and a failed import followed
    by reopen. Compare native reads, batch delivery and IPC separately for
    latency, allocations and bytes copied. No timings were measured here.
     M TODO.md
     M arc/zdf/index.md
     M zcomp/lz4/UPSTREAM.md
    ?? arc/zcomp/001_sizing_api_audit/2026-12-17_DRIFT_REPORT.md
    ?? arc/zdf/013_zcomp/
    ?? arc/zdf/019_arrow_integration/
    ?? arc/zdf_cuda/
    total 4
    -rw-rw-r-- 1 ubuntu ubuntu 79 Dec 16 22:17 goal.md
    zarrow/src/Zarrow.cc:107:    case Bool: case UInt8: return fn.template operator()<uint8_t>();
    zarrow/src/Zarrow.cc:211:Result<Array> Array::fixed(int type, uint64_t rows, Buffer values)
    zarrow/src/Zarrow.cc:219:  if (type == ZfFieldTC::Bool)
    zarrow/src/Zarrow.hh:85:class ZarrowAPI Buffer {
    zarrow/src/Zarrow.hh:146:    else if constexpr (ZuIsSame<T, uint8_t>{}) return m_type == UInt8 || m_type == Bool;
    ✓ • 0ms

## Activity

    $ scripts/zverify arc/zdf/019_arrow_integration/index.md arc/zdf/index.md
    arc/zdf/019_arrow_integration/index.md ... ok
    arc/zdf/index.md ......................... ok
    arc/zdf/013_zcomp ........................
    Failed 2/7 subtests
        (less 5 skipped subtests: 0 okay)
    arc/zdf/013_zcomp:1:1: archive_index_entry: arc/zdf/index.md has no entry for arc/zdf/013_zcomp [proven, AGENTS.md#work-archive]
      related arc/zdf/index.md:1:1
    arc/zdf/013_zcomp:1:1: archive_index_file: Missing arc/zdf/013_zcomp/index.md [proven, AGENTS.md#work-archive]
    
    Test Summary Report
    -------------------
    arc/zdf/013_zcomp                     (Wstat: 0 Tests: 7 Failed: 2)
      Failed tests:  5-6
    Files=3, Tests=21, 14755ms wallclock (20403ms usr + 1292ms sys = 21695ms CPU)
    Result: FAIL
    ✗ (1) • 14.93s

## Assistant

## 1. Should `zdf` depend on `zarrow` for bulk operations?

**No. Keep Zdf's native bulk API and adopt `Zarrow::RecordBatch` as the standard interchange representation.**

My reasoning is based entirely on runtime performance, data representation and semantics.

The strongest argument for adopting Arrow internally is that Zarrow already provides schema management, column ownership, slicing, dictionaries and serialization. Its native representation also uses Z's null sentinels, eliminating much of the usual impedance mismatch with Arrow.

However, the remaining differences are significant.

| Data type | Zdf bulk representation | Zarrow native representation | Conversion cost |
|---|---|---|---|
| Double | `double` | `double` | None |
| Decimal | `ZuDecimal` | `ZuDecimal` | None |
| Integer | `int128_t` | Declared width through 64 bits | Narrowing and sentinel conversion |
| Timestamp | Epoch-relative `ZuDecimal` | `ZuTime` | Epoch and scale conversion |
| String | `ZuCSpan` | Offsets and contiguous payload | Packing and copying |
| Bytes | `ZuBSpan` | Offsets and contiguous payload | Packing and copying |
| Dictionary string | `ZuCSpan` | Int32 indices and dictionary | Dictionary construction and mapping |

See [Zdf's bulk representation](zdf/src/ZdfRead.hh#L34) and [Zarrow's array representation](zarrow/src/Zarrow.hh#L106).

There are three particularly important considerations.

- **Zdf already supports direct decoding into caller-supplied memory.** A consumer performing numerical analysis can supply its own destination arrays. Requiring record batches would introduce unnecessary representation and ownership constraints.
- **Zarrow cannot represent the full Zdf integer domain.** Decimal128(38,18) is also unsuitable as a general replacement for native 128-bit integers.
- **Arrow interchange has potentially lossy semantics.** Zarrow normalizes NaNs, empty strings, empty binary values and decimal precision. The [compatibility research](arc/zdf/002_compat/research.md) identifies workloads where these distinctions matter, particularly Prometheus stale markers.

Adding Arrow overloads directly to Zdf alongside its existing API would preserve native performance, but would provide no inherent performance advantage over a separate adapter.

## 2. How should they be integrated?

I recommend a dedicated **`zdf_arrow` / `ZdfArrow`** module, following the existing `zdf_pq` precedent.

```text
                    Applications
                         │
              ┌──────────┴──────────┐
              │                     │
          Native API          RecordBatch API
              │                     │
              │                 ZdfArrow
              │                 /      \
              └───────────── Zdf        Zarrow
                              │            │
                             Zdb       Arrow IPC
```

This agrees with the [original Zarrow design](arc/zarrow/000_init/design_draft.md#live-follow), which remains appropriate after examining the implemented APIs.

### Export

`ZdfArrow` should provide three related operations.

| Operation | Purpose |
|---|---|
| `read` | Retrieve a projected record batch |
| `scan` | Retrieve successive bounded batches of historical data |
| `follow` | Replay historical data and continue with live appends |

All three should share the same schema binding and column conversion implementation.

- Bind the projection once.
- Decode doubles and decimals directly into adapter-owned Zarrow-compatible buffers.
- Convert integers and timestamps column-wise.
- Pack borrowed string and binary payloads during delivery.
- Maintain independent, versioned Arrow dictionaries for projected symbol series.

Use Zdf's existing [bulk subscription](zdf/README.md#following-batches) to avoid any discontinuity between replay and live delivery.

### Import

Accept `Zarrow::RecordBatch` directly, independently of whether it originated from an IPC stream, file or another in-process producer.

There is an important asymmetry in the current Zdf implementation. **Bulk reads and subscriptions exist, but dataframe writes remain tuple-oriented.** See [FrameWriter](zdf/src/Zdf.hh#L576).

Initially, the adapter can reuse a writer and tuple across incoming rows. I would subsequently evaluate two native Zdf enhancements.

1. **Column-oriented bulk append** using typed source spans, preserving existing validation, alignment and follower notification semantics.
2. **Dictionary-aware bulk access** allowing efficient access to symbol codes and their associated dictionary, avoiding decoding labels only to encode them again.

Both enhancements would also benefit Parquet, GPU transfers and other columnar protocols.

### Relationship to the compatibility objectives

The [feed input analysis](arc/zdf/002_compat/feed_inputs.md) supports using Arrow strategically.

| Use case | Recommended representation |
|---|---|
| Internal Zdf computation | Native typed spans |
| In-process interchange between Z applications | `Zarrow::RecordBatch` |
| New shared-memory or network dataframe feeds | Arrow IPC streams |
| Independently replayable broker messages | Self-contained Arrow IPC streams |
| ClickHouse ArrowStream interoperability | Arrow IPC |
| Historical migration and archival | Parquet |
| Existing ILP, PGWire, q IPC and Remote Write clients | Their respective native protocols |
| Direct GPU loading | Destination-oriented bulk decoding |

**The architectural objective should be to make Arrow a first-class interchange API while preserving Zdf's ability to decode directly into whatever representation its consumer requires.**

I recorded the evaluation in [arc/zdf/019_arrow_integration](arc/zdf/019_arrow_integration/index.md). No implementation changes were made. The performance conclusions are based on representation and source analysis, without benchmarking. Both changed documentation files passed verification, although the archive-wide check also reported the pre-existing incomplete `013_zcomp` index.
