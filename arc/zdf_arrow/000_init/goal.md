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
    EGM.md
    Makefile
    README.md
    TODO
    example
    itest
    src
    test
    ls: cannot access 'zdf/docs': No such file or directory
    000_test_backends
    001_overhaul
    002_compat
    003_csv_import
    004_runtime
    005_int
    006_parquet
    007_zdb_boundary_audit
    008_dec10_performance
    009_cudf
    010_snappy
    index.md
    - [zdf](../../../zdf/index.md)
    ✓ • 0ms

## Activity

    $ cat skills/discovery/SKILL.md skills/planning/SKILL.md; cat zdf/README.md zdf/TODO; ls zdf/src; cat arc/zdf/index.md; rg -in "arrow|flatbuffer" zdf/EGM.md arc/zdf/*/index.md; ls | grep -Ei 'arrow|fb|flat'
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
    
    Use the installed skill's convergence and approval rules. Document review does
    not replace the [implementation audit](../implementation-audit/SKILL.md). Before implementation, obtain approval
    of `plan.md`, with requirements, design, phased work, tests, acceptance criteria,
    and resolved blocking questions all recorded in the document.
    
    Apply the [planning and clarification workflow](../planning-clarification/SKILL.md) and, for protocol work, the [protocol requirements](../protocol-validation/SKILL.md).
    
    Run `scripts/zverify PATH_TO_DOCUMENT` on the plan or requirements
    document before handing it back. On native Windows use `scripts/zverify.ps1`.
    # Zdf
    
    `Zdf` is a low-latency, real-time embedded time-series database built on
    [`Zdb`](../zdb/README.md). Its dataframe/series model maps naturally to NumPy
    arrays. Think of a series as one homogeneous one-dimensional array and a
    dataframe as a collection of named arrays sharing a logical row axis. In a
    tick dataframe, for example, `time[i]`, `price[i]` and `size[i]` describe one
    observation even though each series has its own type and compression.
    
    `Zdf` stores each column as an append-only series of compressed blocks, indexes
    block metadata in memory, and loads block payloads through the `Zdb` row
    cache. Readers can scan a column's history and continue receiving new values
    after a separate caught-up signal.
    
    Applications can open series directly or use a runtime dataframe to group
    related columns. Appending an object through the dataframe writes each field
    marked `Series` to its own column. Applications can read columns
    independently or select fields together in a row-aligned projection.
    
    ## Features
    
    - Runtime dataframe schemas with native C++ and runtime tuple bindings.
    - Standalone `int128_t`, `ZuDecimal` and `double` series, plus `TimeSeries` for timestamps.
    - Append-only writers with one active writer per series.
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
    
    - `Zdf::Store`: owns the six `Zdb` tables and maps logical shards to
      `ZiMultiplex` threads.
    - `Zdf::DataFrame` holds the ordered series and stored schema for a dataframe.
      Bindings determine the row layout used by each reader or writer.
    - `Zdf::Series<Decoder>` and `Zdf::TimeSeries`: independently openable series.
    - `Zdf::Writer<Decoder>`: one append session for one series.
    - `Zdf::Reader<Decoder>` and `Reader::Ctrl`: asynchronous read stream and its
      callback control interface.
    - `Zdf::Stats` and `Zdf::StatsTree`: rolling statistical accumulators.
    
    ## Dataframe schema
    
    Mark every persisted column with the `ZuFieldProp::Series` property in its
    `ZfStruct` declaration. Other reflected fields are ignored by `Zdf`. A
    usable dataframe needs at least one `Series` field.
    
    ```c++
    struct Tick {
      uint64_t seqNo;
      ZuTime  time;
      double  price;
      int64_t size;
    };
    
    ZfStruct(, Tick,
      (seqNo, (Ctor<0>, Series, Index, Delta),                    UInt64),
      (time,   (Ctor<1>, Series, Index, Delta, Deflt<"2020/01/01"_z>),    Time),
      (price,  (Ctor<2>, Series),                            Float),
      (size,   (Ctor<3>, Series, Delta),                        Int64));
    
    ```
    
    The catalog stores the schema JSON, full version, epoch and logical starting
    row of every series. Component names come from the namespace, name and
    zero-based position. The same key and shard mapping apply across versions.
    
    ### Field and codec mapping
    
    | Reflected field | Stored/read value | Base decoder | Predictors |
    | --- | --- | --- | --- |
    | `Int8` through `Int128`, `UInt8` through `UInt128` | `int128_t` | `IntDecoder` | plain, `Delta`, `Delta2` |
    | `Decimal` | `ZuDecimal` | `DecimalDecoder` | plain, `Delta`, `Delta2` |
    | `Float` | `double` | `FloatDecoder` (Chimp) | built in |
    | `Time` | decimal seconds in column reads, `ZuTime` in timestamp bindings | `DecimalDecoder` | delta |
    
    `Delta` compresses the first derivative and `Delta2` the second derivative.
    Specify at most one. `Index` marks a field for ordered lookup. Append values
    in nondecreasing order for value searches.
    
    Integer series store signed `int128_t` values. Native and runtime tuple
    bindings preserve the field's width and signedness. They map each field's
    null sentinel to the series null before widening. Non-null `UInt128` values
    must fall between 0 and 2¹²⁷−1. The all-ones `UInt128` sentinel (2¹²⁸−1)
    maps to the signed series null. Other values above the signed maximum
    fail before any column advances. The error identifies the field and logical
    row offset. On read, a stored null maps to the destination's
    null sentinel. A value outside the destination's usable range causes a
    projection error before the reader delivers the row.
    
    Decimal series store 38 digits with an implicit scale of 18. `NDP` controls
    presentation. Column reads preserve the full precision.
    
    Both byte-aligned codecs accept signed `int128_t` values. Select the pair
    that matches the input distribution. Each prefix selects one of seven
    payload lengths.
    
    | Encoder and decoder | Magnitude widths in bits | Bytes after the prefix |
    | --- | --- | --- |
    | `IntEncoder`, `IntDecoder` | 5, 12, 19, 34, 57, 88, 128 | 0, 1, 2, 4, 7, 11, 16 |
    | `DecimalEncoder`, `DecimalDecoder` | 5, 36, 51, 58, 65, 88, 128 | 0, 4, 6, 7, 8, 11, 16 |
    
    Use the integer pair for raw integers concentrated near zero. The decimal
    pair takes an already scaled mantissa such as `ZuDecimal::value` and favors
    values between 0.01 and 10⁶ before scaling. Integer columns use the raw integer
    pair. Decimal columns and timestamps use the decimal pair.
    `DeltaDecoder<Base>` inherits the histogram of its base. Its default base
    is `IntDecoder`. Each decoder exposes its matching encoder as `Decoder::Encoder`.
    
    Time series store epoch-relative nanoseconds as scale-18 decimal seconds.
    The mantissa is the nanosecond offset multiplied by 10⁹.
    `TimeSeries::time(ZuDecimal)` recovers the exact nanosecond offset and
    returns the corresponding `ZuTime`.
    
    Boolean, string, byte-vector, `DateTime`, UDT and vector fields are outside
    the supported series type set.
    
    ## Storage and caching
    
    Call `Zdf::Store::dbCf()` before `Zdb::init()` so that the following tables are
    present in the database configuration:
    
    - `zdf.frame` stores the schema catalog keyed by namespace and name.
    - `zdf.series` records each series ID, name, value type and predictor,
      time epoch and first retained block. Reopening a series checks its type.
    - `zdf.blk_int` stores block offsets, counts and signed 128-bit last values.
    - `zdf.blk_decimal` stores block offsets, counts and decimal last values.
    - `zdf.blk_float` stores block offsets, counts and floating-point last values.
    - `zdf.blk_data` stores compressed payloads for all three value types.
    
    New timestamp blocks encode nanosecond offsets directly. Decimal blocks
    can use a compact scale for prices while preserving values with additional
    fractional digits. Existing untagged blocks remain readable. Reading a
    new tagged block requires a Zdf runtime that supports the compact encoding.
    
    New series IDs range from 1 through 2³²−2. At exhaustion, existing series
    can reopen and creation requests fail.
    
    Series open loads block headers into a sparse skip-list index but does not load
    all compressed payloads. A reader first checks the `Zdb` row cache, falls
    through to the backing store on a miss, and pins the payload until it advances
    or stops. Writers save a block when it fills or the writer stops. The stop
    callback runs after Zdf receives the local save results for all of that
    writer's blocks. A rejected block save fails the writer, calls its error
    handler and signals the application's Zdb `downFn(db, true)`. The affected
    standalone series, or the entire owning dataframe and all its columns, becomes
    unusable. Existing subscriptions on that object receive an error. Further
    reads, lookups and writer acquisitions fail, `opened()` returns false, and
    `count()` returns `MaxOffset`.
    
    Zdb manages caching, replication and backing-store durability. A backing-store
    write can fail after writer stop completes. Zdb reports that failure through
    the same `downFn`. Calling `Store::close()` there invalidates handles from
    that activation. Their next data operation reports closure, including a
    subscription resumed after deactivation. After Zdb reactivates, open the
    store and acquire fresh dataframe or series handles.
    
    `Store::dbCf()` applies its optional `threads` setting to the containing
    `Zdb::DB`. `Store::run()` and `Store::invoke()` dispatch through that DB's
    shard API. The shard count is configured once on the DB, and every table in
    the DB—including non-Zdf tables—shares the same count and shard-to-thread
    mapping. Shard and thread counts must be powers of two, the thread count must
    not exceed the shard count, and a DB supports at most 64 shards.
    
    ## Store lifecycle
    
    The `Zdb`, `ZiMultiplex`, and `Zdf::Store` objects must outlive every dataframe,
    series, reader, writer, and pending callback. The essential initialization
    order is:
    
    ```c++
    ZmRef<Zdb> db = new Zdb;
    ZuPtr<ZiMultiplex> mx = new ZiMultiplex{mxParams};
    ZuPtr<Zdf::Store> store = new Zdf::Store;
    
    mx->start();
    
    ZdbCf dbCf{cf->resolve("zdb")};
    Zdf::Store::dbCf(cf, dbCf);       // inject/configure the six Zdf tables
    db->init(ZuMv(dbCf), mx, handler, backingStore);
    store->init(db);
    
    db->start();                      // wait for the Zdb up callback
    store->run(0, [store = store.ptr()] {
      store->open([store](bool ok) {
        if (!ok) {
          // initialization/recovery failed
          return;
        }
        // The store is ready; open dataframes or standalone series here.
      });
    });
    ```
    
    `Store::open()` recovers the next global series ID from `zdf.series`.
    Wait for its callback to report success before opening dataframes or series.
    
    For shutdown, stop dataframe writers and readers, wait for their stop
    callbacks, and release their references before stopping `Zdb`. Then stop the
    database, call `store->final()` to release table references, finalize `Zdb`,
    and stop the multiplexer. Use `Store::close()` to stop admission on database
    deactivation.
    
    ## Shards and callbacks
    
    Series state is thread-affined. Methods that inspect or mutate an open series
    assert that they are running on its shard. This includes `count()`,
    `blkCount()`, `length()`, `seek()`, `find()`, `write()`, and reader/writer stop
    operations.
    
    Use the dispatch helpers on the most specific object available:
    
    ```c++
    df->run([df] {
      auto rows = df->count();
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
    
    ```cpp
    store->openDF({"market", "ticks"}, ZuSemVer{1, 0, 0},
      ZfSchema<Tick>::instance(), Zdf::OpenMode::CreateIfMissing, {},
      [](ZmRef<Zdf::DataFrame> df) {
        if (!df) return;
        auto native = df->bind(ZfSchema<Tick>::instance());
        auto runtime = df->bind(df->factory());
      });
    ```
    
    A key-only open leaves the catalog unchanged and accepts any stored version
    at or above the requested minimum. A supplied schema must match the database
    major. The same minor accepts a compatible ordered list of series at any
    patch. If a declared component is missing, `FindOnly` fails. A compatible
    schema-supplied `CreateIfMissing` open can create the missing component at
    its stored start. A higher-minor open, including `FindOnly`, may append
    new series once every previously declared component exists. It saves the
    extended definition during open. Existing rows expose nulls in the new columns. Versions stay fixed
    during an application run. Major-version migration is outside the catalog
    contract.
    
    Declare a named frame ID with `Keys<0>` on a non-series `String` field.
    Its value comes from the name in the frame key. For additional non-series
    constants, pass a row from the supplied schema to the `openDF` overload that
    accepts `values` after the epoch. Keep the row alive through the open
    callback. When supplied, the ID in that row must match the key, and
    reopening with a values row requires the stored constant values to match.
    Use `frameKey()` for the namespace and name, `idField()` for the ID
    descriptor, and `constants()` for the restored typed tuple. The tuple
    uses the frame's schema and remains valid while the dataframe is open.
    The catalog stores the additional values in a `constants` object inside
    the frame JSON. Existing stores can reopen frames created before that object
    was introduced.
    
    ## Writing rows
    
    Bind the schema for the objects the application will append and acquire
    a writer on the dataframe shard.
    
    ```cpp
    auto binding = df->bind(ZfSchema<Tick>::instance());
    binding.write(
      [tick](Zdf::FrameWriter<Tick> writer) {
        if (writer.write(tick)) writer.stop([] { /* Writes have settled. */ });
      },
      [](ZeException error) { ZiLogEvent(ZuMv(error)); });
    ```
    
    A busy series makes acquisition return false. An accepted request completes
    through its ready or error callback. Columns append in order. An error
    can leave an earlier column advanced once appending starts. Followers
    receive only completed rows. Repair a short series with its direct writer,
    stop that writer, and acquire a new dataframe writer once all logical ends agree.
    
    Use `FrameWriter::insertAt(rank, row, done)` to insert a complete row at a
    logical offset on the frame shard. The rank can range from the retained
    first row through the current end. The writer checks the tuple and each
    ordered column's neighbors before editing. Equal keys are allowed. The
    columns use the same frame rank even when their physical block boundaries
    or starts differ. A column added later keeps its implicit null prefix.
    When an insertion supplies a value inside that prefix, the column starts
    at the insertion rank and reads nulls up to the shifted old start. An ordered
    or time column rejects a present value in its implicit prefix. An insert
    waits for outstanding finite frame reads. A new read during the edit can
    report the frame as busy.
    
    Insertion completes through a `LookupResult` callback, which can run inline
    for a validation error. Its `Offset` alternative gives the next rank after
    the inserted row. The event alternative reports validation or save failure. Followers that have
    passed the edited rank resume replay from it. A rejected block
    save closes the open frame and its columns and signals Zdb's application
    failure handler. Wait for the writer's stop callback to drain local saves.
    
    ## Reading and aligning columns
    
    Column buffers, live rows and index searches use the same three value types.
    For the tick above, read `seqNo` and `size` as integers, `price` as a double
    and `time` as decimal seconds relative to the epoch.
    
    | Column | Read buffer | Row accessor | Index key |
    | --- | --- | --- | --- |
    | Integer | `ZuSpan<int128_t>` | `RowView::integer(i)` | `int128_t` |
    | Decimal or time | `ZuSpan<ZuDecimal>` | `RowView::decimal(i)` | `ZuDecimal` |
    | Floating point | `ZuSpan<double>` | `RowView::floating(i)` | `double` |
    
    Use dataframe `read` with ordered `ReadColumn` entries containing indexes
    and typed spans. Mismatched buffers and null or mistyped search keys are
    rejected. `readBy` looks up an ordered index and `readTime` uses
    the primary timestamp. The finite completion returns either a `ReadRange`
    or a `ZeException`. Keep the buffers alive through completion.
    
    For example, read one projected row starting at the first sequence at
    or above 100. Here `sequence`, `price`, and `size` are caller-owned arrays
    with one element each, kept alive through `done`.
    
    ```cpp
    const Zdf::ReadColumn columns[]{
      {df->seriesIndex("seqNo"), ZuSpan<int128_t>{sequence}},
      {df->seriesIndex("price"), ZuSpan<double>{price}},
      {df->seriesIndex("size"), ZuSpan<int128_t>{size}}
    };
    df->readBy(df->seriesIndex("seqNo"), int128_t{100}, columns, ZuMv(done));
    ```
    
    Use `follow` with an ordered span of indexes and a callback receiving the
    control, row offset and borrowed `RowView`. Use `followBy` or `followTime`
    to start from an indexed value. Readers of the same frame can also bind
    different object layouts.
    
    ```cpp
    auto native = df->bind(ZfSchema<Tick>::instance());
    auto runtime = df->bind(df->factory());
    auto nativeReader = native.follow(0, [](Zdf::Offset offset, const Tick &tick) {
      // Use tick during the callback.
    });
    auto tupleReader = runtime.follow(0, [](Zdf::Offset offset, const ZfVTuple &row) {
      // Use row during the callback.
    });
    ```
    
    Dataframe offsets are logical. Direct series offsets begin at each
    column's first stored value. A dataframe read returns intrinsic nulls
    before a column's start, including `ZuCmp<T>::null()` for integers and
    NaN for doubles. Purged rows remain outside the retained range.
    
    Series and dataframe subscriptions signal `caughtUp()` once at the end
    of replay. An indexed dataframe follower searches up to the end captured
    for that lookup and resumes there when the index grows. Null and NaN can
    appear in both historical and live values.
    Keep the control to pause, resume or stop. The stop callback runs after
    outstanding reads settle. After direct series repair, use the dataframe
    control's `notify()` to make completed rows visible to its follower.
    
    ## Time series
    
    Each time series records nanoseconds from the dataframe epoch. Declare
    the primary timestamp with both `Series` and `Index`. A caller supplying
    an epoch can pass Unix zero explicitly. The default is the earliest
    effective time-field default, or `Zdf::DefltEpoch()` when unspecified.
    On open every stored time series must agree with the catalog epoch.
    
    An application can keep its native type unchanged by declaring the time
    column in the catalog schema and binding it separately. The provider runs
    once per attempted append.
    
    ```cpp
    auto binding = df->bindTime(ZfSchema<Quote>::instance(), df->seriesIndex("event"));
    binding.write(
      [](const Quote &) { return Zm::now(); },
      [quote](Zdf::FrameWriter<Quote> writer) {
        writer.write(quote);
        writer.stop();
      },
      [](ZeException error) { ZiLogEvent(ZuMv(error)); });
    ```
    
    Readers using this binding receive `(offset, eventTime, const Quote &)`.
    Readers using the full stored schema receive the timestamp as a tuple field.
    
    ## Standalone series
    
    Applications can open series directly by decoder and name. A name
    identifies one series on its owning shard across all value types. Use
    that shard consistently and wait for creation to complete before reopening.
    A conflicting value type or predictor returns an empty handle even with
    creation enabled. The `@df/` prefix is reserved for dataframe components.
    Use only one writer for a given series across handles.
    
    ```c++
    using PlainSeries = Zdf::Series<Zdf::IntDecoder>;
    using Delta = Zdf::DeltaDecoder<Zdf::IntDecoder>;
    using DeltaSeries = Zdf::Series<Delta>;
    using Delta2Series = Zdf::Series<Zdf::DeltaDecoder<Delta>>;
    using DecimalSeries = Zdf::Series<Zdf::DecimalDecoder>;
    using FloatSeries = Zdf::Series<Zdf::FloatDecoder>;
    
    store->openSeries<Delta, true>(
      shard, "orders/seqNo",
      [](ZmRef<DeltaSeries> series) {
        if (!series) return;
        series->write(
          [](ZmRef<DeltaSeries::Writer> writer) {
            writer->write(100);
            writer->write(101);
            writer->stop([] {
              // Active block has been saved.
            });
          },
          [](ZeException error) {
            ZiLogEvent(ZuMv(error));
          });
      });
    ```
    
    Use `Writer::insertAt(rank, value, done)` on a standalone series. Here
    rank is a physical series offset. Inserting at the current end uses the
    append path. Earlier insertions re-encode the affected block and split it
    when the new block would exceed the encoded byte or value count limit.
    A false return means the standalone writer could not start the insert. An
    accepted operation follows the same completion and stop rules as a frame
    insert.
    
    Use `openTimeSeries<Create>(shard, name, epoch, callback)` for an independently
    named `TimeSeries`. A false `Create` argument only opens an existing series.
    
    CMake consumers inherit `-fwrapv` from the Zdf target. The `Zdf.pc` package
    exports the same flag. Supply `-fwrapv` explicitly when compiling code that
    includes `ZdfCompress.hh` outside either build interface.
    
    Useful series inspection methods, all shard-affined, are `head()`,
    `blkCount()`, `count()`, `lastBlk()`, and `length()`. `length()` is a mild
    overestimate of compressed bytes: it assumes every block except the active
    last block occupies the full 4 KiB.
    
    ## Retention and purge
    
    `Reader::Ctrl::purge()` advances the series' logical head toward the reader's
    current block. Purging is coarse-grained: the target is rounded down to an
    in-memory index-block boundary of 512 compressed blocks, and the active last
    block is retained. The in-memory head advances after the stored first
    retained block is committed. A rejected purge leaves the head unchanged.
    If a failed update invalidates the metadata row, release the handle and
    reopen the series before purging again.
    
    The open series index excludes the purged prefix. Old block indexes and
    payloads remain in the backing database. Physical archival or deletion
    and its coordination with replicas are an application or backing-store
    maintenance responsibility.
    
    ## Rolling statistics
    
    `Stats` supports efficient add/remove windows without retaining samples:
    
    ```c++
    Zdf::Stats stats;
    stats.add(value);
    stats.del(expired);
    
    auto n = stats.count();
    auto total = stats.total();
    auto mean = stats.mean();
    auto variance = stats.var();
    auto deviation = stats.std();
    ```
    
    Variance and standard deviation use the population formula. Empty `Stats`
    returns zero for mean, variance, and standard deviation.
    
    `StatsTree` additionally retains values in a duplicate-aware GNU PBDS order-
    statistics tree:
    
    ```c++
    Zdf::StatsTree<> stats;
    stats.add(value);
    stats.del(expired);
    
    auto lo = stats.minimum();
    auto hi = stats.maximum();
    auto median = stats.median();
    auto p95 = stats.rank(.95);       // floor(.95 * count), 0 <= rank < 1
    ```
    
    Empty tree extrema/ranks return `NaN`. For an even count, `median()` returns
    the upper middle element rather than the average of the two middle elements.
    Use `StatsTree<StatsTreeHeapID<"App.Window">>` to customize the Z heap ID.
    
    ## Current constraints
    
    - Dataframe fields are independent series, not an atomic row store.
    - A dataframe must contain at least one reflected `Series` field.
    - Series are append-only; there is no point update, truncation, or dataframe
      deletion API.
    - One writer is allowed per series; readers may be historical or live.
    - Value search requires monotonic non-decreasing data and is not validated.
    - Rebuild consumers and open fresh stores when upgrading from the earlier
      split series tables or integer block encodings.
    - Purge is logical and coarse-grained, not physical database reclamation.
    - Compatible schema changes take effect on open between runs.
    - Stop readers and writers and drain outstanding work before `Store::final()`.
    
    ## Source map
    
    - `src/Zdf.hh` and `src/Zdf.cc` define the runtime frame and row bindings.
    - `src/ZdfRead.hh` and `src/ZdfRead.cc` handle column reads and followers.
    - `src/ZdfSeries.hh`: block index, series, asynchronous reader/writer state
      machines, live delivery, and purge.
    - `src/ZdfCompress.hh`: integer/RLE/delta and floating-point codecs.
    - `src/ZdfBlk.hh`: compact in-memory block header and payload access.
    - `src/ZdfSchema.hh`: persisted `Zdb` table records.
    - `src/ZdfStore.hh` / `src/ZdfStore.cc`: table injection, lifecycle, shard
      dispatch, and series/dataframe open.
    - `src/ZdfStats.hh` / `src/ZdfStatsTree.hh`: rolling and order statistics.
    
    ## Building and testing
    
    Configure Zdf in a separate build directory. The suite target also builds
    the libraries and generated headers the tests need.
    
    ```sh
    ZBUILD=../z-dataframe-build
    ./zconfig.sh --components df --test-modules zdf --build-dir "$ZBUILD"
    cmake --build "$ZBUILD" --target zdf-unit-tests
    ctest --test-dir "$ZBUILD" -L '^zdf-unit$' --no-tests=error --output-on-failure
    ```
    
    The unit binaries cover codecs, statistics, store lifecycle, standalone
    series, dataframe writes, offset/value searches, and the in-memory `Zdb`
    backend.
    
    `ZdfFloatTest` covers floating-point searches, rolling statistics, and live
    tailing. Store-backed tests use the built-in memory store by default. Set both
    `ZDB_MODULE` and `ZDB_CONNECT` to check a persistent backend. Use a
    disposable database because these tests write fixture data.
    
    ```sh
    ZDB_MODULE=/path/to/libZdbPQ.so \
    ZDB_CONNECT='host=/tmp dbname=test' \
    ctest --test-dir "$ZBUILD" -L '^zdf-unit$' --no-tests=error --output-on-failure
    ```
    1] define schema (like Zum) - based on fbs files
    2] define app-facing and feed-facing APIs
     - CRUD DF, Series, etc.
     - Note: we auto-populate DFs and series from fields
     - Reader, Writer are API facets (Reader for apps, Writer for feeds) (normally)
     - design composable reader interface that permits building indicators
       - synthetic readers layered on readers
       - readers can span multiple DFs?
    
       Writer -> DF -> Reader \
       Writer -> DF -> Reader -> Transformer -> Writer -> DF -> Reader -> App
       Writer -> DF -> Reader /
    
       E.g. Transformer can be order book aggregator
    
       ... think about how to represent order book as time series
       - make reference to book
    
       ... ANYWAY FIRST GET THIS UP AND RUNNING AS IS
    
    FIXME - make ZdfSchema to define table schema for Zdf
      (it will include the internal fbs files)
      (ZdfSchema is internal / not distributed, only included by Zdf.cc, other .cc)
    
    FIXME - Zdb_PQ - use EXTERNAL toast storage strategy for all tables (disable LZ compression), and reduce the toast_tuple_threshold to 512 for all tables - make this a configuration option for zdb_pq
    
    FIXME - Zdf block size to 4K; blocks will be toasted in postgres
    
    DataFrame 1:N Series
    
    Blk = ZuUnion<Hdr, ZmRef<Buf>>
    
    Series 1:N Blk {
      string name        // name
    
      ID seriesID        // seriesID is 0-based within store
    
        // series register buffer unloadFn with store, obtaining seriesID which
        // indexes array of unloadFns; these are used to revert a Blk from a
        // ZmRef<Buf> that is being unloaded back to just the header
    }
    
    Buf : Hdr
    
    Hdr { // in-memory
      uint64 offset;    // offset of this block (in values)
      int64 last        // last value in block
      uint32 blkID;        // block ID (from 0)
      uint16 count        // count of values in block
      uint8 ndp        // NDP for this block
    }
    // 24 bytes
    
    assuming ~50% compression ratio, 4K block would be 512 values
    assuming 10K per second, 1 second is 10 blocks , or 240bytes in hdrs,
    or 19M for an entire day in memory, 570M for a month, this is about
    right
    
    // while appending
    Hdr {
      uint28 length        // length in bytes of block (so far)
    }
    
    // loaded buffer (current implementation)
    Buf {
      void *mgr;        // pointer to store
      unsigned seriesID;    // seriesID that owns this block
      unsigned blkIndex;    // block number in series
      Hdr, data
    }
    
    // --------------
    
    DF: id, epoch
    Series: id (matches field)
    Hdr: <as above>,
    Blk: |dfID, seriesID, blkID| data
    
    ///
    
    essentially the series loads all blk headers into an in-memory array
    at startup and maintains that as it extends the series; it uses
    interpolation search (ZuInterSearch) to seek forward and backwards
    in the blk array, using seekFn() to score the distance to move to
    find the block containing the desired offset; intra-block searching
    is done forwards by the block decoder;
    
    offset and count are used for this purpose and must be in-memory;
    ndp and last are used by value find (see findFn);
    CMakeLists.txt
    EGM.md
    LICENSE.GCC-exception-3.1
    LICENSE.GPL-3.0
    NOTICE.txt
    Zdf.cc
    Zdf.hh
    ZdfBlk.hh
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
    ZdfTypes.hh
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
    arc/zdf/008_dec10_performance/index.md:48:   is the clearer candidate for a narrower physical representation.
    arc/zdf/008_dec10_performance/index.md:115:New timestamp and qualifying decimal blocks use the narrow literal widths
    arc/zdf/008_dec10_performance/index.md:132:decoder returned its narrower representation in 1.46 and 2.38 ns/value.
    arc/zdf/007_zdb_boundary_audit/index.md:44:exceeds the limit. It exercises the early rejection, while the narrow range
    arc/zdf/006_parquet/index.md:75:inspection confirmed that Arrow and Apache Parquet are linked by the test
    zfb
    ✓ • 0ms

## Activity

    $ cat skills/EGM.md; cat arc/zdf/009_cudf/index.md arc/zdf/006_parquet/index.md; ls arc/zdf/009_cudf; ls -d z*df* z*pq* z*par*; ls zfb; rg -n '^#' docs/{framework,cpp,style,io,testing,z_stl_boost_folly_bde_rust}.md | head -145; global -p; global -P 'Zdf' | head -35
    # EGM guidance for Z
    
    Use the installed Elephant-Goldfish Model (EGM) plugin for requirements, design,
    planning, and document review. The Elephant keeps the project context and drafts;
    Goldfish reviewers receive the document and selected evidence in fresh conversation
    contexts. The author resolves trade-offs and approves the plan. This library adds
    Z-specific constraints and the detailed [implementation audit](implementation-audit/SKILL.md); use EGM's
    workflows, templates, and review standards for the rest.
    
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
    # 009 · cuDF and Zdf
    
    The [cuDF analysis](analysis.md) maps bounded [series reads](../../../zdf_db/src/ZdfDBColumn.hh#L577)
    to GPU columns and [dataframe projections](../../../zdf_db/src/ZdfDBRead.cc#L168)
    to tables. Direct transfers would decode Zdf storage without a Parquet
    file. [Phase 010](../010_snappy/index.md) covers the separate problem of
    reading and writing Snappy-compressed Parquet files.
    # 006 · Parquet import and export
    
    The [goal](goal.md) describes Parquet schema mapping, dataframe storage
    and interoperability. Decimal import uses the
    [Zdf decimal contract](../../zu/021_i128/plan.md#1-widen-the-decimal-contract).
    The [working mapping](mapping.md) records the verified AAPL fixture layout,
    the native tuple bindings, numeric save types and per-frame ordering for mixed-key input.
    
    The [consolidated design review](consolidated_review_report.md) identifies
    decisions and acceptance checks for implementation planning against the
    completed integer, decimal and double series. The supporting reports cover
    the [initial design review](zoom_out_report.md),
    [comprehension](comprehension_report.md), [design critique](critic_report.md)
    and [final design review](intermediate_zoom_out_report.md).
    
    The [implementation plan](plan.md) starts with
    [ordered insertion in Zdf](insert.md) as Phase 0. Its 252 cases cover the
    seven supported type and encoding pairs. Phase 1 builds Parquet import and
    export on that work. Export uses the native dataframe schema. Integers stay
    integers, decimals use DECIMAL(38,18), and doubles use DOUBLE.
    The [out-of-order ingestion comparison](out_of_order.md) examines six
    databases and the choices for historical bars arriving late within a frame.
    
    ## Phase 0 · Ordered insertion
    
    The Clang Debug `zdf-unit` and `zdf-integration` suites passed. The
    change-scoped audit reported zero findings. The codec oracle covers 252
    fresh and resumed block cases and seven byte-limit cases. Separate storage
    tests cover evicted blocks, aligned columns with late starts, follower
    replay, split-save rejection and cross-process SQLite reopen and append.
    
    The coverage follow-up runs the full 252-case matrix through the public
    series writer, with unsealed live blocks and reloaded blocks whose payload
    reads are observed at the backing store. Each case compares the complete
    sequence before and after reopening, then appends and checks it again.
    Fourteen extra storage cases force byte-limited splits across all seven
    codecs and both source states. Dedicated tests cover physical repeat
    codes, empty series, exact block seams, a split ahead of an active tail,
    and the retained lower bound after purge. [Zdf test coverage](../../../zdf/test/README.md)
    
    The split path takes one encoded-midpoint cut. Already full blocks skip
    the single-block trial. A present value can materialize an implicit null
    gap in an unordered series. An ordered series rejects that edit when the
    gap would invalidate its lower-bound index.
    
    The two matched fixtures each performed 16 repacks after the initial
    split. Warm repacks took 1.440 ms total with no payload reads. With forced
    eviction they took 1.928 ms and 16 reads. A single warm split took 257 μs
    with two later blocks and 333 μs with eight later blocks, each with zero
    reads. The matched evicted split took 274 μs and one read. These are
    samples from a Clang Debug test fixture.
    
    ## Phase 1 · Parquet adapter
    
    [`ZdfPq`](../../../zdf_pq/README.md) loads the supported flat Parquet profile
    with foundation libzstd and saves native Zdf frames as uncompressed PLAIN V1.
    The loader drains its active writer before switching symbols. The exporter
    holds a finite read for the scan and publishes the file after successful
    footer finalization. The catalog keeps a typed `constants` object inside its
    existing JSON field. The old physical catalog layout stays compatible with
    existing stores. A Phase 1 process appended to and reopened a SQLite catalog
    created with the Phase 0 build.
    
    On Linux, all five final suites passed: `zdf-unit`, `zdf-integration`,
    `zdf_pq-unit`, `zdf_pq-integration` and `zdf_pq-interop`. The dependent Zdf
    examples rebuilt successfully. The scoped audit and both module audits
    reported zero findings. The standalone reader also ran under ASan and
    UBSan on 2,400 deterministic AAPL mutations and truncations.
    
    The pinned Zstandard fixture imported and exported across processes before
    Apache Parquet was installed. The optional Apache Parquet C++ 23.0.1 peer
    later compared all 846 AAPL rows by field and checked the native and
    mixed-symbol round trips, late rows, exact duplicates, failed input, and
    preservation of the destination after an overflow error. ELF dependency
    inspection confirmed that Arrow and Apache Parquet are linked by the test
    peer. The production adapter links libzstd for Parquet decoding.
    
    ## Verification environment
    
    - The downloaded AAPL file matched the SHA-256 recorded in [mapping.md](mapping.md).
    - The Linux `zconfig.sh` frontend configured Clang Debug and identified
      foundation `libzstd` 1.5.7. Both existing Zdf suites passed in `build/clang-debug`
      before the insertion rebuild.
    - The locked MSYS2 UCRT zstd 1.6.0 archive matched its repository checksum.
      It contains the x64 DLL, import library, header and `libzstd.pc`. The
      PowerShell frontend reached the Windows-specific setup script, which requires
      the native Windows environment. Native verification is pending.
    analysis.md
    index.md
    zdb_pq
    zdf
    zdf_pq
    zdf_pq
    ls: cannot access 'z*par*': No such file or directory
    EGM.md
    Makefile
    README.md
    interop
    itest
    src
    test
    docs/io.md:1:# I/O ownership and lifecycle
    docs/io.md:5:## I/O errors
    docs/io.md:12:## I/O sharding
    docs/io.md:66:### Allocator registration
    docs/io.md:95:### I/O Function Organization
    docs/io.md:121:### Cross-Shard Handoffs
    docs/io.md:135:### Lifetime
    docs/io.md:159:### Teardown
    docs/io.md:172:### Slow Receivers
    docs/style.md:1:# Code layout and naming
    docs/style.md:5:## Code style
    docs/style.md:6:### Header layout
    docs/style.md:37:### Indentation
    docs/style.md:53:### Multiline layout
    docs/style.md:105:### Compact layout and alignment
    docs/style.md:114:#### Members guarded by a lock
    docs/style.md:147:#### Nested data members
    docs/style.md:177:### Class and struct shape
    docs/style.md:185:## Naming
    docs/style.md:186:### Length and abbreviations
    docs/style.md:222:### Casing and member prefixes
    docs/style.md:258:### Accessors
    docs/style.md:271:### Trailing underscores
    docs/style.md:292:### Vocabulary
    docs/style.md:296:### Standard function name vocabulary
    docs/z_stl_boost_folly_bde_rust.md:1:# Z, STL, Boost, Folly, BDE/NTF and Rust equivalents
    docs/z_stl_boost_folly_bde_rust.md:18:## Contents
    docs/z_stl_boost_folly_bde_rust.md:180:# Zu - Framework underlying foundation
    docs/z_stl_boost_folly_bde_rust.md:182:## Abbreviated forwarding and move operations
    docs/z_stl_boost_folly_bde_rust.md:231:## Compile-time constants
    docs/z_stl_boost_folly_bde_rust.md:328:## Abbreviated type transformations and normalizations
    docs/z_stl_boost_folly_bde_rust.md:465:## Qualifier and reference constraints
    docs/z_stl_boost_folly_bde_rust.md:586:## Type identity and inheritance constraints
    docs/z_stl_boost_folly_bde_rust.md:658:## Conversion, construction and exception traits
    docs/z_stl_boost_folly_bde_rust.md:744:## Conditional types and compile-time queries
    docs/z_stl_boost_folly_bde_rust.md:825:## Compiler hints
    docs/z_stl_boost_folly_bde_rust.md:882:## Assertions, declarations and preprocessor utilities
    docs/z_stl_boost_folly_bde_rust.md:955:## Object storage and lifetime operations
    docs/z_stl_boost_folly_bde_rust.md:1027:## Array element storage and access
    docs/z_stl_boost_folly_bde_rust.md:1071:## Primitive numeric types and traits
    docs/z_stl_boost_folly_bde_rust.md:1104:## Checked arithmetic and floating-point intrinsics
    docs/z_stl_boost_folly_bde_rust.md:1161:## Byte order and byte swapping
    docs/z_stl_boost_folly_bde_rust.md:1210:## I/O status and demangling
    docs/z_stl_boost_folly_bde_rust.md:1243:## C interfaces
    docs/z_stl_boost_folly_bde_rust.md:1276:## Callable construction and invocation
    docs/z_stl_boost_folly_bde_rust.md:1349:## Lambda traits and constraints
    docs/z_stl_boost_folly_bde_rust.md:1462:## Compile-time switch and unroll
    docs/z_stl_boost_folly_bde_rust.md:1489:## Constant sequences and dispatch
    docs/z_stl_boost_folly_bde_rust.md:1546:## Constant-sequence conversions
    docs/z_stl_boost_folly_bde_rust.md:1609:## Type-list construction, access and slicing
    docs/z_stl_boost_folly_bde_rust.md:1703:## Type-list algorithms
    docs/z_stl_boost_folly_bde_rust.md:1789:## Compile-time strings
    docs/z_stl_boost_folly_bde_rust.md:1826:## Ownership and scope cleanup
    docs/z_stl_boost_folly_bde_rust.md:1891:## Comparison, hashing and null sentinels
    docs/z_stl_boost_folly_bde_rust.md:1988:## Bitmaps, bitfields and bit streams
    docs/z_stl_boost_folly_bde_rust.md:2045:## Boxed scalars and formatting adapters
    docs/z_stl_boost_folly_bde_rust.md:2094:## Arrays, spans and string interoperability
    docs/z_stl_boost_folly_bde_rust.md:2196:## Tuples, unions and empty values
    docs/z_stl_boost_folly_bde_rust.md:2237:## Array algorithms, iterators, sorting and searching
    docs/z_stl_boost_folly_bde_rust.md:2309:## Text tokenization
    docs/z_stl_boost_folly_bde_rust.md:2342:## Numeric input
    docs/z_stl_boost_folly_bde_rust.md:2391:## Numeric output and buffer sizing
    docs/z_stl_boost_folly_bde_rust.md:2464:## Formatting, streams and joining
    docs/z_stl_boost_folly_bde_rust.md:2521:## Time, identifiers and versions
    docs/z_stl_boost_folly_bde_rust.md:2570:## Fixed-point and decimal arithmetic
    docs/z_stl_boost_folly_bde_rust.md:2600:## Unicode conversion and measurement
    docs/z_stl_boost_folly_bde_rust.md:2657:## Binary-text and percent encoding
    docs/z_stl_boost_folly_bde_rust.md:2714:## Testing
    docs/z_stl_boost_folly_bde_rust.md:2744:## Structure reflection and facets
    docs/z_stl_boost_folly_bde_rust.md:2774:## ZuMatcher — compile-time multi-string matching
    docs/z_stl_boost_folly_bde_rust.md:2797:# Zm - Multithreading foundation
    docs/z_stl_boost_folly_bde_rust.md:2799:## Platform and cache alignment
    docs/z_stl_boost_folly_bde_rust.md:2835:## Atomic operations and locks
    docs/z_stl_boost_folly_bde_rust.md:2916:## Conditions, semaphores and blocking adapters
    docs/z_stl_boost_folly_bde_rust.md:2957:## Random number generation
    docs/z_stl_boost_folly_bde_rust.md:2982:## Clocks, timing statistics and retry policies
    docs/z_stl_boost_folly_bde_rust.md:3031:## Stack and scratch allocation
    docs/z_stl_boost_folly_bde_rust.md:3085:## Heaps and allocator integration
    docs/z_stl_boost_folly_bde_rust.md:3138:## Scratch-buffer codecs
    docs/z_stl_boost_folly_bde_rust.md:3161:## Intrusive ownership and callbacks
    docs/z_stl_boost_folly_bde_rust.md:3218:## Thread-local state and cleanup
    docs/z_stl_boost_folly_bde_rust.md:3259:## Assertions and diagnostic utilities
    docs/z_stl_boost_folly_bde_rust.md:3324:## Containers, indices and caches
    docs/z_stl_boost_folly_bde_rust.md:3448:## ZmRing — inter-thread communication
    docs/z_stl_boost_folly_bde_rust.md:3495:## Topology and threads
    docs/z_stl_boost_folly_bde_rust.md:3536:## Scheduling and engine lifecycle
    docs/z_stl_boost_folly_bde_rust.md:3569:## Runtime telemetry
    docs/z_stl_boost_folly_bde_rust.md:3592:# Zt - Framework types
    docs/z_stl_boost_folly_bde_rust.md:3594:## Platform and environment
    docs/z_stl_boost_folly_bde_rust.md:3620:## Boolean and enum vocabulary
    docs/z_stl_boost_folly_bde_rust.md:3664:## Text formatting
    docs/z_stl_boost_folly_bde_rust.md:3705:## Character case and encoding conversion
    docs/z_stl_boost_folly_bde_rust.md:3738:## Owning arrays, strings and scratch buffers
    docs/z_stl_boost_folly_bde_rust.md:3787:## Bitmaps and sliding windows
    docs/z_stl_boost_folly_bde_rust.md:3824:## Timezone conversion
    docs/z_stl_boost_folly_bde_rust.md:3847:## Demangling
    docs/z_stl_boost_folly_bde_rust.md:3870:## Regular expressions
    docs/z_stl_boost_folly_bde_rust.md:3893:# Ze - Framework error handling
    docs/z_stl_boost_folly_bde_rust.md:3895:## Native errors
    docs/z_stl_boost_folly_bde_rust.md:3947:## Diagnostic metadata and events
    docs/z_stl_boost_folly_bde_rust.md:3996:## Exceptions
    docs/z_stl_boost_folly_bde_rust.md:4029:# Zf - Structured metadata and format adapters
    docs/z_stl_boost_folly_bde_rust.md:4031:## Configuration trees and typed loading
    docs/z_stl_boost_folly_bde_rust.md:4070:## Structure reflection and serialization metadata
    docs/z_stl_boost_folly_bde_rust.md:4114:## Text and web formats
    docs/z_stl_boost_folly_bde_rust.md:4155:## Configuration formats
    docs/z_stl_boost_folly_bde_rust.md:4188:## Command-line binding
    docs/z_stl_boost_folly_bde_rust.md:4213:## Binary wire formats
    docs/z_stl_boost_folly_bde_rust.md:4250:# Zi - Framework I/O
    docs/z_stl_boost_folly_bde_rust.md:4252:## Native paths and scatter/gather descriptors
    docs/z_stl_boost_folly_bde_rust.md:4289:## Process and module utilities
    docs/z_stl_boost_folly_bde_rust.md:4333:## Directories and path completion
    docs/z_stl_boost_folly_bde_rust.md:4363:## File operations and structured output
    docs/z_stl_boost_folly_bde_rust.md:4404:## Addresses and name resolution
    docs/z_stl_boost_folly_bde_rust.md:4437:## I/O buffers, allocation and contexts
    docs/z_stl_boost_folly_bde_rust.md:4478:## Receive and transmit streams
    docs/z_stl_boost_folly_bde_rust.md:4511:## Message framing and transmission
    docs/z_stl_boost_folly_bde_rust.md:4541:## Event loops and connection multiplexing
    docs/z_stl_boost_folly_bde_rust.md:4590:## ZiRing — inter-process communication using shared memory
    docs/z_stl_boost_folly_bde_rust.md:4614:## Logging and assertions
    docs/z_stl_boost_folly_bde_rust.md:4647:## Resource tuning
    docs/z_stl_boost_folly_bde_rust.md:4674:## I/O telemetry
    docs/z_stl_boost_folly_bde_rust.md:4697:# Zpkt - Linux raw Ethernet packet I/O
    docs/z_stl_boost_folly_bde_rust.md:4703:## Packet interfaces and buffer ownership
    docs/z_stl_boost_folly_bde_rust.md:4750:## Packet backends
    docs/z_stl_boost_folly_bde_rust.md:4762:# Zutcp - User-mode TCP/IP stack
    docs/z_stl_boost_folly_bde_rust.md:4764:## User-mode TCP/IP stack
    docs/z_stl_boost_folly_bde_rust.md:4806:## TCP connection and recovery
    docs/z_stl_boost_folly_bde_rust.md:4847:# Zv - Framework server-side utilities
    docs/z_stl_boost_folly_bde_rust.md:4849:## Thread, stack and ring parameter binding
    docs/z_stl_boost_folly_bde_rust.md:4892:## Connection and multiplexer parameter binding
    docs/z_stl_boost_folly_bde_rust.md:4919:## Configuration file loading and saving
    docs/z_stl_boost_folly_bde_rust.md:4952:# Zpb - Protobuf implementation
    docs/z_stl_boost_folly_bde_rust.md:4954:## Protobuf wire format and typed messages
    docs/z_stl_boost_folly_bde_rust.md:4985:## Schema reflection and compiler
    docs/z_stl_boost_folly_bde_rust.md:5009:# Zfb - Flatbuffers
    docs/z_stl_boost_folly_bde_rust.md:5011:## FlatBuffers construction and access
    docs/z_stl_boost_folly_bde_rust.md:5042:## Schema reflection and compiler
    docs/z_stl_boost_folly_bde_rust.md:5066:# Zdbus - D-Bus clients, servers and typed message routing
    docs/z_stl_boost_folly_bde_rust.md:5068:## Addresses, authentication and framing
    docs/z_stl_boost_folly_bde_rust.md:5100:## Typed message adapters and runtime
    docs/z_stl_boost_folly_bde_rust.md:5129:# Ztcp - Asynchronous TCP links
    docs/z_stl_boost_folly_bde_rust.md:5131:## Buffer policies and byte streams
    docs/z_stl_boost_folly_bde_rust.md:5163:## TCP links and endpoints
    docs/z_stl_boost_folly_bde_rust.md:5193:# Ztls - TLS transport, cryptography and credential storage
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
    zdf/test/ZdfCompressTest.cc
    zdf/test/ZdfFloatTest.cc
    zdf/test/ZdfOpenFailureTest.cc
    zdf/test/ZdfSeriesTest.cc
    zdf/test/ZdfStatsTest.cc
    zdf/test/ZdfStoreTest.cc
    zdf/test/ZdfTest.cc
    zdf/test/ZdfTestCf.hh
    ✓ • 0ms

## Assistant

I’m using the Z discovery workflow to trace the existing Parquet and cuDF work. The repository also has its own FlatBuffers module, which could make Arrow IPC practical without adding a dependency.

## Activity

    $ cat arc/zdf/009_cudf/analysis.md; for d in zdf zdf_pq zfb; do ls $d/{,docs/}GUIDELINES.md; done; head -85 zfb/README.md; head -75 zdf_pq/README.md; rg '^#' docs/{framework,cpp,testing,build}.md
    ## cuDF
    
    **a cuDF column maps naturally to a Zdf series, and a cuDF table maps naturally to a Zdf dataframe.** The important distinction is that Zdf provides persistent, continuously updated storage, while cuDF provides GPU-resident data structures and computation.
    
    ## 1. Is cuDF a format or a library?
    
    cuDF is primarily a **library**. It also defines an in-memory data representation, based on Apache Arrow, and provides serialization facilities. It has no equivalent of a standard `.parquet` file format.
    
    There are three relevant technologies here.
    
    | Technology | Purpose | Representation |
    |---|---|---|
    | Apache Parquet | Persistent storage and interchange | Compressed columnar files |
    | Apache Arrow | In-memory interchange | Standardized columnar memory layout |
    | NVIDIA cuDF | GPU-accelerated dataframe processing | Arrow-compatible GPU memory |
    | Zdf | Embedded time-series database | Indexed, compressed series backed by Zdb |
    
    NVIDIA provides several API layers.
    
    - **`libcudf`** — CUDA C++ library implementing columns, tables and algorithms.
    - **`pylibcudf`** — Python bindings to libcudf.
    - **`cudf`** — Higher-level Python dataframe library with a pandas-like API.
    
    For Z, **libcudf is the appropriate integration target**. There is no need to involve Python.
    
    libcudf also provides `pack()` and `unpack()` for serializing tables into contiguous memory. I would treat these as library-specific transfer facilities and retain Parquet for portable file interchange.
    
    [NVIDIA cuDF overview](https://docs.nvidia.com/cudf/latest/) · [libcudf serialization](https://docs.nvidia.com/cudf/latest/libcudf/api_docs/copy_split/) · [Parquet file format](https://parquet.apache.org/docs/file-format/)
    
    ## 2. Mapping Zdf to cuDF
    
    The correspondence is remarkably close at the logical level.
    
    | Zdf | libcudf C++ | cuDF Python |
    |---|---|---|
    | `Series<Decoder>` | `cudf::column` | `cudf.Series` |
    | `TimeSeries` | Timestamp `cudf::column` | Datetime `Series` |
    | `DataFrame` | `cudf::table` | `cudf.DataFrame` |
    | Selected series range | `cudf::column_view` over materialized data | Series slice |
    | Dataframe projection | `cudf::table_view` over materialized data | DataFrame selection |
    | `ZfVSchema` | Column types plus separate metadata | Column names and dtypes |
    
    NVIDIA explicitly describes a column as a homogeneous array and a table as a collection of equal-length columns. These are precisely the logical abstractions Zdf already exposes. [libcudf developer guide](https://docs.nvidia.com/cudf/latest/libcudf/developer_guide/)
    
    There are, however, important differences.
    
    | Property | Zdf | libcudf |
    |---|---|---|
    | Lifetime | Persistent, potentially indefinite | In-memory allocation |
    | Storage | Compressed blocks | GPU buffers |
    | Access | Asynchronous readers and writers | CUDA operations |
    | Growth | Append, follow, late insertion | Finite materialized columns |
    | Nulls | Sentinel values | Validity bitmask |
    | Schema | Persisted, named, versioned | Types with separate naming metadata |
    | Indexing | Ordered series, logical offsets | Positional rows |
    | Computation | Storage-oriented reads and statistics | Parallel analytics |
    
    Consequently, the precise mapping is a **finite snapshot or projection** of a Zdf series or dataframe into a cuDF column or table.
    
    ## 3. The current Zdf API is already well suited to this
    
    Reviewing the current implementation, I would build directly on two existing interfaces.
    
    ### Series → column
    
    [`ZdfSeries.hh:577`](../../../zdf_db/src/ZdfDBColumn.hh#L577)
    
    ```cpp
    void read(
      Offset first, ZuSpan<Value> dest, ReadDoneFn doneFn,
      ZmRef<Reader> *cursor = nullptr) const;
    ```
    
    This already supports bounded bulk decoding into caller-provided memory, with optional reader reuse.
    
    An adapter could allocate pinned host memory, decode directly into it, perform the necessary conversions and asynchronously transfer the resulting data to GPU memory.
    
    ### Dataframe → table
    
    [`Zdf.hh:135`](../../../zdf_db/src/ZdfDBTable.hh#L135)
    
    ```cpp
    void read(
      Offset first,
      ZuSpan<const ReadColumn>,
      ReadDoneFn) const;
    ```
    
    The underlying representation in [`ZdfRead.hh:33`](../../../zdf_db/src/ZdfDBRead.hh#L33) is especially useful.
    
    ```cpp
    using ColumnValue = ZuUnion<ZuDecimal, double, int128_t>;
    using ColumnBuffer = ZuUnion<
      ZuSpan<ZuDecimal>, ZuSpan<double>, ZuSpan<int128_t>>;
    using ReadColumn = ZuTuple<SeriesIndex, ColumnBuffer>;
    ```
    
    This is already a column-oriented bulk extraction interface.
    
    Furthermore, [`ZdfRead.cc:168–222`](../../../zdf_db/src/ZdfDBRead.cc#L168-L222) handles:
    
    - Common retained row ranges.
    - Different logical starting offsets between series.
    - Null prefixes for subsequently introduced columns.
    - Coordinated completion of all selected column reads.
    
    Those are exactly the semantics needed to construct a rectangular cuDF table.
    
    **I would reuse this interface directly**, avoiding intermediate row objects, tuple construction and row-to-column transposition.
    
    ## 4. Type mapping
    
    The current Zdf type system has a good correspondence with libcudf, with one significant exception.
    
    | Zdf storage | libcudf target | Conversion |
    |---|---|---|
    | `double` | `FLOAT64` | Direct value transfer |
    | `ZuDecimal` | `DECIMAL128`, scale `-18` | Preserve the signed mantissa |
    | `TimeSeries` | `TIMESTAMP_NANOSECONDS` | Restore epoch and convert to Unix nanoseconds |
    | Signed integers through 64 bits | `INT8`–`INT64` | Checked narrowing from `int128_t` |
    | Unsigned integers through 64 bits | `UINT8`–`UINT64` | Checked conversion from `int128_t` |
    | Full-range `int128_t` | No native integer equivalent | Explicit conversion policy required |
    | Null sentinel | Validity mask | Generate bitmask |
    
    [libcudf data types](https://docs.nvidia.com/cudf/latest/libcudf/api_docs/utility_types/) · [libcudf null masks](https://docs.nvidia.com/cudf/latest/libcudf/api_docs/column_nullmask/)
    
    ### Decimal
    
    This is a particularly good fit.
    
    Zdf stores an integer mantissa with 18 implied fractional digits. libcudf supports a signed 128-bit fixed-point representation.
    
    The equivalent representations are:
    
    ```text
    Zdf       ZuDecimal mantissa × 10⁻¹⁸
    Parquet   DECIMAL(38, 18)
    libcudf   DECIMAL128, scale -18
    ```
    
    No floating-point conversion is necessary.
    
    ### Integer
    
    This is the largest mismatch.
    
    Zdf uses signed `int128_t` internally for all integer series. libcudf provides native integer types through 64 bits.
    
    For dataframe columns, the persisted schema can guide the target type. For standalone integer series, the caller should be able to select the target type.
    
    `DECIMAL128` with scale zero is another possible representation for sufficiently bounded integers, although it changes their computational type and cannot safely be assumed to cover every Zdf integer operation.
    
    I would prohibit silent truncation.
    
    ### Time
    
    Zdf's `TimeSeries` exposes epoch-relative decimal seconds. Its existing conversion helpers in [`ZdfSeries.hh:1733–1757`](../../../zdf_db/src/ZdfDBColumn.hh#L1733-L1757) provide the necessary semantics.
    
    The adapter should produce absolute Unix nanoseconds with range checking.
    
    ### Nulls
    
    Zdf's sentinel conventions require explicit conversion to cuDF validity masks. In particular, Zdf's floating-point NaN convention means that a round trip cannot preserve the distinction between a valid NaN and a null without additional information.
    
    ## 5. How this relates to the current `zdf_pq`
    
    The current `zdf_pq` is a file adapter with a native Parquet reader and writer, linking libzstd.
    
    It also implements application-level semantics beyond file decoding.
    
    - Frame selection using an ID column.
    - Event-time selection and ordering.
    - Frame constants.
    - Runtime schema construction.
    - Late insertion and duplicate preservation.
    - Decimal conversion and diagnostics.
    
    See [`ZdfPq.cc`](../../../zdf_pq/src/ZdfPq.cc) and [`ZdfPq.hh`](../../../zdf_pq/src/ZdfPq.hh).
    
    These semantics are worth preserving independently of any GPU integration.
    
    There are two useful paths between Zdf and cuDF.
    
    ```text
                       File interchange
    
        Zdf  ◄────►  ZdfPq  ◄────►  Parquet  ◄────►  cuDF
    
    
                       Direct GPU integration
    
        Zdf  ◄────►  ZdfCuDF  ◄────►  libcudf  ◄────►  GPU analytics
    ```
    
    libcudf already implements Parquet reading and writing, including chunked operations. [libcudf Parquet API](https://docs.rapids.ai/api/libcudf/stable/parquet_8hpp)
    
    ### Existing Parquet interoperability
    
    The current `zdf_pq` output should be suitable for cuDF consumption, subject to interoperability testing.
    
    The reverse direction needs more care.
    
    | Feature | Current `zdf_pq` reader | cuDF writer |
    |---|---|---|
    | Uncompressed | Supported | Available |
    | Zstandard | Supported | Available |
    | Snappy | Unsupported | Default |
    | V1 pages | Supported | Available, default |
    | V2 pages | Unsupported | Available |
    | Nested columns | Unsupported | Supported |
    | Varying strings | Unsupported | Supported |
    
    The immediate incompatibility is Snappy. The current reader explicitly rejects it in [`ZdfPqRead.cc:722`](../../../zdf_pq/src/ZdfPqRead.cc#L722).
    
    For cuDF-generated test fixtures, I would start with:
    
    ```python
    df.to_parquet(
        "ticks.parquet",
        compression="ZSTD",
        header_version="1.0",
        index=False
    )
    ```
    
    The schema, timestamp annotations and encodings must also fit the existing Zdf profile.
    
    [cuDF Parquet writer options](https://docs.nvidia.com/cudf/26.12/cudf/api_docs/api/cudf.DataFrame.to_parquet/)
    
    ## 6. Recommended integration
    
    I would introduce a separate optional **`zdf_cudf`** module alongside `zdf_pq`.
    
    ```text
    zdf/
        Zdf storage and readers
    
    zdf_pq/
        Parquet import/export
    
    zdf_cudf/
        GPU column and table materialization
        CUDA transfer and synchronization
        libcudf type conversion
    ```
    
    Keep CUDA, RMM and libcudf dependencies confined to the new module.
    
    The two initial operations would correspond directly to the requirements already recorded in [`TODO.md:9–11`](TODO.md#L9-L11).
    
    Conceptually:
    
    ```cpp
    ZdfCuDF::column(series, first, count, options, done);
    
    ZdfCuDF::table(frame, first, count, selection, options, done);
    ```
    
    Both should be asynchronous, one-call operations returning owning libcudf objects through completion callbacks. A reader-based overload could additionally consume a bounded range from an existing reader.
    
    For large datasets, support successive bounded batches.
    
    ### Execution model
    
    ```text
    Zdb compressed blocks
             │
             ▼
    Zdf bulk column readers
             │
             ▼
    Pinned host column buffers
             │
             ▼
    Asynchronous CUDA transfer
             │
             ▼
    Type conversion / validity masks
             │
             ▼
    cudf::column / cudf::table
             │
             ▼
    GPU analytics
    ```
    
    There is no general zero-copy path from existing Zdf storage. The compressed blocks must be decoded and the resulting data made GPU-accessible.
    
    The performance objective should be to minimize intermediate allocations and copies, overlap decoding and transfer, and avoid blocking Zdf shard threads on GPU synchronization.
    
    ## Conclusion
    
    I would pursue both integrations independently.
    
    - **`zdf_pq`** for persistent, portable dataset interchange.
    - **`zdf_cudf`** for direct GPU analytics over historical and live Zdf data.
    - **DLPack** subsequently for tensor-oriented consumers.
    
    The current Zdf bulk-read architecture is already a strong foundation for cuDF integration. I see no need to redesign the series or dataframe abstractions to accommodate it.
    
    This assessment is based on the current working-tree source, including the untracked `zdf_pq` module, and NVIDIA's API documentation. I haven't run GPU interoperability tests or modified the repository.
    ls: cannot access 'zdf/GUIDELINES.md': No such file or directory
    ls: cannot access 'zdf/docs/GUIDELINES.md': No such file or directory
    ls: cannot access 'zdf_pq/GUIDELINES.md': No such file or directory
    ls: cannot access 'zdf_pq/docs/GUIDELINES.md': No such file or directory
    ls: cannot access 'zfb/GUIDELINES.md': No such file or directory
    ls: cannot access 'zfb/docs/GUIDELINES.md': No such file or directory
    # Zfb: Flatbuffers
    
    `zfb` provides the FlatBuffers codec. Include `<zof/Zfb.hh>` and link with
    `libZfb`. It depends on `zi` for I/O and `zf` for field metadata.
    
    ## FlatBuffers
    
    **`Zfb` is intended for latency-sensitive use cases**, alongside `ZfJSON`
    and `ZfURI`. [Zfb.hh](src/Zfb.hh) uses compile-time field mapping, borrowed
    wire views, and direct downward-buffer construction to minimize copying and
    object materialization. Pooled I/O builders and transmit-stream integration
    allow serialization into framework I/O storage.
    
    ### Define the wire mapping
    
    Describe fields with `ZfStruct`, then associate a FlatBuffers type through ADL:
    
    ```cpp
    #include <zof/Zfb.hh>
    
    struct Record {
      unsigned value;
      ZuCSpan name;
    };
    
    ZfStruct(, (Record, FB),
      (value, (Ctor<0>), UInt32),
      (name,  (Ctor<1>), String));
    
    Zfb::AsTable<"example.Record"> ZfbFmt(Record *);
    ```
    
    The default facet is `ZuFacet::FB`; declare it with
    `ZfStruct(API, (Type, FB), ...)`. Render another facet with
    `ZfStructRender` and pass it to the codec when a separate wire field list is
    needed. `Zfb::AsStruct<"name">` describes inline structs; `Zfb::AsUnion` and
    `Zfb::Alt` describe union alternatives. `Zfb::AsEnum` names existing enum maps.
    
    Size prefixing is configured per facet and defaults to false. For example:
    
    ```cpp
    ZuStructFacet(Prefixed);
    ZfbConfig(Prefixed, Zfb_SizePrefixed<>);
    ZuStructReflect(Record, ZuFacet::Prefixed, ZuFacet::FB);
    
    Zfb::save<ZuFacet::Prefixed>(out, record);
    auto copy = Zfb::load<Record, ZuFacet::Prefixed>(out);
    ```
    
    `Zfb::Config<Facet>` resolves the `Zfb_Config(Facet *)` ADL hook. `view`,
    `handler`, typed `verify`, and reflection verification use the same facet
    configuration. `save<Facet, Filter>` has the same template argument order for
    builders and streams; builder callers still control when and how to finish
    an arena. Low-level `root`, verifier root access, and builder finishing retain
    explicit framing controls.
    
    `FB::FieldID<N>` supplies explicit wire field IDs, `FB::ID<"name">` overrides
    the schema name, and `FB::Align<N>` requests alignment. Implicit IDs follow
    field order. Explicit mappings must cover all fields consistently, remain
    contiguous, and reserve the discriminator slot preceding a union field.
    Metadata assertions diagnose invalid IDs, alignments, and name collisions.
    The codec implements canonical FlatBuffers wire layout without requiring
    generated C++ headers for ordinary framework use.
    
    ### Build, verify, and read
    
    ```cpp
    Record record{42, "worker"};
    ZiMultiplex mx;
    auto allocator = mx.allocator<Zi::IOBufType::App>();
    Zfb::IOBuilder<> builder{allocator->allocBuf()};
    auto bytes = builder.finish(Zfb::save(builder, record));
    if (!builder.failed() && Zfb::verify<Record>(bytes)) {
      auto view = Zfb::view<Record>(bytes);
      auto value = view.get<ZfField(Record, value)>();
      auto name = view.get<ZfField(Record, name)>();
      auto copy = Zfb::handler<Record>(bytes).ctor();
    }
    ```
    
    `finish()` returns a span into the builder's storage. Check `failed()` and
    `error()` for construction errors. `IOBuilder::buf()` transfers the backing
    `ZiIOBuf` owner and resets the arena. Detaching can compact the completed frame;
    obtain its span from the returned owner and retain that owner while borrowed
    results are in use. Clearing, reusing, or growing a builder can invalidate
    # Zdf Parquet
    
    `ZdfPq` loads Parquet observations into a [Zdf store](../zdf/README.md)
    and exports a dataframe by key. It links Zdf and foundation libzstd.
    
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
    
    ## Supported Parquet profile
    
    Load supports flat required and optional columns, multiple row groups,
    uncompressed and Zstandard V1 pages, PLAIN values, RLE definition levels,
    and RLE_DICTIONARY IDs. It accepts INT32 and INT64 integers, decimals
    on integer or fixed-array carriers, FLOAT and DOUBLE, and UTF-8 ID and
    constant fields. The event-time binding accepts raw signed INT64 Unix
    nanoseconds and the UTC nanosecond timestamp annotation. Nested and repeated
    fields, varying strings, and other page profiles are outside this profile.
    The reader permits up to 4096 fields, a 64 MiB footer, 64 MiB per page,
    and 256 MiB of retained expanded pages and dictionaries.
    
    Present decimals convert to Zdf's scale 18. A decimal that exceeds the
    Zdf range or loses fractional precision becomes null and is counted in
    `conversionErrors`. A source null produces a Zdf null. FLOAT promotes
    to DOUBLE and follows Zdf's NaN null convention.
    
    Save emits uncompressed PLAIN V1 pages.
    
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
    docs/testing.md:# Testing Z
    docs/testing.md:## Build and run
    docs/testing.md:## Environment and fixtures
    docs/testing.md:## Zpkt packet tests
    docs/testing.md:## Zutcp TCP tests
    docs/testing.md:## Logs and cleanup
    docs/testing.md:## Test port allocations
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

## Activity

    Opened https://arrow.apache.org/docs/format/CDataInterface.html

## Activity

    Opened https://arrow.apache.org/docs/format/CDataInterface.html

## Activity

    $ for d in zdf zdf_pq zfb; do ls $d/{,docs/}GUIDELINES.md; done; cat zdf/src/EGM.md | head -80; rg -n '^(###|####)|Zdf|ZmRef|ZuSpan|Zfb|ZmFn|ZtArray' docs/framework.md; sed -n '121,183p' docs/io.md; head -35 docs/cpp.md; sed -n '185,209p' docs/style.md; sed -n '5010,5029p' docs/z_stl_boost_folly_bde_rust.md; head -27 docs/testing.md; sed -n '/### Module layout/,+13p' docs/build.md; head -30 zdf/test/README.md; ls zdf_pq/{test,interop}; global -dx DataFrame | head
    ls: cannot access 'zdf/GUIDELINES.md': No such file or directory
    ls: cannot access 'zdf/docs/GUIDELINES.md': No such file or directory
    ls: cannot access 'zdf_pq/GUIDELINES.md': No such file or directory
    ls: cannot access 'zdf_pq/docs/GUIDELINES.md': No such file or directory
    ls: cannot access 'zfb/GUIDELINES.md': No such file or directory
    ls: cannot access 'zfb/docs/GUIDELINES.md': No such file or directory
    # Zdf dataframes and time series
    
    ## Overview
    
    Runtime dataframes and compressed field series backed by Zdb tables, with historical/live readers and incremental statistics.
    
    ## Interface
    
    - `Store` opens named series and catalogued dataframes by namespace and name.
      `DataFrame` exposes ordered series and binds a native schema or runtime
      tuple factory. [ZdfStore.hh:Store] [Zdf.hh:DataFrame] [Zdf.hh:Binding]
    - `Series<Decoder>` exposes seek/find readers, writer acquisition, counts, and reader/writer shutdown. Reader `Ctrl` supports seek/find, callback replacement, pause, stop, and purge. `TimeSeries` converts epoch-relative nanoseconds to scale-18 decimal seconds. [ZdfSeries.hh:Series] [ZdfSeries.hh:Reader::Ctrl] [ZdfSeries.hh:TimeSeries]
    - `IntDecoder` and `DecimalDecoder` pair with `IntEncoder` and `DecimalEncoder`
      for raw integers and scale-18 mantissas. `DeltaDecoder` and `DeltaEncoder`
      compose with either pair. `FloatDecoder` and `FloatEncoder` use XOR floating
      compression. `Blk` wraps packed metadata and cached payload rows.
      [ZdfCompress.hh:IntDecoder] [ZdfCompress.hh:DecimalDecoder] [ZdfBlk.hh:Blk]
    - `Stats` supplies count/total/mean/population variance/deviation; `StatsTree` adds duplicate-aware order, rank, median, and extrema. [ZdfStats.hh:Stats] [ZdfStats.hh:StatsTree]
    - Persistence uses six tables. `zdf.frame` holds the catalog and `zdf.series`
      holds series identity and the retained head. `zdf.blk_int`,
      `zdf.blk_decimal`, and `zdf.blk_float` hold typed block endpoints.
      `zdf.blk_data` holds their shared compressed payloads.
      [ZdfSchema.hh] [ZdfStore.cc:Store::dbCf]
    - `ColumnValue` and `ColumnBuffer` use matching integer, decimal and
      floating-point alternatives. Readers validate keys and spans before
      dispatch. `RowView` borrows historical batches or live row values.
      [ZdfRead.hh:RowView] [ZdfRead.cc:DataFrame::readBy]
    
    ## Invariants
    
    - The store outlives opened frames and operation callbacks. A frame owns
      its restored factory. Bindings, typed series handles, readers and writers
      retain the frame during use. [Zdf.hh:DataFrame] [ZdfSeries.hh:SeriesOwner]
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
      integer, 4–6 for decimal, 7 for floating point and 8 for time. The
      integer and decimal triplets are plain, delta and delta-of-delta.
      [ZdfStore.hh:Store::openSeries_] [ZdfTypes.hh:SeriesType]
    - Followers capture a replay end at subscription and an index end at
      each lookup. An exhausted indexed search resumes at its captured end.
      [ZdfRead.cc:FollowCtrl::locate] [ZdfRead.cc:FollowCtrl::pump]
    - Empty statistics return zero mean/variance; rank requires `0 <= n < 1`; median selects the upper middle for even counts. [ZdfStats.hh:Stats::mean] [ZdfStats.hh:Stats::var] [ZdfStats.hh:StatsTree::rank] [ZdfStats.hh:StatsTree::median]
    
    ## Side Effects
    
    - Store configuration may replace configured threads and add table configuration. Opening scans series keys, advances the next ID, commits created records, and loads block indexes. [ZdfStore.cc:Store::dbCf] [ZdfStore.cc:Store::Open]
    - Encoding mutates payload buffers and metadata. Appends notify live readers
      synchronously. Dataframe writers check `UInt128` fields once before any
      column append and reuse the checked values. A failure during appending
      stops the writer and leaves earlier columns advanced.
      [ZdfCompress.hh:IntEncoder_::write] [ZdfSeries.hh:Series::write_notify] [Zdf.cc:DFWriter::write]
    - Rollover/stop save block header and payload rows in separate nested callbacks, then unpin payload and notify the writer. These callbacks do not establish a cross-row durable transaction guarantee. [ZdfSeries.hh:Series::saveBlk] [ZdfSeries.hh:Series::savedBlk]
    - Reader stop releases pins and registration and schedules completion.
      Purge advances the in-memory head after the metadata commit. A rejected
      update preserves the old head. An aborted metadata row requires releasing
      the handle and reopening before another purge. Physical blocks remain
      stored, and cache eviction clears only the cached payload reference.
      [ZdfSeries.hh:Reader::finishStop] [ZdfSeries.hh:Series::purge] [ZdfSeries.hh:Series::unloadBlkData]
    - Statistics mutate accumulators; the duplicate-aware tree allocates and removes nodes. [ZdfStats.hh:Stats::add] [ZdfStats.hh:StatsTree::Alloc] [ZdfStatsTree.hh:stats_tree::erase]
    
    ## Verification
    
    From the configured repository root, run `make -j8 && make -C zdf test`. The module target invokes unit and integration tests. The SQLite persistence driver is registered in [../itest/CMakeLists.txt].
    10:### Third-party interoperability programs
    17:### Assertions
    26:### Type mechanics
    50:### Strings
    56:  - string spans: `ZuSpan<const char>` aka `ZuCSpan`
    57:    - mutable spans are often used in Z: `ZuSpan<char>`
    61:    - `ZtArray`: no builtin size, usually not null-terminated
    62:    - `ZtBuiltin`: `ZtArray` with builtin size
    64:    - spans: `ZuSpan<const uint8_t>` aka `ZuBSpan`.
    66:    - heap-allocated: `ZtArray<uint8_t>` aka `ZtBArray`
    68:    - `ZtScratch` (macro) - scratch on-stack `ZtArray`/`ZtString` with heap fallback
    70:    - `ZtString` and `ZtArray` can be tagged with a compile-time `ZmHeapID`
    79:### Errors and events
    121:### Fixed and floating point
    126:### Compile-time data and matching
    150:### Storage and lifetime
    190:  - use `ZmRef` for potentially shared objects
    193:### Formatting
    197:### Metadata
    199:#### Reflection
    210:  data. [`Zfb::Reflect`](../zfb/src/ZfbReflect.hh) uses FlatBuffers binary
    224:#### Native schemas and writable tuples
    244:#### Format adapters
    258:- Use metadata integrations instead of ad hoc parsing: JSON `ZfJSON`, ASN.1 `ZfASN1`, CLI `ZfCLI`, CSV `ZfCSV`, URI query `ZfURI`, and FlatBuffers `Zfb`.
    259:- Use `Zfb::save`, `Zfb::load`, typed views, and `Zfb::handler` for
    261:  Use `Zfb::IOBuilder` for pooled I/O buffers. Already serialized nested
    265:  generated by `Zfb`; verify external data at ingress, without re-verifying
    268:### Concurrency and sharding
    274:### Timers
    283:#### Timer Teardown
    297:### I/O and system integration
    304:### Tx streams
    324:### Dynamic modules
    361:### Containers and intrusion
    368:### Callbacks
    369:- Use `ZmFn` for type-erased lambdas.
    370:- Use `ZmFn`'s built-in capture when the callback needs only an object pointer
    371:  (including `this`) or a `ZmRef`. Pass the object as the first argument and
    373:  context in `ZmFn` and avoids allocating a closure.
    374:  `ZmFn<>{ZuMv(obj), [](Obj *obj) { obj->run(); }}` retains the `ZmRef`
    377:  `ZmFn<>::mvFn(ZuMv(obj), [](ZmRef<Obj> obj) { obj->run(); })`.
    380:  See the [single-capture examples](../zm/src/ZmFn.hh#L73-L77).
    384:### Tests
    397:### Tracing and debug logging
    405:### Persistence
    409:#### Embedded time-series database
    411:[Zdf](../zdf/README.md) embeds a low-latency, real-time time-series database
    ### Cross-Shard Handoffs
    Small fixed-size information may be snapshotted and captured by value when
    posting to another shard. Examples include scalar counters, packet numbers, or
    bounded ACK ranges.
    
    Large or variable-size information should not be captured directly by lambda.
    Write it into a buffer or queue owned by the destination shard, then capture
    only the handle and fixed metadata needed to consume it. For Tx work, this
    usually means writing into a Tx buffer on the Tx side.
    
    Do not use `ZmLock` to make non-owner access acceptable. A lock can protect
    memory, but it does not preserve the sharding model and tends to hide work
    running on the wrong I/O thread.
    
    ### Lifetime
    
    A synchronous visitor releases every copy and reference to the callback
    before returning. Arguments supplied to the callback have their own
    lifetimes. For example, `ZmBlock` invokes its callable immediately and
    waits for the semaphore post, which may be queued.
    For a one-shot `ZmBlock` handoff, finish using borrowed storage before calling
    the matching completion. In `done(fn())`, the call to `fn` finishes before
    `done` can wake the waiting caller.
    
    An instance method may retain a callback up to the receiver's destruction.
    For each borrow, compare the captured storage with the receiver, following a
    pointer to its pointee. When a caller establishes a shorter lifetime by
    joining threads or draining work, bracket the enclosing block containing
    both submission and completion, as in `benchLookup`. Place
    `@z{push; disable: escaping_callback_borrow}` immediately before it and
    `@z{pop}` after it. File-wide scopes begin below the includes.
    
    I/O buffers and dependent structures should use raw back-pointers to owning
    link/session/connection/... objects where that is the local pattern.
    The owner is responsible for draining or cancelling dependent structures during
    shutdown before destruction. Do not keep links alive by adding buffer-level reference
    churn unless the ownership model explicitly requires it.
    
    ### Teardown
    Sharded I/O teardown requires a 3-phase asynchronous process:
    1. prevent further ingress, timer and I/O work (e.g. `m_up = false`), and post a teardown continuation on the rx thread to drain rx activity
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
    
    ## FlatBuffers construction and access
    
    [Public API](https://github.com/kaldron-labs/z/blob/main/zfb/src/Zfb.hh) · [Module guide](../zfb/README.md)
    
    <table>
    <thead>
    <tr>
      <th scope="col" width="340" align="left">Z&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;</th>
      <th scope="col" width="240" align="left">Boost&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;</th>
      <th scope="col" width="280" align="left">Rust&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;</th>
    </tr>
    </thead>
    <tbody>
    <tr valign="top">
      <td><a href="https://github.com/kaldron-labs/z/blob/main/zfb/src/Zfb.hh"><code>Zfb</code></a> / <a href="https://github.com/kaldron-labs/z/blob/main/zfb/src/Zfb.hh"><code>FB</code></a> facet<br>➕ canonical FlatBuffers mapping from reflected C++ types without canonical generated headers</td>
      <td>Partial: <a href="https://www.boost.org/doc/libs/latest/libs/serialization/doc/index.html">Boost.Serialization</a></td>
      <td>Partial: <a href="https://docs.rs/flatbuffers/latest/flatbuffers/"><code>flatbuffers</code></a> (generated bindings)</td>
    </tr>
    <tr valign="top">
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
    ### Module layout
    - The Z modules are bundles of libraries and programs
    - Every Z module is succinctly named `z*`, e.g. `zu`, `zdb`
    - Z libraries scope naming with a corresponding prefix, e.g. `Zu`, `Zdb`
    - Every Z module has these required subdirectories:
      - `src`: library and program source code
      - `test`: unit tests using `ZuTest`/`ZuTestUtil` and emitting TAP
    - A module may also have these optional subdirectories when it has content of
      the corresponding role:
      - `util`: utility programs and scripts used by `itest`, `interop`, or `bench`
      - `itest`: integration tests using `ZuTest`/`ZuTestUtil` and emitting TAP
      - `example`: dependent programs demonstrating use of the module
      - `bench`: benchmark harnesses
      - `interop`: external interoperability tooling
    # Zdf tests
    
    Run the registered unit tests with the in-memory backend.
    
    ```sh
    make -C zdf test
    ```
    
    | Program | Coverage |
    | --- | --- |
    | `ZdfCompressTest` | Exact prefix and payload bytes for both integer and decimal histograms, signed predictor wrap, short-buffer retry, and resume for each predictor mode |
    | `ZdfStoreTest` | Catalog opens across two shards, native and runtime integer bindings, projection bounds, timestamp providers, epoch defaults, and schema compatibility |
    | `ZdfOpenFailureTest` | Startup scan, catalog lookup, integer and decimal block-index failures, block-save failures, and contention for the last usable series ID |
    | `ZdfSeriesTest` | Integer and decimal reads, later-block lookup, resumed append, purge and abort recovery, cold block failures, and reader cancellation |
    | `ZdfTest` | Typed buffers and keys, retention, direct writer notifications, reentrant appends, and repair |
    | `ZdfFloatTest` | Mixed integer and floating-point projections, indexed continuations, and native and runtime subscribers |
    | `ZdfStatsTest` | Incremental statistics, including count and extrema |
    
    The integer series tests cover nulls, both usable signed 128-bit limits,
    wrapping predictor differences and a difference with the null bit pattern.
    For plain, delta and delta-of-delta encoding they force byte-limited and
    4,096-value rollover independently, then check resumed writes and lookup
    across block boundaries. Duplicate keys return the earliest retained match
    after payload eviction, purge and writer reacquisition.
    
    The insertion tests exercise all 252 combinations of codec, position, run
    shape, source block state and count capacity through the public series
    writer. A live writer inserts before its first stop. The reload path reopens
    the series, evicts its cached payload and checks for a backing-store read.
    Each case checks the edited values immediately and after reopen, then appends
    zdf_pq/interop:
    CMakeLists.txt
    README.md
    zdfpqpeer.cc
    
    zdf_pq/test:
    CMakeLists.txt
    ZdfPqLoadTest.cc
    ZdfPqTestData.hh
    ZdfPqWireTest.cc
    DataFrame          16 zdf/src/Zdf.cc   DataFrame::DataFrame(Store *store, Shard shard, FrameString key) :
    DataFrame          34 zdf/src/Zdf.hh   class ZdfAPI DataFrame : public ZmHeap<DataFrame>, public ZmObject {
    ✓ • 0ms

## Activity

    $ sed -n '/### Storage and lifetime/,/### Formatting/p; /#### Native schemas/,/### Timers/p; /### I\/O and system integration/,/### Tx streams/p; /### Callbacks/,/### Tests/p; /#### Embedded time-series/,$p' docs/framework.md; sed -n '121,172p' docs/io.md; head -30 zdf_pq/interop/README.md; cat zdf/src/Zdf.hh | head -165; head -60 zdf/src/ZdfRead.hh; sed -n '130,235p' zdf/src/ZdfRead.cc; rg -n 'finite|Finite|read\(|beginRead|endRead' zdf_pq/src/ZdfPq.cc zdf/src/Zdf* | head -75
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
    - Use `ZmRing` and `ZiRing` for inter-thread and inter-process communication.
    
    ### Timers
    ### I/O and system integration
    - Use `ZiIOBuf` for buffer management.
    - I/O buffers are the exception to "prefer stack over heap": pooled heap buffers are preferred, move between threads by reference without copying, and allow run-time pool tuning.
    - Use `ZiLog` for logging.
    - Use `ZiFile` for file I/O, `ZiMMapFile` for memory-mapped I/O, and `ZiMultiplex` for network I/O multiplexing.
    - Use `ZiEventLoop` for interoperability with other event loops and handle types.
    
    ### Tx streams
    ### Callbacks
    - Use `ZmFn` for type-erased lambdas.
    - Use `ZmFn`'s built-in capture when the callback needs only an object pointer
      (including `this`) or a `ZmRef`. Pass the object as the first argument and
      take it as the first parameter of a captureless lambda. This keeps the
      context in `ZmFn` and avoids allocating a closure.
      `ZmFn<>{ZuMv(obj), [](Obj *obj) { obj->run(); }}` retains the `ZmRef`
      in the callback and borrows its pointee on each invocation.
    - For a one-shot callback that consumes the reference, use
      `ZmFn<>::mvFn(ZuMv(obj), [](ZmRef<Obj> obj) { obj->run(); })`.
      This transfers the stored reference into the invocation without incrementing
      its count. Choose the retaining form for callbacks that can run repeatedly.
      See the [single-capture examples](../zm/src/ZmFn.hh#L73-L77).
    - Use `ZiRxFn`/`ZiRxContext` for receive callbacks and
      `ZiTxFn`/`ZiTxContext` for transmit callbacks; both retain `ZmAnyFn` storage.
    
    ### Tests
    #### Embedded time-series database
    
    [Zdf](../zdf/README.md) embeds a low-latency, real-time time-series database
    in the application. It uses Zdb for persistence and caching. Its series and
    dataframes follow a model familiar to NumPy users. A series is a homogeneous
    one-dimensional sequence. A dataframe groups named series of potentially
    different types along a common row axis. For example, the timestamp, price
    and size at logical offset `i` describe the same tick.
    
    Standalone series and dataframe columns support `int128_t`, `ZuDecimal` and
    `double`. Integer fields retain their width and signedness in the schema
    and use `int128_t` for column reads and searches. Time series store decimal
    seconds relative to an epoch and expose `ZuTime` in timestamp bindings.
    
    - Open a standalone series for one measurement. For a dataframe, mark each
      persisted field with `Series`. Bind `ZfSchema<Tick>::instance()` for native
      rows or the frame's `factory()` for runtime `ZfVTuple` rows.
    - Use [`read()`](../zdf_db/README.md#reading-and-aligning-columns) to fill typed
      spans for selected columns. Use `follow()` to replay history and receive
      live rows on the same subscription. `caughtUp()` marks the end of replay.
    - Start at a row offset, an indexed value in a nondecreasing series or the
      primary timestamp. Columns added later return nulls before their first
      logical row. Prefix purging limits the retained history.
    
    See the [field and codec mapping](../zdf_db/README.md#field-and-codec-mapping)
    for the distinction between a row's field type and its stored series type.
    ### Cross-Shard Handoffs
    Small fixed-size information may be snapshotted and captured by value when
    posting to another shard. Examples include scalar counters, packet numbers, or
    bounded ACK ranges.
    
    Large or variable-size information should not be captured directly by lambda.
    Write it into a buffer or queue owned by the destination shard, then capture
    only the handle and fixed metadata needed to consume it. For Tx work, this
    usually means writing into a Tx buffer on the Tx side.
    
    Do not use `ZmLock` to make non-owner access acceptable. A lock can protect
    memory, but it does not preserve the sharding model and tends to hide work
    running on the wrong I/O thread.
    
    ### Lifetime
    
    A synchronous visitor releases every copy and reference to the callback
    before returning. Arguments supplied to the callback have their own
    lifetimes. For example, `ZmBlock` invokes its callable immediately and
    waits for the semaphore post, which may be queued.
    For a one-shot `ZmBlock` handoff, finish using borrowed storage before calling
    the matching completion. In `done(fn())`, the call to `fn` finishes before
    `done` can wake the waiting caller.
    
    An instance method may retain a callback up to the receiver's destruction.
    For each borrow, compare the captured storage with the receiver, following a
    pointer to its pointee. When a caller establishes a shorter lifetime by
    joining threads or draining work, bracket the enclosing block containing
    both submission and completion, as in `benchLookup`. Place
    `@z{push; disable: escaping_callback_borrow}` immediately before it and
    `@z{pop}` after it. File-wide scopes begin below the includes.
    
    I/O buffers and dependent structures should use raw back-pointers to owning
    link/session/connection/... objects where that is the local pattern.
    The owner is responsible for draining or cancelling dependent structures during
    shutdown before destruction. Do not keep links alive by adding buffer-level reference
    churn unless the ownership model explicitly requires it.
    
    ### Teardown
    Sharded I/O teardown requires a 3-phase asynchronous process:
    1. prevent further ingress, timer and I/O work (e.g. `m_up = false`), and post a teardown continuation on the rx thread to drain rx activity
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
    # Zdf Parquet interoperability
    
    Select `--interop-modules zdf_pq` to build the Apache Parquet C++ peer alongside
    the cross-process test driver. The peer writes Zstandard V1 fixtures with
    per-row-group symbol dictionaries and reads the files that Zdf exports. The
    driver opens SQLite in separate processes and never links the canonical
    library.
    
    The suite verifies native frames with and without a currency constant, plus
    mixed symbols, late rows, duplicate times and exact duplicate rows. It also
    checks that a null timestamp or conflicting currency stops a file before
    the following valid row is submitted. The independent reader compares typed
    values, nulls and signed zero. The mixed fixture includes the entire signed
    64-bit trade-count range.
    
    Set `ZDF_PQ_AAPL` to the absolute path of the pinned file after checking its
    SHA-256 against the [fixture mapping](../../arc/zdf/006_parquet/mapping.md).
    With this fixture the peer compares all 846 exported rows, verifies timestamp
    and integer carriers, and checks that the five decimal columns use 16-byte
    DECIMAL(38,18).
    
    ```sh
    ./zconfig.sh --non-interactive --components df_pq --interop-modules zdf_pq
    cmake --build build/clang-release --target zdf_pq-interop-tests
    ZDF_PQ_AAPL=/path/to/AAPL.parquet ctest --test-dir build/clang-release \
      -L '^zdf_pq-interop$' --output-on-failure
    ```
    
    On Windows, use `zconfig.ps1` with the same selectors and put the compatible
    MSYS2 UCRT64 dependency binaries on `PATH`.
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2024 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    // Runtime dataframes and row bindings
    
    #ifndef Zdf_HH
    #define Zdf_HH
    
    #ifndef ZdfLib_HH
    #include <zof/ZdfLib.hh>
    #endif
    
    #include <zof/ZuSemVer.hh>
    #include <zof/ZuPtr.hh>
    
    #include <zof/ZmHeap.hh>
    #include <zof/ZmRef.hh>
    
    #include <zof/ZtArray.hh>
    
    #include <zof/ZfTuple.hh>
    
    #include <zof/ZdfRead.hh>
    #include <zof/ZdfSeries.hh>
    
    namespace Zdf {
    
    class Store;
    class RowBinding;
    class DFWriter;
    
    class ZdfAPI DataFrame : public ZmHeap<DataFrame>, public ZmObject {
    friend inline ZuStringT<"Zdf.DataFrame"> ZmHeapID(DataFrame *);
    friend class Store;
    friend class RowBinding;
    friend class DFWriter;
    friend class FollowCtrl;
    template <typename> friend class Series;
    
    public:
      struct Codec {
        using T = SeriesType::T;
        enum {
          Plain = SeriesType::Decimal, Delta = SeriesType::DecimalDelta,
          Delta2 = SeriesType::DecimalDelta2, Float = SeriesType::Float, Time = SeriesType::Time,
          Int = SeriesType::Int, IntDelta = SeriesType::IntDelta, IntDelta2 = SeriesType::IntDelta2
        };
      };
    
      using SeriesRef = ZuUnion<
        ZmRef<Series<DecimalDecoder>>,
        ZmRef<Series<DeltaDecoder<DecimalDecoder>>>,
        ZmRef<Series<DeltaDecoder<DeltaDecoder<DecimalDecoder>>>>,
        ZmRef<Series<FloatDecoder>>,
        ZmRef<TimeSeries>,
        ZmRef<Series<IntDecoder>>,
        ZmRef<Series<DeltaDecoder<IntDecoder>>>,
        ZmRef<Series<DeltaDecoder<DeltaDecoder<IntDecoder>>>>>;
    
      struct Column {
        const ZfVField    *field = nullptr;
        unsigned        slot = 0;
        Codec::T        codec = Codec::Plain;
        bool        primary = false;
        SeriesRef        series;
        Offset        start = 0;
    
        unsigned valueType() const;
        Offset end() const;
      };
    
      using Columns = ZtArray<Column, ZtArrayHeapID<"Zdf.Columns">>;
    
      static Event describe(const ZfVSchema *, Columns &);
      static bool compatible(const Column &, const Column &);
    
      ~DataFrame();
    #ifdef ZmObject_DEBUG
      bool deref(const void *referrer = nullptr) const;
    #else
      bool deref() const;
    #endif
      void run(ZmFn<void()> fn) const;
      void invoke(ZmFn<void()> fn) const;
      bool invoked() const;
      bool opened() const;
      Event reopenError() const;
    
      const FrameString &key() const { return m_key; }
      const FrameKey &frameKey() const { return m_frameKey; }
      const ZfVTuple *constants() const { return m_constants; }
      const ZfVField *idField() const { return m_idField; }
      Shard shard() const { return m_shard; }
      ZuSemVer version() const { return m_version; }
      ZuTime epoch() const { return m_epoch; }
      ZfFactory *factory() { return &m_factory; }
      const ZfVSchema *schema() const { return &m_factory; }
      const Columns &columns() const { return m_columns; }
      Offset count() const { return m_editEnd == MaxOffset ? m_columns[0].end() : m_editEnd; }
      Offset start(SeriesIndex index) const { return m_columns[index].start; }
      SeriesIndex seriesIndex(ZuCSpan id) const;
      class AnySeries : public SeriesRef {
      public:
        AnySeries(const DataFrame *df, const SeriesRef &series) : SeriesRef{series}, m_frame{df} { }
      private:
        ZmRef<const DataFrame>    m_frame;
      };
      AnySeries series(SeriesIndex i) const {
        return {this, i < m_columns.length() ? m_columns[i].series : SeriesRef{}};
      }
    
      template <typename S> struct SeriesHandle {
        ZmRef<const DataFrame>    frame;
        ZmRef<S>            ref;
        S *operator ->() const { return ref.ptr(); }
        explicit operator bool() const { return bool(ref); }
      };
      template <typename S> SeriesHandle<S> series(SeriesIndex i) const {
        if (i >= m_columns.length()) return {};
        const auto &entry = m_columns[i].series;
        if (entry.template is<ZmRef<S>>()) return {this, entry.template p<ZmRef<S>>()};
        return {};
      }
    
      ZmRef<RowBinding> bind(ZfVSchema *schema);
      ZmRef<RowBinding> bindTime(ZfVSchema *schema, SeriesIndex index);
      ZmRef<RowBinding> project(ZfVSchema *schema);
      template <typename Schema> auto bind(Schema *schema);
      template <typename Schema> auto bindTime(Schema *schema, SeriesIndex index);
      template <typename Schema> auto project(Schema *schema);
    
      void read(Offset first, ZuSpan<const ReadColumn>, ReadDoneFn) const;
      void readBy(SeriesIndex, ColumnValue, ZuSpan<const ReadColumn>, ReadDoneFn) const;
      void readTime(ZuTime, ZuSpan<const ReadColumn>, ReadDoneFn) const;
      using FindFn = ZmFn<void(Offset, LookupResult)>;
      void locate(SeriesIndex, ColumnValue, FindFn) const;
      void locateTime(ZuTime, FindFn) const;
      ZmRef<FollowCtrl> follow(
        Offset first, ZuSpan<const SeriesIndex>, RowFn, CaughtUpFn = {}, ErrorFn = {});
      ZmRef<FollowCtrl> followBy(
        SeriesIndex, ColumnValue, ZuSpan<const SeriesIndex>,
        RowFn, CaughtUpFn = {}, ErrorFn = {});
      ZmRef<FollowCtrl> followTime(
        ZuTime, ZuSpan<const SeriesIndex>, RowFn, CaughtUpFn = {}, ErrorFn = {});
    
    private:
      DataFrame(Store *, Shard, FrameKey, FrameString);
      void readUntil(Offset, Offset, ZuSpan<const ReadColumn>, ReadDoneFn, ReadBatch &) const;
      Columns &editColumns() { return m_columns; }
      void metadata(ZuSemVer version, ZuTime epoch) { m_version = version; m_epoch = epoch; }
      void frameValues(const ZfVField *id, ZuPtr<ZfVTuple> values) {
        m_idField = id;
        m_constants = ZuMv(values);
      }
      void invalidate();
      void saveStarts(Starts, ZmFn<void(bool)>);
      void editFailed(const Event &);
      Event editingError() const;
      Event pinRead(ReadDoneFn &) const;
      void unpinRead() const;
      void inserted(Offset);
      void resumeReaders();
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
    #include <zof/ZdfSeries.hh>
    
    namespace Zdf {
    
    class DataFrame;
    class FollowCtrl;
    class RowBinding;
    
    using ColumnValue = ZuUnion<ZuDecimal, double, int128_t>;
    using ColumnBuffer = ZuUnion<ZuSpan<ZuDecimal>, ZuSpan<double>, ZuSpan<int128_t>>;
    using ReadColumn = ZuTuple<SeriesIndex, ColumnBuffer>;
    using ReadDoneFn = Reader<DecimalDecoder>::ReadDoneFn;
    
    // Owns the selected column storage for successive historical reads.
    class ReadBatch {
      template <typename T>
      using Values = ZtArray<T, ZtArrayHeapID<"Zdf.ReadBatch">>;
      using Cursor = ZuUnion<void,
        ZmRef<Reader<DecimalDecoder>>,
        ZmRef<Reader<DeltaDecoder<DecimalDecoder>>>,
        ZmRef<Reader<DeltaDecoder<DeltaDecoder<DecimalDecoder>>>>,
        ZmRef<Reader<FloatDecoder>>,
        ZmRef<Reader<IntDecoder>>,
        ZmRef<Reader<DeltaDecoder<IntDecoder>>>,
        ZmRef<Reader<DeltaDecoder<DeltaDecoder<IntDecoder>>>>>;
    
    public:
      enum { Size = 32 };
    
      ~ReadBatch() { null(); }
    
      template <typename ValueType>
      void init(ZuSpan<ReadColumn> selection, ValueType &&valueType) {
        m_cursors.length(selection.length());
        uint64_t counts[ColumnValue::N]{};
        for (const auto &entry : selection) ++counts[valueType(entry.p<0>())];
      locate(index, ZuMv(key), ZuMv(fn));
    }
    
    struct ReadJoin : public ZmHeap<ReadJoin>, public ZmObject {
    friend inline ZuStringT<"Zdf.ReadJoin"> ZmHeapID(ReadJoin *);
    
      ZmRef<const DataFrame>    frame;
      ReadDoneFn            fn;
      Event                error;
      ReadRange            range;
      uint64_t            pending;
    
      ReadJoin(
        const DataFrame *frame_, ReadDoneFn fn_, ReadRange range_, uint64_t pending_)
      :
        frame{frame_}, fn{ZuMv(fn_)}, range{range_}, pending{pending_}
      { }
    
      void complete() {
        if (--pending) return;
        if (error) fn(ZuMv(error));
        else fn(range);
      }
    
      void done(Offset count, Offset next, ReadResult result) {
        if (result.type()) {
          if (!error) error = ZuMv(result.p<1>());
        } else {
          const auto &actual = result.p<0>();
          if (!error && (actual.filled != count || actual.next != next))
        error = ZeEXCEPT(Error, "Zdf", ([
          key = ZeString{frame->key()}, first = range.next - range.filled
        ](auto &s) { s << key << " projected read changed range at offset " << first; }));
        }
        complete();
      }
    };
    
    static void readRange(
      const DataFrame &frame, Offset first, Offset end,
      ZuSpan<const ReadColumn> selection, ReadDoneFn fn, ReadBatch *batch = nullptr)
    {
      if (!frame.opened()) { fn(frame.reopenError()); return; }
      auto head = Offset{0};
      auto capacity = MaxOffset;
      const auto &columns = frame.columns();
      for (const auto &entry : selection) {
        const auto &column = columns[entry.p<0>()];
        if (auto offset = retained(column); offset > head) head = offset;
        if (auto offset = seriesEnd(column); offset < end) end = offset;
        auto length = entry.p<1>().cdispatch(
          [](auto, auto span) -> Offset { return span.length(); });
        if (length < capacity) capacity = length;
      }
      if (first == MaxOffset) first = end;
      else if (first < head) first = head;
      auto count = first < end ? end - first : 0;
      if (capacity < count) count = capacity;
      if (!count) {
        fn(ReadRange{0, first});
        return;
      }
    
      ZmRef<ReadJoin> join =
        new ReadJoin{&frame, ZuMv(fn), {count, first + count}, selection.length() + 1};
      for (unsigned i = 0; i < selection.length(); ++i) {
        const auto &entry = selection[i];
        const auto &column = columns[entry.p<0>()];
        column.series.cdispatch([
          &column, &entry, &join, first, count, batch, i
        ](auto, const auto &series) {
          using Series = typename ZuDecay<decltype(series)>::T;
          using Value = typename Series::Value;
          auto dest = entry.p<1>().p<ZuSpan<Value>>();
          Offset prefix = first < column.start ? column.start - first : 0;
          if (prefix > count) prefix = count;
          for (Offset i = 0; i < prefix; ++i)
        dest[i] = ZuCmp<Value>::null();
          if (prefix == count) {
        join->complete();
        return;
          }
          auto physical = first + prefix - column.start;
          auto length = count - prefix;
          series->read(physical, {dest.data() + prefix, length}, [
        join, next = physical + length, length
          ](ReadResult result) {
        join->done(length, next, ZuMv(result));
          }, batch ? batch->cursor<typename Series::Reader>(i) : nullptr);
        });
      }
      join->complete();
    }
    
    void DataFrame::read(
      Offset first, ZuSpan<const ReadColumn> selection, ReadDoneFn fn) const
    {
      ZmAssert(invoked());
      if (!checkRead(*this, selection)) {
        fn(readError("invalid dataframe read selection"));
        return;
      }
      if (auto error = pinRead(fn)) { fn(ZuMv(error)); return; }
      readRange(*this, first, MaxOffset, selection, ZuMv(fn));
    }
    
    zdf/src/Zdf.cc:692:      series->read(physical - before, {neighbors, length}, [
    zdf/src/Zdf.cc:947:void RowBinding::read(Offset first, Offset count, RowFn row, ReadDoneFn done)
    zdf/src/Zdf.cc:981:    read(0, 0, ZuMv(row), ZuMv(done));
    zdf/src/Zdf.cc:998:    read(0, 0, ZuMv(row), ZuMv(done));
    zdf/src/ZdfScale.hh:127:  bool read(int128_t &value) {
    zdf/src/ZdfScale.hh:128:    if (!m_scale) return m_codec.template p<D>().read(value);
    zdf/src/ZdfScale.hh:129:    if (!m_codec.template p<Compact>().read(value)) return false;
    zdf_pq/src/ZdfPq.cc:337:    series->read(end - start - 1, {&m_tailOffset, 1}, [
    zdf/src/ZdfSeries.hh:228:  void read(ZuSpan<Value> dest, Offset end, ReadDoneFn doneFn, bool keep = false) {
    zdf/src/ZdfSeries.hh:577:  void read(
    zdf/src/ZdfSeries.hh:604:    reader->read(dest, end, ZuMv(doneFn), cursor);
    zdf/src/ZdfSeries.hh:1985:  const bool finite = m_end != MaxOffset;
    zdf/src/ZdfSeries.hh:1992:    if (finite && m_dest.length() && m_filled == m_dest.length()) {
    zdf/src/ZdfSeries.hh:1997:      if (finite) {
    zdf/src/ZdfSeries.hh:2062:    if (finite) {
    zdf/src/ZdfSeries.hh:2087:    if (ZuUnlikely(!m_decoder.read(raw))) {
    zdf/src/ZdfSeries.hh:2098:    if (!m_decoder.read(raw)) {
    zdf/src/ZdfRead.cc:214:      series->read(physical, {dest.data() + prefix, length}, [
    zdf/src/ZdfRead.cc:224:void DataFrame::read(
    zdf/src/ZdfBlk.hh:122:      if (!decoder.read(values[i])) return 0;
    zdf/src/ZdfCompress.hh:160:  bool read(int128_t &value) {
    zdf/src/ZdfCompress.hh:174:  // same as read(), but discards value
    zdf/src/ZdfCompress.hh:445:  bool read(int128_t &value_) {
    zdf/src/ZdfCompress.hh:447:    if (ZuUnlikely(!Base::read(value))) return false;
    zdf/src/ZdfCompress.hh:577:  bool read(double &value) {
    zdf/src/ZdfCompress.hh:587:  // same as read(), but discards value
    zdf/src/Zdf.hh:135:  void read(Offset first, ZuSpan<const ReadColumn>, ReadDoneFn) const;
    zdf/src/Zdf.hh:254:  void read(Offset, Offset, RowFn, ReadDoneFn);
    zdf/src/Zdf.hh:481:  void read(Offset first, Offset count, RowFn row, ReadDoneFn done) {
    zdf/src/Zdf.hh:482:    m_binding->read(first, count, wrap(ZuMv(row)), ZuMv(done));
    ✓ • 0ms

## Activity

    $ rg -n "pinRead|readers|ReadGuard|ReadLock|ReadPin|m_reads|read\(|m_scan|holdRead|m_read" zdf_pq/src/ZdfPq*.cc zdf/src/{Zdf.cc,Zdf.hh,ZdfRead.cc}; sed -n '36,90p' zdf/src/Zdf.hh; cat zdf_pq/interop/README.md | head -25; sed -n '1731,1764p' zdf/src/ZdfSeries.hh; rg 'arrow|Arrow' -g '*.{hh,cc,md}' -i zdf* zfb | grep -ivE 'narrow|arrow::|arrow/' | head -26; head -35 docs/adapter_patterns.md
    zdf/src/ZdfRead.cc:104:  ++m_reads;
    zdf/src/ZdfRead.cc:108:    self->unpinRead();
    zdf/src/ZdfRead.cc:214:      series->read(physical, {dest.data() + prefix, length}, [
    zdf/src/ZdfRead.cc:224:void DataFrame::read(
    zdf/src/ZdfRead.cc:232:  if (auto error = pinRead(fn)) { fn(ZuMv(error)); return; }
    zdf/src/ZdfRead.cc:254:  if (auto error = pinRead(fn)) { fn(ZuMv(error)); return; }
    zdf/src/ZdfRead.cc:297:Event DataFrame::pinRead(ReadDoneFn &fn) const
    zdf/src/ZdfRead.cc:301:  ++m_reads;
    zdf/src/ZdfRead.cc:303:    self->unpinRead();
    zdf/src/ZdfRead.cc:309:void DataFrame::unpinRead() const
    zdf/src/ZdfRead.cc:311:  if (!--m_reads && m_editPending) run(ZuMv(m_editPending));
    zdf/src/ZdfRead.cc:379:  else m_frame->m_readers = m_nextReader;
    zdf/src/ZdfRead.cc:428:  m_nextReader = frame.m_readers;
    zdf/src/ZdfRead.cc:430:  frame.m_readers = this;
    zdf/src/ZdfRead.cc:449:  ++m_frame->m_reads;
    zdf/src/ZdfRead.cc:455:  m_frame->unpinRead();
    zdf/src/ZdfRead.cc:479:  ++m_frame->m_reads;
    zdf/src/ZdfRead.cc:485:  m_frame->unpinRead();
    zdf/src/ZdfRead.cc:602:  Dispatch dispatch{m_dispatch, m_readers, offset, row};
    zdf/src/ZdfRead.cc:609:  for (auto reader = m_readers; reader; reader = reader->m_nextReader) {
    zdf/src/ZdfRead.cc:621:  if (!m_readers) return;
    zdf/src/ZdfRead.cc:623:    Dispatch dispatch{self->m_dispatch, self->m_readers, 0, {}};
    zdf_pq/src/ZdfPq.cc:41:    if (auto e = m_reader.open(path); !!e) { finish(ZuMv(e)); return; }
    zdf_pq/src/ZdfPq.cc:83:    auto fields = m_reader.fields();
    zdf_pq/src/ZdfPq.cc:121:    auto fields = m_reader.fields();
    zdf_pq/src/ZdfPq.cc:165:    auto next = m_reader.next(m_row);
    zdf_pq/src/ZdfPq.cc:169:    auto idName = m_reader.fields()[m_id].name;
    zdf_pq/src/ZdfPq.cc:177:    auto timeName = m_reader.fields()[m_time].name;
    zdf_pq/src/ZdfPq.cc:220:    auto fields = m_reader.fields();
    zdf_pq/src/ZdfPq.cc:337:    series->read(end - start - 1, {&m_tailOffset, 1}, [
    zdf_pq/src/ZdfPq.cc:450:  Reader        m_reader;
    zdf/src/Zdf.cc:76:  while (m_readers) {
    zdf/src/Zdf.cc:77:    ZmRef<FollowCtrl> reader{m_readers};
    zdf/src/Zdf.cc:302:    m_readable &= field.readable;
    zdf/src/Zdf.cc:319:  if (!!m_error || m_project || !m_readable ||
    zdf/src/Zdf.cc:345:  m_binding{binding}, m_timeFn{ZuMv(timeFn)}, m_ready{ZuMv(ready)}, m_error{ZuMv(error)}
    zdf/src/Zdf.cc:394:    auto fn = ZuMv(m_ready);
    zdf/src/Zdf.cc:423:  m_ready = {};
    zdf/src/Zdf.cc:498:  const bool notify = df->m_readers;
    zdf/src/Zdf.cc:618:    if (df.m_reads)
    zdf/src/Zdf.cc:692:      series->read(physical - before, {neighbors, length}, [
    zdf/src/Zdf.cc:936:    if (auto error = m_df->pinRead(done)) { done(ZuMv(error)); return; }
    zdf/src/Zdf.cc:947:void RowBinding::read(Offset first, Offset count, RowFn row, ReadDoneFn done)
    zdf/src/Zdf.cc:981:    read(0, 0, ZuMv(row), ZuMv(done));
    zdf/src/Zdf.cc:984:  if (auto error = m_df->pinRead(done)) { done(ZuMv(error)); return; }
    zdf/src/Zdf.cc:998:    read(0, 0, ZuMv(row), ZuMv(done));
    zdf/src/Zdf.cc:1001:  if (auto error = m_df->pinRead(done)) { done(ZuMv(error)); return; }
    zdf_pq/src/ZdfPqRead.cc:565:    if (auto err = read(0, {start, sizeof(start)})) return err;
    zdf_pq/src/ZdfPqRead.cc:566:    if (auto err = read(size - sizeof(end), {end, sizeof(end)})) return err;
    zdf_pq/src/ZdfPqRead.cc:574:    if (auto err = read(m_footer, {footer.data(), n})) return err;
    zdf_pq/src/ZdfPqRead.cc:662:  ZeException read(int64_t offset, ZuSpan<uint8_t> dest) {
    zdf_pq/src/ZdfPqRead.cc:663:    auto read = m_file.pread(offset, dest.data(), unsigned(dest.length()));
    zdf_pq/src/ZdfPqRead.cc:760:    if (auto err = read(column.next, {m_header.data(), n})) return err;
    zdf_pq/src/ZdfPqRead.cc:767:      if (auto err = read(column.next, {m_header.data(), n})) return err;
    zdf_pq/src/ZdfPqRead.cc:792:    else if (auto err = read(offset, {column.page.data(), unsigned(page.uncompressed)}))
    zdf_pq/src/ZdfPqRead.cc:802:      if (auto err = read(offset, {src, unsigned(page.compressed)})) return err;
    zdf/src/Zdf.hh:135:  void read(Offset first, ZuSpan<const ReadColumn>, ReadDoneFn) const;
    zdf/src/Zdf.hh:162:  Event pinRead(ReadDoneFn &) const;
    zdf/src/Zdf.hh:163:  void unpinRead() const;
    zdf/src/Zdf.hh:190:  FollowCtrl        *m_readers = nullptr;
    zdf/src/Zdf.hh:192:  mutable unsigned    m_reads = 0;
    zdf/src/Zdf.hh:254:  void read(Offset, Offset, RowFn, ReadDoneFn);
    zdf/src/Zdf.hh:295:  bool            m_readable = true;
    zdf/src/Zdf.hh:354:    df.m_readers || m_timeFn || m_binding->checkedFields())
    zdf/src/Zdf.hh:394:  RowBinding::ReadyFn    m_ready;
    zdf/src/Zdf.hh:481:  void read(Offset first, Offset count, RowFn row, ReadDoneFn done) {
    zdf/src/Zdf.hh:482:    m_binding->read(first, count, wrap(ZuMv(row)), ZuMv(done));
    friend inline ZuStringT<"Zdf.DataFrame"> ZmHeapID(DataFrame *);
    friend class Store;
    friend class RowBinding;
    friend class DFWriter;
    friend class FollowCtrl;
    template <typename> friend class Series;
    
    public:
      struct Codec {
        using T = SeriesType::T;
        enum {
          Plain = SeriesType::Decimal, Delta = SeriesType::DecimalDelta,
          Delta2 = SeriesType::DecimalDelta2, Float = SeriesType::Float, Time = SeriesType::Time,
          Int = SeriesType::Int, IntDelta = SeriesType::IntDelta, IntDelta2 = SeriesType::IntDelta2
        };
      };
    
      using SeriesRef = ZuUnion<
        ZmRef<Series<DecimalDecoder>>,
        ZmRef<Series<DeltaDecoder<DecimalDecoder>>>,
        ZmRef<Series<DeltaDecoder<DeltaDecoder<DecimalDecoder>>>>,
        ZmRef<Series<FloatDecoder>>,
        ZmRef<TimeSeries>,
        ZmRef<Series<IntDecoder>>,
        ZmRef<Series<DeltaDecoder<IntDecoder>>>,
        ZmRef<Series<DeltaDecoder<DeltaDecoder<IntDecoder>>>>>;
    
      struct Column {
        const ZfVField    *field = nullptr;
        unsigned        slot = 0;
        Codec::T        codec = Codec::Plain;
        bool        primary = false;
        SeriesRef        series;
        Offset        start = 0;
    
        unsigned valueType() const;
        Offset end() const;
      };
    
      using Columns = ZtArray<Column, ZtArrayHeapID<"Zdf.Columns">>;
    
      static Event describe(const ZfVSchema *, Columns &);
      static bool compatible(const Column &, const Column &);
    
      ~DataFrame();
    #ifdef ZmObject_DEBUG
      bool deref(const void *referrer = nullptr) const;
    #else
      bool deref() const;
    #endif
      void run(ZmFn<void()> fn) const;
      void invoke(ZmFn<void()> fn) const;
      bool invoked() const;
      bool opened() const;
      Event reopenError() const;
    # Zdf Parquet interoperability
    
    Select `--interop-modules zdf_pq` to build the Apache Parquet C++ peer alongside
    the cross-process test driver. The peer writes Zstandard V1 fixtures with
    per-row-group symbol dictionaries and reads the files that Zdf exports. The
    driver opens SQLite in separate processes and never links the canonical
    library.
    
    The suite verifies native frames with and without a currency constant, plus
    mixed symbols, late rows, duplicate times and exact duplicate rows. It also
    checks that a null timestamp or conflicting currency stops a file before
    the following valid row is submitted. The independent reader compares typed
    values, nulls and signed zero. The mixed fixture includes the entire signed
    64-bit trade-count range.
    
    Set `ZDF_PQ_AAPL` to the absolute path of the pinned file after checking its
    SHA-256 against the [fixture mapping](../../arc/zdf/006_parquet/mapping.md).
    With this fixture the peer compares all 846 exported rows, verifies timestamp
    and integer carriers, and checks that the five decimal columns use 16-byte
    DECIMAL(38,18).
    
    ```sh
    ./zconfig.sh --non-interactive --components df_pq --interop-modules zdf_pq
    cmake --build build/clang-release --target zdf_pq-interop-tests
    ZDF_PQ_AAPL=/path/to/AAPL.parquet ctest --test-dir build/clang-release \
      static constexpr SeriesType::T Type = SeriesType::Time;
    
      ZuTime epoch() const { return m_epoch; }
    
      // The common time origin is inclusive. Any difference between two accepted
      // offsets is also representable by the signed delta encoder.
      bool timeOffset(ZuTime time, int64_t &offset) const {
        if (ZuUnlikely(!*time || !*m_epoch)) return false;
        auto ns = (int128_t(time.sec()) - m_epoch.sec()) * NanoScale +
          time.nsec() - m_epoch.nsec();
        if (ZuUnlikely(ns < 0 || ns > ZuCmp<int64_t>::maximum())) return false;
        offset = int64_t(ns);
        return true;
      }
    
      static ZuDecimal decimalOffset(int64_t offset) {
        return ZuDecimal{ZuDecimal::Unscaled{int128_t(offset) * NanoScale}};
      }
    
      ZuTime time(ZuDecimal offset) const {
        if (ZuUnlikely(!validTimeOffset(offset))) return {};
        return time(int64_t(offset.value / NanoScale));
      }
    
      ZuTime time(int64_t offset) const {
        return ZuTime{offset / NanoScale, offset % NanoScale} + m_epoch;
      }
    
    private:
      ZuTime        m_epoch;
    };
    
    // Reader implementation
    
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
    ✓ • 0ms

## Activity

    Searched for 'validity bitmap'

## Activity

    $ ls zdf_pq/src; sed -n '480,660p' zdf_pq/src/ZdfPq.cc; sed -n '291,315p' zdf/src/ZdfRead.cc; sed -n '589,628p;894,971p' zdf/src/Zdf.cc; sed -n '35,100p' zdf/src/Zdf.hh; sed -n '1,65p' zdf/src/ZdfRead.cc; rg -n 'struct ZuDecimal|class ZuDecimal|Max|maximum|value;' zu/src/ZuDecimal.hh | head -22
    CMakeLists.txt
    ZdfPq.cc
    ZdfPq.hh
    ZdfPqLib.hh
    ZdfPqRead.cc
    ZdfPqWire.hh
    ZdfPqWrite.cc
    
    Event DataFrame::editingError() const
    {
      return readError("dataframe has an active read, append or positional insertion");
    }
    
    Event DataFrame::pinRead(ReadDoneFn &fn) const
    {
      ZmAssert(invoked());
      if (m_editEnd != MaxOffset) return editingError();
      ++m_reads;
      fn = [self = ZmRef{this}, done = ZuMv(fn)](ReadResult result) {
        self->unpinRead();
        done(ZuMv(result));
      };
      return {};
    }
    
    void DataFrame::unpinRead() const
    {
      if (!--m_reads && m_editPending) run(ZuMv(m_editPending));
    }
    
    FollowCtrl::FollowCtrl(
      DataFrame *frame, Offset first, ZuSpan<const SeriesIndex> selection,
          finish(fieldError(column.field->id, "invalid timestamp offset"));
          return;
        }
        value = TimeSeries::decimalOffset(nsec);
          } else if (f.field->type->code == TC::UInt128) {
        auto raw = f.field->get.get<TC::UInt128>(row, f.slot);
        if (raw == ZuCmp<uint128_t>::null()) value = ZuCmp<int128_t>::null();
        else if (raw <= uint128_t(ZuCmp<int128_t>::maximum())) value = int128_t(raw);
        else {
          finish(fieldError(column.field->id, "UInt128 exceeds the integer series range"));
          return;
        }
          } else {
        value = f.get(f, row);
        if (value.is<ZuDecimal>()) {
          auto decimal = value.p<ZuDecimal>();
          if (*decimal && !ZuDecimal::valid(decimal.value)) {
            finish(fieldError(column.field->id, "decimal out of range"));
            return;
          }
        }
          }
          m_values.push(ZuMv(value));
        }
        if (m_writer->m_stopRequested) {
          finish(ZeEXCEPT(Error, "Zdf", "writer closed during insertion validation"));
          return;
        }
        auto &df = frame();
        if (df.m_reads)
          df.m_editPending = [self = ZmRef{this}] { self->pump(); };
        else if (df.m_dispatch)
          df.run([self = ZmRef{this}] { self->pump(); });
        else
          pump();
      }
    
    private:
      DataFrame &frame() const { return *m_writer->m_binding->m_df; }
      static bool isNull(const ColumnValue &value) {
          return;
        }
        m_next = next;
        m_filled += filled;
        m_left -= filled;
        if (filled < n || !m_left || !n || next >= m_end) {
          auto fn = ZuMv(m_done);
          fn(ReadRange{m_filled, next});
          return;
        }
        m_pending = false;
        pump();
      }
    
      ZmRef<RowBinding>    m_binding;
      Offset        m_next;
      Offset        m_end;
      Offset        m_left;
      Offset        m_filled = 0;
      DecodeFn        m_row;
      ReadDoneFn        m_done;
      ReadBatch        m_batch;
      ReadColumns        m_columns;
      bool            m_pending = false;
      bool            m_pumping = false;
    };
    
    RowBinding::DecodeFn RowBinding::decode(RowFn row)
    {
      return [self = ZmRef{this}, row = ZuMv(row)](Offset offset, RowView values) {
        return self->deliver(offset, values, row);
      };
    }
    
    void RowBinding::read_(
      Offset first, Offset end, Offset count, DecodeFn row, ReadDoneFn done, bool pinned)
    {
      if (!!m_error || !m_writable) {
        done(!!m_error ? m_error : ZeEXCEPT(Error, "Zdf", "row layout is not writable"));
        return;
      }
      if (!pinned)
        if (auto error = m_df->pinRead(done)) { done(ZuMv(error)); return; }
      for (auto index : m_selection) {
        auto tail = m_df->columns()[index].end();
        if (tail < end) end = tail;
      }
      if (first == MaxOffset) first = end;
      ZmRef<ReadContext> context =
        new ReadContext{this, first, end, count, ZuMv(row), ZuMv(done)};
      context->pump();
    }
    
    void RowBinding::read(Offset first, Offset count, RowFn row, ReadDoneFn done)
    {
      read_(first, MaxOffset, count, decode(ZuMv(row)), ZuMv(done));
    }
    
    void RowBinding::scan(Offset first, Offset count, ScanFn row, ReadDoneFn done)
    {
      read_(first, MaxOffset, count, [
        self = ZmRef{this}, row = ZuMv(row)
      ](Offset offset, RowView values) {
        auto object = ZfLocal(self->m_schema);
        ZuTime time;
        if (auto error = self->populate(values, object.ptr(), time); !!error) return error;
        return row(offset, time, object.ptr());
      }, ZuMv(done));
    }
    
    void RowBinding::readOwned(Offset first, Offset count, OwnedFn row, ReadDoneFn done)
    {
      read_(first, MaxOffset, count, [
        self = ZmRef{this}, row = ZuMv(row)
      ](Offset offset, RowView values) {
        OwnedObject object{self->m_df, self->m_schema};
        ZuTime time;
        if (auto error = self->populate(values, object.ptr(), time); !!error) return error;
    class ZdfAPI DataFrame : public ZmHeap<DataFrame>, public ZmObject {
    friend inline ZuStringT<"Zdf.DataFrame"> ZmHeapID(DataFrame *);
    friend class Store;
    friend class RowBinding;
    friend class DFWriter;
    friend class FollowCtrl;
    template <typename> friend class Series;
    
    public:
      struct Codec {
        using T = SeriesType::T;
        enum {
          Plain = SeriesType::Decimal, Delta = SeriesType::DecimalDelta,
          Delta2 = SeriesType::DecimalDelta2, Float = SeriesType::Float, Time = SeriesType::Time,
          Int = SeriesType::Int, IntDelta = SeriesType::IntDelta, IntDelta2 = SeriesType::IntDelta2
        };
      };
    
      using SeriesRef = ZuUnion<
        ZmRef<Series<DecimalDecoder>>,
        ZmRef<Series<DeltaDecoder<DecimalDecoder>>>,
        ZmRef<Series<DeltaDecoder<DeltaDecoder<DecimalDecoder>>>>,
        ZmRef<Series<FloatDecoder>>,
        ZmRef<TimeSeries>,
        ZmRef<Series<IntDecoder>>,
        ZmRef<Series<DeltaDecoder<IntDecoder>>>,
        ZmRef<Series<DeltaDecoder<DeltaDecoder<IntDecoder>>>>>;
    
      struct Column {
        const ZfVField    *field = nullptr;
        unsigned        slot = 0;
        Codec::T        codec = Codec::Plain;
        bool        primary = false;
        SeriesRef        series;
        Offset        start = 0;
    
        unsigned valueType() const;
        Offset end() const;
      };
    
      using Columns = ZtArray<Column, ZtArrayHeapID<"Zdf.Columns">>;
    
      static Event describe(const ZfVSchema *, Columns &);
      static bool compatible(const Column &, const Column &);
    
      ~DataFrame();
    #ifdef ZmObject_DEBUG
      bool deref(const void *referrer = nullptr) const;
    #else
      bool deref() const;
    #endif
      void run(ZmFn<void()> fn) const;
      void invoke(ZmFn<void()> fn) const;
      bool invoked() const;
      bool opened() const;
      Event reopenError() const;
    
      const FrameString &key() const { return m_key; }
      const FrameKey &frameKey() const { return m_frameKey; }
      const ZfVTuple *constants() const { return m_constants; }
      const ZfVField *idField() const { return m_idField; }
      Shard shard() const { return m_shard; }
      ZuSemVer version() const { return m_version; }
      ZuTime epoch() const { return m_epoch; }
      ZfFactory *factory() { return &m_factory; }
      const ZfVSchema *schema() const { return &m_factory; }
    //  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
    //  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2
    
    // (c) Copyright 2024 Huw Rogers
    // This code is licensed by the MIT license (see LICENSE for details)
    
    #include <zof/ZdfStore.hh>
    
    namespace Zdf {
    
    using ReadSelection = ZtArray<ReadColumn, ZtArrayHeapID<"Zdf.ReadSelection">>;
    
    static Event readError(const char *message) {
      return ZeEXCEPT(Error, "Zdf", ([message](auto &s) { s << message; }));
    }
    
    static Offset seriesEnd(const DataFrame::Column &column) {
      return column.end();
    }
    
    static Offset retained(const DataFrame::Column &column) {
      auto head = column.series.cdispatch(
        [](auto, const auto &series) { return series->firstOffset(); });
      return head ? column.start + head : 0;
    }
    
    static bool checkRead(const DataFrame &frame, ZuSpan<const ReadColumn> selection) {
      if (!selection.length()) return false;
      const auto &columns = frame.columns();
      for (const auto &entry : selection) {
        auto index = entry.p<0>();
        const auto &buffer = entry.p<1>();
        if (index >= columns.length() || buffer.type() != columns[index].valueType())
          return false;
        if (!buffer.cdispatch([](auto, auto span) { return !span.length() || span.data(); }))
          return false;
      }
      return true;
    }
    
    static bool checkKey(const DataFrame &frame, SeriesIndex index, const ColumnValue &key) {
      const auto &columns = frame.columns();
      if (index >= columns.length()) return false;
      const auto &column = columns[index];
      return (((column.field->props | column.field->type->props) & ZfVFieldProp::Index()) != 0) &&
        key.type() == column.valueType() &&
        key.cdispatch([](auto, auto value) {
          if constexpr (ZuIsSame<decltype(value), ZuDecimal>{}) return ZuDecimal::valid(value.value);
          else return !ZuNull(value);
        });
    }
    
    static SeriesIndex timeIndex(const DataFrame &frame) {
      const auto &columns = frame.columns();
      for (unsigned i = 0; i < columns.length(); ++i)
        if (columns[i].primary) return i;
      return NoSeries;
    }
    
    static bool timeKey(
      const DataFrame::Column &column, ZuTime time, ColumnValue &key)
    {
      auto &series = *column.series.p<ZmRef<TimeSeries>>();
      int64_t ns = 0;
      if (time < series.epoch() || series.timeOffset(time, ns)) {
    28:template <typename Fmt> struct ZuDecimalFmt;    // internal
    29:class ZuDecimalVFmt;                // ''
    31:struct ZuDecimal {
    39:  static constexpr const int128_t maximum() { return -minimum(); }
    47:  int128_t    value; // @z{suppress: struct_field_order}
    52:    value = v.value;
    57:    value = v.value;
    81:      value = fromScaled(int128_t(v), ndp).value;
    87:    return raw >= minimum() && raw <= maximum();
    101:    if (!value || targetScale == 18) return value;
    110:    if (value > ZuCmp<int128_t>::maximum()/factor ||
    128:      if (magnitude > uint128_t(maximum())/factor) return null();
    136:    if (magnitude > uint128_t(maximum())) return null();
    370:    if (u > uint128_t(maximum())) return null(); // overflow
    391:    if (u > uint128_t(maximum())) return null(); // overflow
    501:      return l.value == r.value;
    503:      return l.value == ZuDecimal{r}.value;
    511:      return l.value < r.value;
    513:      return l.value < ZuDecimal{r}.value;
    528:  bool operator !() const { return !value; }
    607:template <typename Fmt> struct ZuDecimalFmt {
    615:      iv = -decimal.value;
    ✓ • 0ms

## Activity

    $ rg -n 'scan\(|save\(' zdf_pq/src/ZdfPqWrite.cc; sed -n '31,50p' zu/src/ZuDecimal.hh; rg -n 'Arrow|FlatBuffers' docs/dependencies.md; rg -n 'null|range' zdf/src/Zdf.cc | head -23; cat zdf/src/CMakeLists.txt | head -35
    330:    binding->scan(0, m_frame->count(), [
    582:void save(Zi::Path path, Zdf::Store &store, Zdf::FrameKey key, SaveFn done)
    struct ZuDecimal {
      using ldouble = long double;
    
      template <unsigned N> using Pow10 = ZuDecimalFn::Pow10<N>;
    
      // null() is the sentinel value equivalent to NaN
    
      static constexpr const int128_t minimum() { return reset() + 1; }
      static constexpr const int128_t maximum() { return -minimum(); }
      static constexpr const int128_t reset()   { return -int128_t(Pow10<38U>{}); }
      static constexpr const int128_t null()    { return int128_t(1)<<127; }
      static constexpr const uint64_t scale()   { return Pow10<18U>{}; } // 10^18
      static constexpr const ldouble scale_fp() { // 10^18 as long double
        return 1000000000000000000.0L;
      }
    
      int128_t    value; // @z{suppress: struct_field_order}
    
      constexpr ZuDecimal() noexcept : value{null()} { }
      constexpr ZuDecimal(const ZuDecimal &v) noexcept : value{v.value} { }
    290:| [FlatBuffers](https://github.com/google/flatbuffers) and `flatc` | `flatbuffers >= 24`; explicit Zfb/Zdb/Ztc interoperability and comparison targets only |
    292:| [Apache Parquet C++](https://arrow.apache.org/install/) | The independent peer selected with `--interop-modules zdf_pq`. On Windows use the UCRT64 Arrow SDK from [MSYS2](https://packages.msys2.org/packages/mingw-w64-ucrt-x86_64-arrow). |
    25:    if (series) series->frameOwner(nullptr);
    235:      return ZuNull(value) ? ZuCmp<int128_t>::null() : int128_t(value);
    247:    T integer = ZuCmp<T>::null();
    486:    if (raw == ZuCmp<uint128_t>::null()) {
    487:      m_checkedValues[j] = ZuCmp<int128_t>::null();
    491:    s << "UInt128 exceeds the integer series range at offset " << offset;
    514:      if (!appendTime(i, time, notify ? &value : nullptr)) {
    595:    if (raw == ZuCmp<uint128_t>::null()) value = ZuCmp<int128_t>::null();
    598:      finish(fieldError(column.field->id, "UInt128 exceeds the integer series range"));
    606:        finish(fieldError(column.field->id, "decimal out of range"));
    802:    fn(ZeEXCEPT(Error, "Zdf", "dataframe insertion rank out of range"));
    824:      return fieldError(field.field->id, "integer value outside the projected field range");
    z_add_library(Zdf
      EXPORTS Zdf_EXPORTS
      SOURCES Zdf.cc ZdfLib.cc ZdfRead.cc ZdfSeries.cc ZdfStore.cc
      HEADERS ZdfLib.hh ZdfTypes.hh ZdfCompress.hh ZdfScale.hh ZdfSchema.hh ZdfBlk.hh ZdfStore.hh
        Zdf.hh ZdfRead.hh ZdfSeries.hh ZdfStats.hh ZdfStatsTree.hh)
    target_compile_options(Zdf PUBLIC -fwrapv)
    install(FILES LICENSE.GPL-3.0 LICENSE.GCC-exception-3.1 NOTICE.txt
      DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/libzof-df"
      COMPONENT runtime-df)
    ✓ • 0ms

## Activity

    Searched the web

## Assistant

`DataFrame::read()` already aligns selected columns and fills nulls for late-starting series. I also found a concurrency issue that matters for Arrow streams. Zdf protects each read separately, so an insertion between batches can shift row offsets. I’ll include how to handle that without holding up writers while a consumer is idle.

## Activity

    $ sed -n '582,640p' zdf/src/ZdfRead.cc; sed -n '748,816p' zdf/src/Zdf.cc; sed -n '570,606p' zdf/src/ZdfSeries.hh; sed -n '219,265p' zdf/src/Zdf.cc; rg -n "generation|m_edit|revision" zdf/src/Zdf{.hh,.cc,Read.cc}; head -25 zfb/src/EGM.md
          load(first, count < ReadBatch::Size ? count : ReadBatch::Size);
          continue;
        }
        m_buffers.release();
        if (m_caughtUp) break;
        caughtUp();
      }
      m_pumping = false;
    }
    
    void DataFrame::drain(Dispatch *dispatch) {
      if (dispatch->prev) drain(dispatch->prev);
      while (auto reader = dispatch->next) {
        ZmRef<FollowCtrl> hold{reader};
        dispatch->next = reader->m_nextReader;
        reader->onRow(dispatch->offset, dispatch->row);
      }
    }
    
    void DataFrame::notify(Offset offset, ZuSpan<const ColumnValue> row) {
      Dispatch dispatch{m_dispatch, m_readers, offset, row};
      m_dispatch = &dispatch;
      drain(&dispatch);
      m_dispatch = dispatch.prev;
    }
    
    void DataFrame::inserted(Offset rank) {
      for (auto reader = m_readers; reader; reader = reader->m_nextReader) {
        reader->m_buffered = 0;
        if (reader->m_next > rank && !reader->m_impossible) {
          reader->m_next = rank;
          reader->m_matched = false;
        }
        if (!reader->m_caughtUp) reader->m_replayEnd = reader->end();
        if (reader->m_index != NoSeries && !reader->m_matched) reader->m_searchEnd = MaxOffset;
      }
    }
    
    void DataFrame::resumeReaders() {
      if (!m_readers) return;
      run([self = ZmRef{this}] {
        Dispatch dispatch{self->m_dispatch, self->m_readers, 0, {}};
        self->m_dispatch = &dispatch;
        while (auto reader = dispatch.next) {
          ZmRef<FollowCtrl> hold{reader};
          dispatch.next = reader->m_nextReader;
          reader->notify();
        }
        self->m_dispatch = dispatch.prev;
      });
    }
    
    ZmRef<FollowCtrl> DataFrame::follow(
      Offset first, ZuSpan<const SeriesIndex> selection,
      RowFn row, CaughtUpFn caughtUp, ErrorFn error)
    {
      ZmAssert(invoked());
      ZmRef<FollowCtrl> ctrl =
        new FollowCtrl{this, first, selection, ZuMv(row), ZuMv(caughtUp), ZuMv(error)};
      void finish(LookupResult result) {
        m_phase = Done;
        auto &df = frame();
        bool inserted = !result.type();
        if (inserted && m_starts)
          for (unsigned i = 0; i < m_starts.length(); ++i)
        df.editColumns()[i].start = m_starts[i];
        df.m_editMutating = false;
        df.m_editEnd = MaxOffset;
        if (inserted) {
          df.inserted(m_rank);
          for (auto &column : df.columns())
        column.series.cdispatch([](auto, const auto &series) { series->editNotify(); });
        }
        df.resumeReaders();
        m_writer->m_inserting = false;
        auto fn = ZuMv(m_fn);
        fn(ZuMv(result));
        if (m_writer->m_stopRequested) {
          m_writer->m_stopRequested = false;
          m_writer->stop(ZuMv(m_writer->m_stopFn));
        }
      }
    
      ZmRef<DFWriter>    m_writer;
      Offset        m_rank;
      InsertFn        m_fn;
      Values        m_values;
      Starts        m_starts;
      Adjacent        m_neighbors;
      unsigned        m_column = 0;
      unsigned        m_changed = 0;
      unsigned        m_phase = Validate;
      bool            m_pending = false;
      bool            m_pumping = false;
    };
    
    void DFWriter::insertAt(Offset rank, const ZfVSchema *schema, const void *row, InsertFn fn)
    {
      ZmRef<DFWriter> self{this};
      auto &df = *m_binding->m_df;
      ZmAssert(df.invoked());
      if (!df.opened()) { fn(df.reopenError()); return; }
      if (m_stopped || m_inserting || m_stopRequested || m_failed || m_pending ||
          schema != m_binding->m_schema || !row) {
        fn(ZeEXCEPT(Error, "Zdf", "invalid dataframe writer or row schema"));
        return;
      }
      if (df.m_appending || df.m_editEnd != MaxOffset) {
        fn(df.editingError());
        return;
      }
      auto end = df.count();
      if (rank > end || end >= MaxOffset - 1) {
        fn(ZeEXCEPT(Error, "Zdf", "dataframe insertion rank out of range"));
        return;
      }
      m_inserting = true;
      df.m_editEnd = end;
      ZmRef<Insert> insert = new Insert{this, rank, ZuMv(fn)};
      insert->start(row);
    }
    
    Event RowBinding::populate(RowView row, void *object, ZuTime &external) const
    {
      for (unsigned i = 0; i < m_fields.length(); ++i) {
        const auto &field = m_fields[i];
        const auto &column = m_df->columns()[m_selection[i]];
        auto value = row.value(i);
        unsigned size = m_lastBlkBytes;
        if (auto data = m_lastBlkData.ptr(); data && data->state() != ZdbRowState::Aborted)
          size = blockEnd(blk, data) - data->data().buf.data();
        return (n - 1) * BlkSize + size;
      }
    
      // The writable destination remains borrowed until completion.
      void read(
        Offset first, ZuSpan<Value> dest, ReadDoneFn doneFn,
        ZmRef<Reader> *cursor = nullptr) const
      {
        ZmAssert(invoked());
        if (m_editEnd != MaxOffset || frameEditing()) {
          doneFn(error("series edit in progress", first));
          return;
        }
        if (!opened()) { doneFn(reopenError()); return; }
        const auto end = count();
        if (first == MaxOffset) first = end;
        if (!dest.length() || first >= end) {
          doneFn(ReadRange{0, first});
          return;
        }
        ZmRef<Reader> reader;
        if (cursor) {
          if (*cursor && !(*cursor)->stopped() && (*cursor)->offset() == first)
        reader = *cursor;
          else {
        if (*cursor) (*cursor)->stop();
        *cursor = reader = new RdrNode{this, first};
          }
        } else {
          reader = new RdrNode{this, first};
        }
        reader->read(dest, end, ZuMv(doneFn), cursor);
      }
    
          Code == TC::Decimal ||
          Code == TC::Int8 || Code == TC::UInt8 ||
          Code == TC::Int16 || Code == TC::UInt16 ||
          Code == TC::Int32 || Code == TC::UInt32 ||
          Code == TC::Int64 || Code == TC::UInt64 ||
          Code == TC::Int128 || Code == TC::UInt128) {
    #define ZdfFieldGetter(code, type, fn) \
        if constexpr (Code == TC::code) entry.readable = bool(entry.field->get.get_.fn);
        ZfVField_Codes(ZdfFieldGetter)
    #undef ZdfFieldGetter
        if constexpr (Code != TC::Time && Code != TC::UInt128)
          entry.get = [](const Field &f, const void *o) -> ColumnValue {
        auto value = f.field->get.get<Code>(o, f.slot);
        if constexpr (Code == TC::Decimal || Code == TC::Float)
          return value;
        else
          return ZuNull(value) ? ZuCmp<int128_t>::null() : int128_t(value);
          };
        entry.set = [](const Field &f, void *o, ColumnValue v, ZuTime time) {
          if constexpr (Code == TC::Time) {
        f.field->set.set<Code>(o, f.slot, time);
          } else if constexpr (Code == TC::Float) {
        f.field->set.set<Code>(o, f.slot, v.p<double>());
          } else if constexpr (Code == TC::Decimal) {
        f.field->set.set<Code>(o, f.slot, v.p<ZuDecimal>());
          } else {
        const auto value = v.p<int128_t>();
        using T = decltype(f.field->get.get<Code>(o, f.slot));
        T integer = ZuCmp<T>::null();
        if (!ZuNull(value)) {
          if constexpr (Code == TC::UInt128) {
            if (value < 0) return false;
          } else if (value < int128_t(ZuCmp<T>::minimum()) ||
                     value > int128_t(ZuCmp<T>::maximum())) {
            return false;
          }
          integer = T(value);
        }
        f.field->set.set<Code>(o, f.slot, integer);
          }
          return true;
        };
      }
    }
    
    RowBinding::RowBinding(
      DataFrame *df, ZfVSchema *schema, bool project, SeriesIndex time, bool externalTime
    zdf/src/ZdfRead.cc:98:  if (m_editEnd != MaxOffset) { fn(0, editingError()); return; }
    zdf/src/ZdfRead.cc:117:  if (m_editEnd != MaxOffset) { fn(0, editingError()); return; }
    zdf/src/ZdfRead.cc:278:  if (m_editEnd != MaxOffset) { fn(editingError()); return; }
    zdf/src/ZdfRead.cc:300:  if (m_editEnd != MaxOffset) return editingError();
    zdf/src/ZdfRead.cc:311:  if (!--m_reads && m_editPending) run(ZuMv(m_editPending));
    zdf/src/ZdfRead.cc:437:  if (m_frame->m_editEnd != MaxOffset) return m_frame->m_editEnd;
    zdf/src/ZdfRead.cc:547:  while (!m_stopped && !m_paused && !m_pending && m_frame->m_editEnd == MaxOffset) {
    zdf/src/Zdf.hh:102:  Offset count() const { return m_editEnd == MaxOffset ? m_columns[0].end() : m_editEnd; }
    zdf/src/Zdf.hh:178:  uint64_t        m_generation;
    zdf/src/Zdf.hh:193:  mutable ZmFn<void()>    m_editPending;
    zdf/src/Zdf.hh:194:  Offset        m_editEnd = MaxOffset;
    zdf/src/Zdf.hh:196:  bool            m_editMutating = false;
    zdf/src/Zdf.hh:353:    !df.opened() || df.m_appending || df.m_editEnd != MaxOffset ||
    zdf/src/Zdf.cc:17:  m_store{store}, m_generation{store->m_generation}, m_shard{shard},
    zdf/src/Zdf.cc:31:  return !m_failed && m_generation == m_store->m_generation;
    zdf/src/Zdf.cc:43:    column.series.cdispatch([](auto, const auto &series) { series->m_generation = 0; });
    zdf/src/Zdf.cc:325:  if (m_df->m_editEnd != MaxOffset) return false;
    zdf/src/Zdf.cc:471:  if (df->m_appending || df->m_editEnd != MaxOffset) return false;
    zdf/src/Zdf.cc:619:      df.m_editPending = [self = ZmRef{this}] { self->pump(); };
    zdf/src/Zdf.cc:644:    frame().m_editMutating = true;
    zdf/src/Zdf.cc:755:    df.m_editMutating = false;
    zdf/src/Zdf.cc:756:    df.m_editEnd = MaxOffset;
    zdf/src/Zdf.cc:796:  if (df.m_appending || df.m_editEnd != MaxOffset) {
    zdf/src/Zdf.cc:806:  df.m_editEnd = end;
    # Zfb FlatBuffers codec and compiler
    
    ## Overview
    
    Native metadata-driven FlatBuffers serialization, borrowed views, explicit verification, canonical BFBS reflection and schema export, plus a compiler for a restricted FlatBuffers schema subset.
    
    ## Interface
    
    - [Zfb.hh](./Zfb.hh): `ZfbConfig` selects facets; `AsTable`, `AsStruct`, `AsMap`, `AsEnum`, and `AsUnion` describe representations through ADL and `ZfStruct` fields. `View`, `VectorValue`, `ArrayValue`, `UnionView`, and `MapView` expose borrowed wire access.
    - `Verifier` and `verify` validate input explicitly. `Arena`, `Builder`, `ArrayStorage`, `IOStorage`, and `IOBuilder` construct output in caller or pooled storage. `save` supports builders and streams; `load`/handlers materialize, allocate, place, update or load native objects. [Zfb.hh](./Zfb.hh)
    - [ZfbReflect.hh](./ZfbReflect.hh): `Reflect::verifySchema` validates BFBS structure and semantics; reflection helpers inspect trusted metadata and verify/write payloads. `saveSchema` emits canonical BFBS; `saveFBS` emits textual schema. `Service` and `RPCCall` are schema descriptions, not executable RPC services.
    - [zflatc.cc](./zflatc.cc), `Options`: `zflatc INPUT.fbs [-o STEM] [-I DIR] [--ref BASE] [--export MACRO] [--alt] [-h]`; include paths repeat, default stem removes `.fbs`, and `--alt` changes `.hh/.cc` to `.hpp/.cpp`. The compiler emits one native header/source pair for the requested file, referencing included schemas rather than publishing them recursively.
    - [CMakeLists.txt](./CMakeLists.txt) builds `Zfb` and installs its three public headers and `zflatc`.
    
    ## Invariants
    
    - `TableView`/typed views and `load` trust input; verify ingress explicitly and retain backing for borrowed pointers/spans. Ordinary offsets are 32-bit, vtable entries 16-bit, and wire size is bounded by `INT32_MAX`. `Verifier` enforces traversal budgets; missing fields are structurally valid unless schema requiredness rejects them. [Zfb.hh](./Zfb.hh)
    - `AsTable::IDs` requires wholly explicit or implicit contiguous IDs, with unions consuming two slots. Inline structs have fixed active fields and cannot be empty. Field/facet projection preserves complete-schema slots; selected nested values retain their required representation. [Zfb.hh](./Zfb.hh), `FieldWire` and `ObjectHandler`.
    - `Arena` retains the first error. Children precede containing tables, reserved-region callbacks cannot grow storage, and finished spans borrow builder storage. Required offsets and union tag/payload presence must agree. Map binary lookup requires sorted input; map materialization accepts unsorted entries with later duplicates replacing earlier values. [Zfb.hh](./Zfb.hh), `Builder`, `fieldUnion`, and `MapView::find`.
    - `Reflect::SchemaView` borrows BFBS; `verifySchema` checks canonical ordering/references/layout, rejects unsupported forms such as offset64 and union vectors, and requires any root to identify a listed table. Payload verification assumes trusted schema. `SchemaOut::Graph` rejects conflicting names/shapes. [ZfbReflect.hh](./ZfbReflect.hh), [ZfbReflect.cc](./ZfbReflect.cc)
    - Compiler `Schema::resolve` validates its supported declaration/attribute subset, contiguous enum/field IDs, union alternatives, key/default rules and inline layout. Include/inline dependency cycles fail; root types must be tables. `Publish::stage` requires existing output directories. [zflatc.cc](./zflatc.cc)
    
    ## Side Effects
    
    - Storage growth allocates/copies and invalidates prior addresses. Serialization mutates buffers/scratch; materialization invokes constructors/setters and may allocate native objects. Map loading can release owned raw pointees. `IOBuilder::buf` transfers buffer ownership and may compact payload; stream save flushes output, while destination failures remain stream state. [Zfb.hh](./Zfb.hh)
    ✓ • 0ms

## Assistant

I would add **`zdf_arrow` as a native Arrow format adapter**, alongside `zdf_pq`, implemented entirely using Z.

The interesting opportunity is that Z already has almost all the infrastructure needed, including its own FlatBuffers implementation.

## 1. Architecture

```text
                     Zdf
              DataFrame / Series
                       │
              bounded column reads
                       │
                   ZdfArrow
              schema + conversion
                       │
                 Arrow batches
                  /         \
                 /           \
       Arrow C Data          Arrow IPC
       Arrow C Stream        Stream / File
             │                    │
       in-process              Zi + Zfb
       interoperability
```

Apache Arrow defines three particularly useful interfaces.

| Interface | Purpose | Z implementation |
|---|---|---|
| [Columnar format](https://arrow.apache.org/docs/format/Columnar.html) | In-memory representation | `ZuSpan`, `ZtArray`, `ZmHeap`, `ZmRef` |
| [C Data Interface](https://arrow.apache.org/docs/format/CDataInterface.html) | Zero-copy interchange between libraries | Native ABI structures and release callbacks |
| [C Stream Interface](https://arrow.apache.org/docs/format/CStreamInterface.html) | Streaming batches between libraries | Adapter over asynchronous Zdf reads |
| [IPC format](https://arrow.apache.org/docs/format/Columnar.html#serialization-and-interprocess-communication-ipc) | Files and network streams | `Zfb`, `ZiFile`, `ZiIOBuf` |

The C Data Interface is explicitly designed to permit Arrow interoperability without any compile-time or runtime dependency on Apache Arrow.

## 2. Zdf already has the right extraction API

The most important existing interface is [`DataFrame::read()`](../../../zdf_db/src/ZdfDBTable.hh#L135).

```cpp
void read(
  Offset first,
  ZuSpan<const ReadColumn>,
  ReadDoneFn) const;
```

Its [column buffer representation](../../../zdf_db/src/ZdfDBRead.hh#L33) is already suitable for bulk extraction.

```cpp
using ColumnBuffer = ZuUnion<
  ZuSpan<ZuDecimal>,
  ZuSpan<double>,
  ZuSpan<int128_t>>;

using ReadColumn = ZuTuple<SeriesIndex, ColumnBuffer>;
```

And [`readRange()`](../../../zdf_db/src/ZdfDBRead.cc#L168) already handles:

- Alignment of independently compressed series.
- Common retained row ranges.
- Null prefixes for columns introduced later.
- Asynchronous completion across selected columns.

Consequently, an Arrow exporter can materialize columns directly, avoiding intermediate `ZfVTuple` objects and row-by-row transposition.

The same applies to standalone [`Series::read()`](../../../zdf_db/src/ZdfDBColumn.hh#L577).

**The zero-copy boundary begins after decompression.** Zdf's compressed representation necessarily requires decoding, but the resulting buffers can be handed directly to Arrow consumers.

## 3. Type mapping

I would derive the Arrow schema from the persisted `ZfVSchema`.

| Zdf field | Arrow type | Conversion |
|---|---|---|
| `Int8` … `Int64` | Corresponding signed integer | Checked narrowing from `int128_t` |
| `UInt8` … `UInt64` | Corresponding unsigned integer | Checked narrowing |
| `Int128` | `Decimal256(39,0)` | Sign extension |
| `UInt128` | `Decimal256(39,0)` | Checked conversion |
| `ZuDecimal` | `Decimal128(38,18)` | Preserve mantissa |
| `double` | `Float64` | Direct |
| `Time` | `Timestamp(ns, UTC)` | Restore epoch, convert to Unix nanoseconds |
| Intrinsic null | Validity bitmap | Generate during conversion |

### Decimal

This is an exceptionally good fit.

[ZuDecimal](../../../zu/src/ZuDecimal.hh#L31) is already a signed 128-bit mantissa with 18 implied decimal places.

```text
ZuDecimal             mantissa × 10⁻¹⁸
Arrow Decimal128      mantissa × 10⁻¹⁸
Parquet DECIMAL       mantissa × 10⁻¹⁸
```

On Z's little-endian targets, the decoded mantissa buffer can potentially serve directly as the Arrow values buffer, subject to layout and alignment assertions.

### Integers

Arrow has no standard 128-bit integer type. `Decimal128(38,0)` cannot represent every signed 128-bit integer.

I would use `Decimal256(39,0)` for lossless interchange of Zdf's supported 128-bit integer range, retaining the original field type in Arrow field metadata. [Arrow decimal types](https://arrow.apache.org/docs/cpp/api/datatype.html#_CPPv4N5arrow14Decimal256TypeE)

### Nulls

Arrow uses an LSB-first validity bitmap with one bit per value. Zdf uses intrinsic sentinels.

The exporter generates the bitmap and null count while processing each column. All-valid columns can omit the bitmap altogether.

An importer must explicitly handle valid Arrow values that collide with Z's null sentinels, including valid floating-point NaNs. Silent loss would be undesirable.

## 4. Native Arrow ownership

I would introduce a small reusable Arrow representation using Z's existing ownership conventions.

Conceptually:

```cpp
namespace ZdfArrow {

class Schema;
class Array;
class RecordBatch;
class StreamReader;
class StreamWriter;
class FileReader;
class FileWriter;

}
```

Each record batch owns its column buffers and validity bitmaps through intrusive reference counting.

```text
ZmRef<RecordBatch>
    ├── Schema
    ├── Array[0]
    │     ├── validity
    │     └── values
    ├── Array[1]
    │     ├── validity
    │     └── values
    └── ...
```

The Arrow C interface exposes three standard ABI structures.

```cpp
struct ArrowSchema;
struct ArrowArray;
struct ArrowArrayStream;
```

Their `private_data` and `release` callbacks provide the connection to Z's ownership model.

An external consumer receives ordinary Arrow buffers. Releasing the array drops the corresponding Z references. Batches remain valid independently of the originating dataframe reader.

No Arrow C++ library, STL ownership machinery or external allocator is required.

## 5. Arrow IPC using Zfb

This is where Z has a particularly useful advantage.

**Arrow IPC metadata is encoded using FlatBuffers.** Z already implements FlatBuffers natively in [`zfb`](../../../zfb/README.md), including schema compilation, construction, verification and borrowed views.

The relevant Apache Arrow schemas are:

- [`Schema.fbs`](https://github.com/apache/arrow/blob/main/format/Schema.fbs)
- [`Message.fbs`](https://github.com/apache/arrow/blob/main/format/Message.fbs)
- [`File.fbs`](https://github.com/apache/arrow/blob/main/format/File.fbs)

I would implement their wire mappings using `ZfStruct` and `Zfb`, checking the schema subset against `zflatc`.

An IPC stream then becomes:

```text
Schema message
    FlatBuffers metadata

RecordBatch message
    FlatBuffers metadata
    Column 0 validity
    Column 0 values
    Column 1 validity
    Column 1 values
    ...

RecordBatch message
    ...

End of stream
```

Only the metadata requires FlatBuffers serialization. The bulk column data consists of the same Arrow buffers already produced by the adapter, with the required padding.

An IPC file adds the `ARROW1` magic and a footer indexing the batches for random access.

I would initially support uncompressed IPC, which requires no additional compression library.

## 6. Asynchronous API

I would make Z's asynchronous interface primary.

An illustrative API might look like this:

```cpp
ZdfArrow::read(
  df, first, count, selection,
  [](ZmRef<ZdfArrow::RecordBatch> batch) {
    // Consume or retain the batch.
  },
  [](ZeException error) {
    ZiLogEvent(ZuMv(error));
  });
```

With corresponding operations:

| Operation | Purpose |
|---|---|
| `read()` | Materialize a bounded projection |
| `scan()` | Deliver successive historical batches |
| `follow()` | Deliver historical and live batches |
| `write()` | Import an Arrow batch |
| `load()` | Import an IPC file |
| `save()` | Export an IPC file |

Two details deserve particular care.

**Backpressure.** Arrow's C Stream interface uses blocking pull iteration. Its bridge should wait on the consuming thread, with bounded outstanding batches. The Zdf shard must remain asynchronous.

**Concurrent insertion.** Zdf currently [pins individual finite reads](../../../zdf_db/src/ZdfDBRead.cc#L297), while [positional insertion](../../../zdf_db/src/ZdfDBTable.cc#L618) can shift subsequent offsets. A multi-batch scan needs explicit consistency semantics. I would add an edit generation counter and detect intervening positional edits, avoiding an indefinite read pin while an external consumer is idle.

Live following also needs documented replay semantics because [Zdf rewinds followers after late insertion](../../../zdf_db/src/ZdfDBRead.cc#L608).

## 7. Module organization

I would separate the general Arrow implementation from the Zdf binding.

```text
zdf_arrow/
  src/
    ZdfArrow.hh
    ZdfArrowSchema.hh
    ZdfArrowArray.hh
    ZdfArrowBatch.hh
    ZdfArrowC.hh
    ZdfArrowIPC.hh
    ZdfArrowIPC.cc
    ZdfArrowFile.hh
    ZdfArrowFile.cc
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
         Zdf      ZdfArrow
          │        /   \
         Zdb     Zfb    Zi
```

This also makes Arrow available to other Z applications independently of Zdf.

## 8. Relationship to Parquet and cuDF

This complements the existing [Parquet adapter](../../../zdf_pq/README.md) and the previous [cuDF analysis](../../../arc/zdf/009_cudf/analysis.md).

```text
                         Zdf
                      /       \
                 ZdfPq       ZdfArrow
                   │             │
                Parquet       ZdfArrow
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

I would use Apache Arrow C++ or PyArrow solely as an optional independent interoperability test peer, following the existing [`zdf_pq/interop`](../../../zdf_pq/interop/README.md) precedent. Production builds would acquire no new external dependencies.

**My recommendation is to start with `ZdfArrow`'s in-memory representation and C Data Interface.** That delivers useful interoperability immediately, establishes the ownership and conversion contracts, and provides virtually all the data-plane infrastructure needed for subsequent IPC support.

The production implementation can remain entirely within Z, with no changes to Zdf's compressed storage format.
