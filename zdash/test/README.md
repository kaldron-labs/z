# Dashboard module tests

Select `dash` in a Linux CMake configuration. Run
`make -C zdash Z_BUILD_DIR=/path/to/build test`, or build `zdash-unit-tests`
and run `ctest --test-dir /path/to/build -L '^zdash-unit$'`. The test runs
the real dashboard with the `zdash_test` module and evaluates its TAP with
`zprove`. The shell fixture requires `xvfb-run`, forces X11 on a disposable
display and never maps the dashboard onto the desktop. The synthetic window
is mapped on Xvfb and must paint after detail records populate its model;
`ZDASH_TEST_MAPPED` selects this check in the module. The small mirrored
ring exercises byte ownership, wrap-spanning records, bounded GTK updates,
EOS retention, agent disconnection/reconnection, publisher replacement and
window-close events. A source-attributed EOS leaves row references, selection
and expansion intact. A new connection generation with the same publisher
start time preserves them too; a changed start time retires the old subtree.
Completed Hub and Queue snapshots mark missing link, pool, and queue rows as
zombies. The title-bar brush sweeps those rows and preserves a live engine.
The canonical record checks cover nested database keys and placeholders,
heap arena identity, structured field formatting, flags, date/time values,
GTK path round trips and notification affinity.

The mapped browser check opens Threads and Heaps together, sorts Threads
by CPU in both directions, and verifies that the selected TID and its
10.01% reading survive the reorder. It drives disclosure with header clicks
and Left/Right events. It scrolls a 2,048-row heap list independently of the
outer pane, checks that the expanded arena table moves with its parent and
verifies fixed column headings and parent-marker indentation. It opens and
closes a heap from the same point in the scrolled list. Reversing the sort
moves an expanded heap and its arena table out of view together, leaves the
scroll offset intact and allows collapse at the new position. Expanded
24-row arena and hash-index tables expose every row through their parent
lists' scrollbars. The fixture also folds the heap list from its pinned
category header and uses Tab to reach the next category.
Live GTK style changes
exercise dark, light and equal foreground/background luminance.

A repeated heap arena contributes once to the complete total. A missing
arena in an incomplete capture leaves the aggregate unavailable. A secondary
index resize changes a logical hash's resize total and leaves its primary
entry count intact. Database checks compare footprint with growth, compare
cumulative with recent cache misses and restore the selected table after
folding and reopening the database.

Queue and link frames captured two seconds apart arrive in the same fixture
phase, followed by a duplicate link frame. Two 50.00% queues differ in drain
and recent full events. The fixture follows the busy queue to its link,
compares lifetime with recent link traffic and follows the link to its
multiplexer. It checks an unbounded queue and an unresolved owner. Sweeping
the selected Red zombie clears the details pane.

Both publishers are expanded before retirement. The fixture checks that a
rejected detail group and its late reply leave unrelated telemetry flowing.
The final burst spans multiple refresh quanta. GTK must service events while
telemetry is queued and close the mapped window with records still pending.

The module exports `ZdashModule`; `zdash` loads it with `ZiModule` only when
`ZDASH_TEST` names a module, resolves the factory, and invokes the
returned `ZDash::Module` interface. Test state, synthetic telemetry and
assertions live in the module. The host interface documents Rx/GTK ownership;
the module remains loaded through process teardown, like Zdb store backends.

For an authenticated live hub, run the same module with the normal
`--config`, `--wss`, `--device-id` and `--ca` options, setting
`ZDASH_TEST_TOKEN` to a pre-issued client token. Use an isolated Xvfb display.
The module then checks receipt/rendering and closes via the GTK event loop.
`ZDASH_TEST_TIMEOUT` sets a 1–3600 second deadline (default 15).
Without a WSS URL the module runs the synthetic phases. No test CLI flags
or synthetic telemetry are compiled into `zdash.cc`.

ASan/LSan remain enabled when supplied by the current build configuration.
The fixture suppresses only Fontconfig's process-lifetime cache; other leaks
and sanitizer errors remain fatal.
`fontconfig.valgrind` provides the corresponding narrow Memcheck suppression
for Fontconfig's XML pattern cache, without suppressing Z allocations or
invalid memory accesses.

The Zfb migration's final Clang debug Memcheck run passed the mapped dashboard
fixture, including 33 partial drains, 37 GTK events and queued-data teardown.
The XML pattern cache suppressions include its separately reported indirect
value/binding allocations. With those suppressions, Memcheck reported zero
errors and zero definitely or indirectly lost bytes.

The report retains 44,324 possibly lost bytes in 44 blocks: Rust/glycin
allocations, Mesa ralloc/GLSL contexts, and three glibc dynamic TLS allocations.
All 33 loss records were reviewed by allocation stack; none originates in a
Z allocator. These are not suppressed or counted as proven leak-free.
The allocation-stack record attributes 40,228 bytes to Rust/glycin, 2,608 to
Mesa, and 1,488 to glibc TLS.
The run used `libtool exec valgrind --leak-check=full
--show-leak-kinds=definite,indirect,possible
--errors-for-leak-kinds=definite,indirect --error-exitcode=97`, with
`fontconfig.valgrind`, through the existing `ZdashTest.sh` fixture.
