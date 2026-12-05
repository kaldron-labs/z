import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { fixture, repository, rules } from './fixture.mjs';

test('measures authored bytes and follows the return binding past shadowing', t => {
  const f = fixture(t);
  f.write('za/src/ZaBorrow.cc', [
    'int abcdefghijklmnopqrstuvwxyzab;', 'int abcdefghijklmnopqrstuvwxyzabc;',
    'template <typename T> struct ZuSpan { T *p; };',
    'auto bad() { int data[3]; return ZuSpan<int>{data}; }',
    'auto good(int (&data)[3]) { return ZuSpan<int>{data}; }',
    'int &badRef(int &data) { { int data; return *&data; } }',
    'int &goodRef(int &data) { int &alias = data; return alias; }',
    'int *uncertain(int *caller) { int local; auto p = &local; p = caller; return p; }'
  ].join('\n'));
  const result = f.check();
  assert.equal(result.status, 1, result.stderr);
  assert.deepEqual(result.findings.map(finding => [finding.rule, finding.location.line]),
    [['identifier_length', 2], ['returned_local_borrow', 4], ['returned_local_borrow', 6]]);
  assert.ok(result.findings.every(finding => !finding.edit));
});

test('distinguishes deduced array references from local arrays', t => {
  const f = fixture(t);
  f.write('za/src/ZaArrayBorrow.cc', [
    'template <typename T> auto head(T &data) { return &data[0]; }',
    'unsigned char *callerOwned(unsigned char (&data)[6]) { return head(data); }',
    'template <typename T> auto first(T &&data) { return &data[0][0]; }',
    'int *callerOwned2D(int (&data)[2][3]) { return first(static_cast<int (&&)[2][3]>(data)); }',
    'template <int N> int *localArray() { int data[N]; return &data[0]; }',
    'int *instantiateLocal() { return localArray<3>(); }'
  ].join('\n'));
  const report = f.check();
  assert.equal(report.status, 1, report.stderr);
  assert.deepEqual(report.findings.map(finding => [finding.rule, finding.location.line]),
    [['returned_local_borrow', 5]]);
});

test('generated declaration uses the authored invocation and Global evidence', t => {
  const f = fixture(t);
  f.write('.ctags.d/z.ctags', readFileSync(join(repository, '.ctags.d/z.ctags')));
  f.write('gtags.conf', readFileSync(join(repository, 'gtags.conf')));
  const invocation = 'ZuStruct(Abcdefghijklmnopqrstuvwxyz, value)';
  f.write('za/src/ZaMacro.cc', [
    '#define ZuStruct(Name, Field) struct ZuFields_##Name {}; struct Generated_##Name {};',
    invocation,
    '#if 0', 'namespace {}', 'auto unused = [=] {};', '#endif',
    '#define Untagged(Name) struct Unindexed_##Name {};',
    'Untagged(Abcdefghijklmnopqrstuvwxyz)'
  ].join('\n'));
  const result = f.check();
  assert.deepEqual(result.findings.map(finding => [finding.rule, finding.location.line]), [
    ['identifier_length', 2], ['identifier_length', 2], ['anonymous_namespace', 4],
    ['default_lambda_capture', 5], ['identifier_length', 8]
  ]);
  assert.ok(result.findings.some(finding => /ZuFields_.*indexed by GNU Global/.test(finding.evidence)),
    JSON.stringify(result.findings));
  assert.ok(result.findings.some(finding => /Unindexed_/.test(finding.evidence)));
});

test('resolved constexpr span follows external aliases and deduction', t => {
  const f = fixture(t);
  const alias = 'zb/src/ZbAlias.hh';
  f.write(alias, [
    '#ifndef ZbAlias_HH', '#define ZbAlias_HH',
    'template <typename T> struct ZuSpan { T *p; };',
    'using ZuBSpan = ZuSpan<unsigned char>;',
    'using ZuCSpan = ZuSpan<char>;',
    'using Alias = ZuBSpan;', '#endif'
  ].join('\n'));
  const source = 'za/src/ZaUse.cc';
  f.write(source, [
    '#include <zof/ZbAlias.hh>',
    'constexpr Alias a{};', 'constexpr auto b = a;', 'constexpr ZuCSpan c{};',
    'constexpr ZuSpan<int> d{};', 'ZuBSpan ordinary{};'
  ].join('\n'));
  const args = [source];
  const result = f.check(args);
  assert.deepEqual(rules(result), Array(4).fill('constexpr_span'));
  assert.ok(result.findings[0].related.some(site => site.file === alias && site.line === 6),
    JSON.stringify(result.findings));
  f.write(alias, readFileSync(join(f.root, alias), 'utf8').replace('Alias = ZuBSpan', 'Alias = int'));
  assert.deepEqual(rules(f.check(args)), ['constexpr_span', 'constexpr_span']);
});

test('language, encapsulation, singleton and non-null heap rules use source contracts', t => {
  const f = fixture(t);
  f.write('za/src/ZaRules.hh', [
    '#ifndef ZaRules_HH', '#define ZaRules_HH',
    'template <typename T> struct ZmSingleton { static T *instance() { return nullptr; } };',
    'template <typename T> struct ZmHeap { static T *alloc(); };',
    'template <typename T> struct Open { static T *instance() { return ZmSingleton<T>::instance(); } };',
    'class Owned { public: static Owned *instance(); };',
    'inline auto misplaced() { return ZmSingleton<Owned>::instance(); }',
    '#endif'
  ].join('\n'));
  f.write('za/src/ZaRules.cc', [
    '#include "ZaRules.hh"',
    'Owned *Owned::instance() { return ZmSingleton<Owned>::instance(); }',
    'namespace {}', 'enum class Bad { Value };', 'enum { Good };',
    '#define UINT64_C(n) n ## ULL', 'auto n = UINT64_C(1);',
    'int packetAcked;', 'int packetAckd;', 'int nackCount;',
    'auto lambda() { int x{}; return [=] { return x; }; }',
    'class Derived;',
    'class Base { friend class Derived; friend int f(Base &); int m_value;',
    '  struct Nested { static int get(Base &b) { return b.m_value; } }; };',
    'class Derived : public Base { int access() { return m_value; } };',
    'int f(Base &b) { return b.m_value; }',
    'struct Hybrid { void method(); int late; private: int bad; };',
    'bool heap() { auto p = ZmHeap<int>::alloc(); if (!p) return false; return true; }'
  ].join('\n'));
  const result = f.check();
  assert.deepEqual(rules(result).sort(), [
    'ack_nak_spelling', 'ack_nak_spelling', 'anonymous_namespace', 'default_lambda_capture',
    'friend_member_access', 'integer_constant_macro', 'integer_constant_macro', 'mixed_member_access', 'named_or_scoped_enum',
    'nonnull_heap_check', 'private_member_prefix', 'singleton_lookup', 'struct_field_order'
  ].sort(), result.stderr);
});

test('singleton lookup distinguishes the owning specialization from a different one', t => {
  const f = fixture(t);
  f.write('za/src/ZaSingleton.cc', [
    'template <typename T> struct ZmSingleton { static T *instance() { return nullptr; } };',
    'namespace Types { struct Ring {}; }',
    'template <typename T> struct App {',
    '  static App *instance() { return ZmSingleton<App>::instance(); }',
    '  static auto misplaced() { return ZmSingleton<App<int>>::instance(); }',
    '};',
    'auto good() { return App<Types::Ring>::instance(); }',
    'auto bad() { return App<Types::Ring>::misplaced(); }'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.findings.map(({ rule, location }) => [rule, location.line]),
    [['singleton_lookup', 5]], report.stderr);
  assert.deepEqual(report.errors, [], report.stderr);
});

test('life cycle and performance evidence stops at uncertain calls and mutation', t => {
  const f = fixture(t);
  f.write('za/src/ZaPaths.cc', [
    'template <typename T> struct ZmRef { T *operator->(); void reset(); };',
    'template <typename T> struct ZmList {};',
    'struct Value { int get(); };',
    'void *operator new(decltype(sizeof(0)), void *p) noexcept { return p; }',
    'auto returned() { int local{}; return [&local] { return local; }; }',
    'int immediate() { int local{}; return [&local] { return local; }(); }',
    'auto fresh() { return new int; }',
    'void allocations(int n, void *space) {',
    '  for (int i = 0; i < n; ++i) { new int; fresh(); new (space) int; }',
    '}',
    'int use(ZmRef<Value> p) { p.reset(); return p->get(); }',
    'int good(ZmRef<Value> p, ZmRef<Value> q) { p.reset(); return q->get(); }',
    'int uncertain(bool condition, ZmRef<Value> p) { if (condition) p.reset(); return p->get(); }',
    'int repeat(int n) { int a = n + 1; int b = n + 1; return a + b; }',
    'int change(int n) { int a = n + 1; ++n; int b = n + 1; return a + b; }',
    'struct ValueIter { Value *val(); };',
    'int iter(ValueIter i) { while (auto p = i.val()) if (!p) return 0; return 1; }',
    'ZmList<ZmRef<Value>> list;'
  ].join('\n'));
  const result = f.check();
  assert.deepEqual(result.findings.map(finding => [finding.rule, finding.location.line]), [
    ['escaping_callback_borrow', 5],
    ['allocation_in_loop', 9], ['allocation_in_loop', 9],
    ['invalidated_handle_use', 11], ['repeated_pure_read', 14],
    ['redundant_iterator_check', 17], ['extra_container_node', 18]
  ], result.stderr);
});

test('extra list nodes are reported on owning objects and their aliases', t => {
  const f = fixture(t);
  f.write('za/src/ZaList.cc', [
    'template <typename T> struct ZmRef {};',
    'template <typename T> struct Item {};',
    'template <typename T, typename Options> struct ZmList { struct Iter {}; struct CIter {}; };',
    'using List = ZmList<ZmRef<Item<int>>, Item<long>>;',
    'List list;',
    'const List constList{};',
    'List::Iter iter;',
    'using CIter = List::CIter;',
    'CIter citer;',
    'List &borrow = list;',
    'List *pointer = &list;',
    'ZmList<ZmRef<int> *, Item<long>> refs;',
    'Item<List> wrapped;'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.findings.map(({ rule, location }) => [rule, location.line]), [
    ['extra_container_node', 5], ['extra_container_node', 6]
  ], report.stderr);
  assert.deepEqual(report.errors, [], report.stderr);
});

test('repeated reads require an expression that reads a variable', t => {
  const f = fixture(t);
  f.write('za/src/ZaRepeated.cc', [
    '#define FIRST 1',
    '#define SECOND 1',
    'int evaluate(int n) {',
    '  unsigned a = 0;',
    '  unsigned b = 0;',
    '  constexpr int first = FIRST;',
    '  constexpr int second = SECOND;',
    '  int c = 2 * (3 + 1);',
    '  int d = 2 * (3 + 1);',
    '  int before = 2 * (n + 1);',
    '  unsigned zero = 0;',
    '  int after = 2 * (n + 1);',
    '  ++n;',
    '  int changed = 2 * (n + 1);',
    '  return a + b + first + second + c + d + before + zero + after + changed;',
    '}'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.findings.map(({ rule, location, related }) => [
    rule, location.line, related.map(site => site.line)
  ]), [['repeated_pure_read', 12, [10]]], report.stderr);
});

test('shard findings cite dispatch and field contracts; timer gaps remain review evidence', t => {
  const f = fixture(t);
  f.write('za/src/ZaIo.cc', [
    'struct ZmScheduler { struct Timer {}; void add(Timer *); void del(Timer *);',
    '  template <typename F> void invoke(F f) { f(); }',
    '};',
    'struct ZiMultiplex {',
    '  void invoke(void (*)(), unsigned);',
    '  template <typename F> void invoke(F, unsigned);',
    '  template <typename F> void txInvoke(F f) { invoke(f, m_txThread); }',
    'private: unsigned m_txThread;',
    '};',
    'struct Conn {',
    '  int rxCount; // Rx-only',
    '  int txCount; // Tx-only',
    '  ZmScheduler::Timer timer;',
    '  void dispatch(ZiMultiplex &mx) {',
    '    mx.txInvoke([this] { ++rxCount; ++txCount; });',
    '  }',
    '  void start(ZmScheduler &s) { s.add(&timer); }',
    '  void stop(ZmScheduler &s) { s.del(&timer); s.invoke([] {}); }',
    '};'
  ].join('\n'));
  const result = f.check();
  assert.deepEqual(rules(result), ['cross_shard_access', 'timer_teardown'], result.stderr);
  assert.equal(result.findings[0].related.length, 3);
  assert.equal(result.findings[1].status, 'needs_review');
  assert.match(result.findings[1].evidence, /release sites: 0/);
});

test('receive-context invalidation follows the same field and cites its callee', t => {
  const f = fixture(t);
  f.write('za/src/ZaRx.cc', [
    'using Null = decltype(nullptr);',
    'struct Value { int size; };',
    'template <typename T> struct ZmRef { T *operator->(); void operator=(Null); };',
    'struct ZiRxContext { ZmRef<Value> buf; void complete() { buf = nullptr; } };',
    'int bad(ZiRxContext &ctx) { ctx.complete(); return ctx.buf->size; }',
    'int good(ZiRxContext &ctx, ZiRxContext &other) { ctx.complete(); return other.buf->size; }',
    'int unclear(bool flag, ZiRxContext &ctx) { if (flag) ctx.complete(); return ctx.buf->size; }'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(rules(report), ['invalidated_handle_use'], report.stderr);
  assert.deepEqual(report.findings[0].related.map(site => site.line), [5, 4]);
});

test('a selected header uses forward dependencies and leaves consumers outside the scope', t => {
  const f = fixture(t);
  const header = 'za/src/ZaOwner.hh';
  f.write(header, [
    '#ifndef ZaOwner_HH', '#define ZaOwner_HH',
    'class ZaOwner { friend int reach(ZaOwner &); int m_value; };', '#endif'
  ].join('\n'));
  f.write('za/src/ZaOwner.cc', '#include <zof/ZaOwner.hh>\n#error consumer must not be compiled\n');
  const consumer = 'zb/src/ZbFriend.cc';
  f.write(consumer, [
    '#include <zof/ZaOwner.hh>', 'int reach(ZaOwner &owner) { return owner.m_value; }'
  ].join('\n'));
  const headerOnly = f.check([header, '-j8']);
  assert.equal(headerOnly.status, 0, headerOnly.stderr);
  assert.deepEqual(headerOnly.coverage.ast, { hits: 0, misses: 1 });
  assert.deepEqual(headerOnly.coverage.dependencies, []);
  assert.ok(!headerOnly.coverage.consulted.includes(consumer));

  const report = f.check([consumer]);
  assert.deepEqual(rules(report), ['friend_member_access'], report.stderr);
  assert.equal(report.findings[0].location.file, consumer);
  assert.equal(report.findings[0].related[0].file, header);
  assert.deepEqual(report.coverage.dependencies, [header]);

  f.write(header, [
    '#ifndef ZaOwner_HH', '#define ZaOwner_HH',
    'class ZaOwner { friend int reach(ZaOwner &); int m_value; int unprefixed; };', '#endif'
  ].join('\n'));
  const dependency = f.check([consumer]);
  assert.equal(dependency.status, 1, dependency.stderr);
  assert.ok(dependency.findings.some(finding =>
    finding.rule === 'private_member_prefix' && finding.location.file === header));
});

test('stored callbacks can outlive an automatic borrow, while opaque calls need review', t => {
  const f = fixture(t);
  f.write('za/src/ZaCallback.cc', [
    'struct Callback { template <typename F> Callback(const F &) {} }; void unknown(Callback);',
    'void stored() { int local{}; static auto fn = [&local] { return local; }; }',
    'auto ptr() { int local{}; int *p = &local; return [p] { return *p; }; }',
    'void unresolved() { int local{}; unknown([&local] { return local; }); }',
    'void safe() { static int local{}; static auto fn = [] { return local; }; }'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.findings.map(({ rule, status, location }) => [rule, status, location.line]), [
    ['escaping_callback_borrow', 'proven', 2],
    ['escaping_callback_borrow', 'proven', 3],
    ['escaping_callback_borrow', 'needs_review', 4]
  ], report.stderr);
});

test('callback lifetime follows resolved calls and dependent forwarding without dropping mixed candidates', t => {
  const f = fixture(t);
  f.write('za/src/ZaDispatch.cc', [
    'namespace Call {',
    'template <typename F> auto cmp(int i, F &&fn) { return fn(i); }',
    'template <typename F> auto cmp(int, int, F &&);',
    'template <typename F> F &&fwd(F &fn) { return static_cast<F &&>(fn); }',
    'template <int N> struct Cases;',
    'template <> struct Cases<0> {',
    '  template <typename F> static auto run(F &&fn) { return fwd<F>(fn)(0); }', '};',
    'template <> struct Cases<1> {',
    '  template <typename F> static auto run(F &&fn) { return cmp(1, fwd<F>(fn)); }', '};',
    'template <int N, typename F> auto dispatch(F &&fn) { return Cases<N>::run(fwd<F>(fn)); }',
    'template <typename F> void retain(F fn) { static auto saved = fn; }',
    'template <typename F> auto mixed(int i, F &&fn) { return fn(i); }',
    'template <typename F> void mixed(long, F &&fn) { retain(fwd<F>(fn)); }',
    'template <typename F> auto returned(F fn) { return fn; }',
    '}',
    'int resolved(int v) { return Call::dispatch<0>([&v](int) { return v; }); }',
    'template <typename T> auto compare(T i, int v) {',
    '  return Call::cmp(i, [i, &v](int) { return i + v; });', '}',
    'template <int N> auto dispatch(int v) { return Call::dispatch<N>([&v](int i) { return v + i; }); }',
    'template <typename T> void mixed(T i, int v) { Call::mixed(i, [&v](int) { return v; }); }',
    'void retained(int v) { Call::retain([&v] { return v; }); }',
    'void returned(int v) { Call::returned([&v] { return v; }); }',
    'template <typename F> void recur(int i, F fn) { if (i) recur(i - 1, fn); else fn(i); }',
    'template <typename T> void recursive(T i, int v) {',
    '  recur(i, [&v](int) { return v; });', '}',
    'template <typename F> void recurOpaque(int, F &&);',
    'template <typename F> void recurMixed(int i, F fn) {',
    '  if (i) recurMixed(i - 1, fn); else recurOpaque(i, fn);', '}',
    'template <typename T> void recursiveOpaque(T i, int v) {',
    '  recurMixed(i, [&v] { return v; });', '}'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.findings.map(({ rule, status, location }) => [rule, status, location.line]), [
    ['escaping_callback_borrow', 'needs_review', 23],
    ['escaping_callback_borrow', 'proven', 24],
    ['escaping_callback_borrow', 'needs_review', 25],
    ['escaping_callback_borrow', 'needs_review', 35]
  ], report.stderr || JSON.stringify(report.findings));
});

test('dependent calls to local members check how the method uses the callback', t => {
  const f = fixture(t);
  f.write('za/src/ZaMember.cc', [
    'template <typename T> struct Base {',
    '  template <int N, typename F> void invoke(long, F fn) { static auto saved = fn; }',
    '};',
    'template <typename T> struct Tree : Base<T> {',
    '  template <int N, typename F> auto find(T value, F fn) { return fn(value); }',
    '  template <int N, typename F> void find(T, F, int);',
    '  template <int N, typename F> void store(F fn) { static auto saved = fn; }',
    '  using Base<T>::invoke;',
    '  template <int N, typename F> void invoke(int, F fn) { fn(); }',
    '  template <int N> auto immediate(T value, int local) {',
    '    return find<N>(value, [&local](auto item) { return local + item; });',
    '  }',
    '  template <int N> void retained(int local) {',
    '    store<N>([&local] { return local; });',
    '  }',
    '  template <int N> void inherited(T value, int local) {',
    '    invoke<N>(value, [&local] { return local; });',
    '  }',
    '};'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.findings.map(({ rule, status, location }) => [rule, status, location.line]), [
    ['escaping_callback_borrow', 'proven', 14],
    ['escaping_callback_borrow', 'needs_review', 17]
  ], report.stderr || JSON.stringify(report.findings));
  assert.deepEqual(report.errors, [], report.stderr);
});

test('not-retained tags apply to a particular callback parameter', t => {
  const f = fixture(t);
  f.write('za/src/ZaContract.cc', [
    'void opaque(const void *);',
    'template <typename F, typename G>',
    'void accept(F &&first /* Used during the call @z{nr} only. */, G &&second);',
    'template <typename F, typename G>',
    'void accept(F &&a, G &&b) { opaque(&a); opaque(&b); }',
    'template <typename F> void line(F &&cb // Used during the call @z{nr}',
    ') { opaque(&cb); }',
    'template <typename F> void elsewhere(F &&cb) /* @z{nr} */ { opaque(&cb); }',
    'template <typename F> void retained(F cb /* @z{nr} */) { static auto save = cb; }',
    'template <typename F> void both(int, F &&cb /* @z{nr} */);',
    'template <typename F> void both(long, F &&cb);',
    'void concrete(int &n) {',
    '  accept([&n] { return n; }, [&n] { return n; });',
    '  line([&n] { return n; });',
    '  elsewhere([&n] { return n; });',
    '}',
    'void detectsRetention(int n) { retained([&n] { return n; }); }',
    'template <typename T> void dependent(T key, int n) {',
    '  both(key, [&n] { return n; });',
    '}'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, status, location }) => [rule, status, location.line]), [
    ['escaping_callback_borrow', 'needs_review', 13],
    ['escaping_callback_borrow', 'needs_review', 15],
    ['escaping_callback_borrow', 'proven', 17],
    ['escaping_callback_borrow', 'needs_review', 19]
  ], report.stderr || JSON.stringify(report.findings));
  assert.equal(report.findings[0].location.column, 30);
});

test('indexed nr identifies only the completion arguments and permits queued signals', t => {
  const f = fixture(t);
  f.write('za/src/ZaCompletion.cc', [
    'template <typename F> F &&fwd(F &&v) { return static_cast<F &&>(v); }',
    'template <typename F> void multi(F &fn /* @z{nr(0, 2, 3)} */, int n) {',
    '  fn([&n] {}, [&n] {}, [&n] {}, [&n] {});',
    '}',
    'template <typename F> void plain(F &fn /* @z{nr} */, int n) { fn([&n] {}); }',
    'template <typename F> void malformed(F &fn /* @z{nr(0,)} */, int n) { fn([&n] {}); }',
    'template <typename F> void unrelated(F &fn /* @z{nr(0)} */, F &other, int n) {',
    '  other([&n] {});',
    '  fn.other([&n] {});',
    '}',
    'template <typename F> void declared(F &fn /* @z{nr(1)} */, int);',
    'template <typename F> void declared(F &fn, int n) { fwd<F &>(fn)(n, [&n] {}); }',
    'template <typename...> struct Block;',
    'template <> struct Block<> {',
    '  template <typename F> void operator()(F &&fn /* @z{nr(0)} */) const;',
    '};',
    'template <typename T> void client(T &queue) {',
    '  auto run = [&queue](auto wake) { queue.post(wake); };',
    '  Block<>{}(run);',
    '}',
    'template <typename T> void borrowed(T &queue) {',
    '  Block<>{}([&queue](auto wake) { queue.post(wake); });',
    '}',
    'template <typename F> void malformed2(F &fn /* @z{nr(-1)} */, int n) { fn([&n] {}); }',
    'template <typename F> void two(F &fn /* @z{nr(1); nr(2)} */, int n) {',
    '  fn(n, [&n] {}, [&n] {});',
    '}',
    'void post(void (*)());',
    'struct Queue { template <typename W> void operator()(W wake) const {',
    '  static auto pending = wake; post([] { pending(); });',
    '} };',
    'void signal(Queue &fn /* @z{nr(0)} */, int n) {',
    '  fn([&n] {});',
    '  fn.operator()([&n] {});',
    '}',
    'void unchecked(Queue &fn, int n) {',
    '  fn([&n] {});',
    '}',
    'template <typename F, typename... Args> void packed(F &fn /* @z{nr(1)} */, int n, Args... args) {',
    '  fn(args..., [&n] {});',
    '}',
    'template <typename T> void pointer(void (*fn)(T) /* @z{nr(0)} */, int n) {',
    '  (*fn)([&n] {});',
    '}'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, location }) => [rule, location.line, location.column]), [
    ['escaping_callback_borrow', 3, 15],
    ['escaping_callback_borrow', 5, 66],
    ['escaping_callback_borrow', 6, 74],
    ['escaping_callback_borrow', 8, 9],
    ['escaping_callback_borrow', 9, 12],
    ['escaping_callback_borrow', 24, 75],
    ['escaping_callback_borrow', 37, 6],
    ['escaping_callback_borrow', 40, 15]
  ], JSON.stringify(report.findings));
});

test('dependent calls on temporary receivers use contracts common to their overloads', t => {
  const f = fixture(t);
  f.write('za/src/ZaReceiver.cc', [
    'namespace Immediate { struct Run { template <typename F> void operator()(F fn /* @z{nr} */); }; }',
    'namespace Unknown { struct Run { template <typename F> void operator()(F fn); }; }',
    'struct Choose {',
    '  template <typename F> void operator()(int, F fn /* @z{nr} */);',
    '  template <typename F> void operator()(long, F fn);',
    '};',
    'struct Keep { template <typename F> void operator()(F fn) { static auto saved = fn; } };',
    'template <typename T> void run(T key, int n) {',
    '  Immediate::Run{}([&n](T) {});',
    '  Unknown::Run{}([&n](T) {});',
    '  Choose{}(key, [&n] {});',
    '  Keep{}([&n](T) {});',
    '}'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, status, location }) => [rule, status, location.line]), [
    ['escaping_callback_borrow', 'needs_review', 10],
    ['escaping_callback_borrow', 'needs_review', 11],
    ['escaping_callback_borrow', 'proven', 12]
  ], JSON.stringify(report.findings));
});
