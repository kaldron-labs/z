import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { fixture, repository, rules } from './fixture.mjs';

test('requires inline binding for a single pointer or ZmRef capture in ZmFn', t => {
  const f = fixture(t);
  const file = 'za/src/ZaCallback.cc';
  const source = [
    'template <typename T> struct ZmRef { T *operator->() const; };',
    'template <typename T = void()> struct ZmFn {',
    '  ZmFn() = default;',
    '  template <typename L> ZmFn(L &&) {}',
    '  template <typename O, typename L> ZmFn(O &&, L &&) {}',
    '  template <typename L> static ZmFn fn(L &&) { return {}; }',
    '  template <typename O, typename L> static ZmFn mvFn(O &&, L &&) { return {}; }',
    '  struct Lambda { template <typename L> static ZmFn fn(L &&) { return {}; } };',
    '};',
    'using Fn = ZmFn<>;',
    'struct Obj { void run(); void test(); };',
    'void submit(Fn);',
    'template <typename L> void generic(L &&) {}',
    'void Obj::test() { submit([this] { run(); }); }', // finding
    'void checks(ZmRef<Obj> obj, Obj *ptr, int n) {',
    '  Fn copy{[obj] { obj->run(); }};', // finding
    '  Fn move{[o = static_cast<ZmRef<Obj> &&>(obj)] { o->run(); }};', // finding
    '  auto factory = Fn::fn([ptr] { ptr->run(); });', // finding
    '  auto nested = Fn::Lambda::fn([ptr] { ptr->run(); });', // finding
    '  auto closure = [ptr](auto...) { ptr->run(); };',
    '  Fn named{closure};', // finding
    '  Fn bound{obj, [](Obj *o) { o->run(); }};',
    '  auto once = Fn::mvFn(obj, [](ZmRef<Obj> o) { o->run(); });',
    '  Fn empty{[] {}};',
    '  Fn scalar{[n] { (void)n; }};',
    '  Fn multi{[ptr, n] { if (n) ptr->run(); }};',
    '  Fn mut{[ptr]() mutable { ptr = nullptr; }};',
    '  Fn borrowed{[&ptr] { ptr->run(); }};',
    '  generic([ptr] { ptr->run(); });',
    '  Fn allowed{[ptr] { ptr->run(); }}; // @z{suppress: zmfn_single_capture}',
    '}',
  ];
  f.write(file, source.join('\n'));
  const report = f.check([file]);
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.filter(({ rule }) => rule === 'zmfn_single_capture')
    .map(({ location, status }) => [location.line, status]), [
    [14, 'proven'], [16, 'proven'], [17, 'proven'], [18, 'proven'], [19, 'proven'], [21, 'proven']
  ], report.stderr);
});

test('rejects static and temporary multiplexers while allowing workload owners', t => {
  const f = fixture(t);
  f.write('za/src/ZaOwner.cc', [
    'class ZiMultiplex { public: int allocator(); bool start(); };',
    'using Mx = ZiMultiplex;',
    'extern ZiMultiplex borrowed;',
    'ZiMultiplex global;',
    'struct Owner {',
    '  ZiMultiplex mx;',
    '  int reg() { return mx.allocator(); }',
    '};',
    'int setup(ZiMultiplex &mx) { return mx.allocator(); }',
    'int invalid() {',
    '  static Mx local;',
    '  return ZiMultiplex{}.allocator() + local.allocator();',
    '}',
    'int allocationOnly() {',
    '  Mx scratch;',
    '  return scratch.allocator();',
    '}',
    'bool workload() {',
    '  Mx active;',
    '  active.allocator();',
    '  return active.start();',
    '}',
    'static auto heapOwner = new Mx;',
    'struct IOBufAllocator;',
    'IOBufAllocator *registerAllocator(Mx *);',
    'IOBufAllocator *forwardedRegistration() {',
    '  Mx scratch;',
    '  return registerAllocator(&scratch);',
    '}',
    'static Owner wrapped;',
    'static auto wrappedHeap = new Owner;',
    'namespace Nested {',
    '  struct Holder { Mx transport; };',
    '  bool run() { Holder active; return active.transport.start(); }',
    '}',
    'using Wrapped = Nested::Holder;',
    'static Wrapped aliasOwner;',
    'extern Wrapped &borrowedOwner;',
    'namespace Other { struct Holder {}; static Holder allowed; }'
  ].join('\n'));
  const report = f.check(['za/src/ZaOwner.cc']);
  assert.equal(report.errors.length, 0, report.stderr);
  assert.deepEqual(report.findings.filter(finding => finding.rule === 'multiplexer_lifetime')
    .map(finding => [finding.status, finding.location.line]), [
    ['proven', 4], ['proven', 11], ['proven', 12], ['proven', 15],
    ['proven', 23], ['proven', 27], ['proven', 30], ['proven', 31], ['proven', 37]
  ]);
});

test('reports bypassable SFINAE defaults and predicate-only decltype probes', t => {
  const f = fixture(t);
  f.write('za/src/ZaConstraints.hh', [
    '#ifndef ZaConstraints_HH', '#define ZaConstraints_HH',
    'template <bool, typename R> struct ZuIfT_ {};',
    'template <typename R> struct ZuIfT_<true, R> { using T = R; };',
    'template <bool B, typename R = void> using ZuIfT = ZuIfT_<B, R>::T;',
    'template <typename T, typename R = void> using Match = ZuIfT<(sizeof(T) > 1), R>;',
    'template <typename T, typename R = void> using Relay = Match<T, R>;',
    'template <typename T, typename A = T, typename R = void>',
    'using ZuStatelessLambda = Relay<A, R>;',
    'template <typename T, typename U> struct ZuIsSame {',
    '  constexpr operator bool() const { return false; }',
    '};',
    'template <typename T> struct ZuIsSame<T, T> {',
    '  constexpr operator bool() const { return true; }',
    '};',
    '#endif'
  ].join('\n'));
  f.write('za/src/ZaConstraints.cc', [
    '#include "ZaConstraints.hh"',
    'template <typename T, typename = ZuIfT<(sizeof(T) > 1)>> void direct();',
    'template <typename T, typename> void direct() {}',
    'template <typename T, class = Relay<T>> void wrapped();',
    'template <typename T, typename = ZuStatelessLambda<T>> void factory();',
    'template <typename T, typename = Match<T, void>> void explicitVoid();',
    'template <typename T, typename = Match<T, long>> void selectedType();',
    'template <typename T, Match<T, int> = 0> void guarded();',
    'template <typename T, typename R = Match<T>> R selected();',
    'template <typename T, typename = void> struct Detect {};',
    'template <typename T> struct Detect<T, Match<T>> {};',
    'template <typename T, typename = decltype(T::test())> void detect();',
    'template <typename T, decltype(T::test(), int()) = 0> void probe();',
    'template <typename T, typename... U,',
    '  decltype((ZuIsSame<U, T>{} && ...), int()) = 0> void folded();',
    'template <bool B, decltype(ZuIfT<B, int>{}, int()) = 0> void redundant();',
    'template <bool B, decltype(B, int()) = 0> void couldCheckTruth();',
    '// @z{push; disable: sfinae_default sfinae_predicate}',
    'template <typename T, typename = Match<T>> void suppressed();',
    'template <bool B, decltype(B, int()) = 0> void alsoSuppressed();',
    '// @z{pop}',
    '#define DECLARE template <typename T, typename = Match<T>> void viaMacro();',
    'DECLARE',
    'template <typename T, decltype(ZuIfT<(sizeof(T) > 1), int>{}, int()) = 0>',
    'void sized();',
    'template <typename T,',
    '  decltype(ZuIfT<(sizeof(T) > 1), long>{}, Relay<T, int>{}, int()) = 0>',
    'void redundantComma();'
  ].join('\n'));
  const report = f.check(['za/src/ZaConstraints.cc']);
  assert.equal(report.errors.length, 0, report.stderr);
  assert.deepEqual(report.findings.map(finding =>
    [finding.rule, finding.status, finding.location.line]), [
    ['sfinae_default', 'proven', 2],
    ['sfinae_default', 'proven', 4],
    ['sfinae_default', 'proven', 5],
    ['sfinae_default', 'proven', 6],
    ['sfinae_predicate', 'needs_review', 15],
    ['sfinae_predicate', 'proven', 16],
    ['sfinae_predicate', 'needs_review', 17],
    ['sfinae_default', 'proven', 23],
    ['sfinae_predicate', 'proven', 24]
  ]);
  assert.ok(report.findings.every(finding => !finding.edit));
});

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

test('checks lambda returns with the call operator return type', t => {
  const f = fixture(t);
  const source = 'za/src/ZaLambdaReturn.cc';
  f.write(source, [
    'const int &good() {',
    '  static const int store = []() {',
    '    int value = 7;',
    '    return value;',
    '  }();',
    '  return store;',
    '}',
    'const int &goodGeneric() {',
    '  static const int store = [](auto input) {',
    '    int value = input;',
    '    return value;',
    '  }(7);',
    '  return store;',
    '}',
    'int bad() {',
    '  return []() -> const int & {',
    '    int value = 7;',
    '    return value;',
    '  }();',
    '}',
    'int badGeneric() {',
    '  return [](auto input) -> const int & {',
    '    int value = input;',
    '    return value;',
    '  }(7);',
    '}'
  ].join('\n'));
  const report = f.check([source]);
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, location }) => [rule, location.line]),
    [['returned_local_borrow', 18], ['returned_local_borrow', 24]]);
});

test('identifier length checks authored names and exempts pasted names', t => {
  const f = fixture(t);
  f.write('.ctags.d/z.ctags', readFileSync(join(repository, '.ctags.d/z.ctags')));
  f.write('gtags.conf', readFileSync(join(repository, 'gtags.conf')));
  f.write('za/src/ZaMacro.cc', [
    '#define ZuStruct(Name, Field) struct ZuFields_##Name {}; struct Generated_##Name {};',
    'ZuStruct(Abcdefghijklmnopqrstuvwxyz, value)',
    '#if 0', 'namespace {}', 'auto unused = [=] {};', '#endif',
    '#define Untagged(Name) struct Unindexed_##Name {};',
    'Untagged(Abcdefghijklmnopqrstuvwxyz)',
    '#define Declare(Name) struct Name {};',
    '#define Forward(Name) Declare(Forwarded_##Name)',
    'Forward(Abcdefghijklmnopqrstuvwxyz)',
    'Declare(Abcdefghijklmnopqrstuvwxyzabc)',
    '#define Fixed() struct FixedAbcdefghijklmnopqrstuvwxyz {};',
    'Fixed()'
  ].join('\n'));
  const result = f.check();
  assert.deepEqual(result.errors, [], result.stderr);
  assert.deepEqual(result.findings.map(({ rule, location }) =>
    [rule, location.line, location.column]), [
    ['anonymous_namespace', 4, 1],
    ['default_lambda_capture', 5, 15],
    ['identifier_length', 12, 9],
    ['identifier_length', 13, 24]
  ]);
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
    'constexpr ZuSpan<int> d{};', 'ZuBSpan ordinary{};',
    'struct Sink { void write(ZuSpan<int>) const; };',
    'constexpr auto write = &Sink::write;'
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

test('flags fixed underlying types on unnamed enums', t => {
  const f = fixture(t);
  const file = 'za/src/ZaEnum.cc';
  f.write(file, [
    'namespace State { using T = signed char; enum : T { Down, Up }; }',
    'enum: unsigned { Flag = 1 };',
    'enum { Plain };',
    'namespace Model { enum Item { First }; } // @z{suppress: named_or_scoped_enum}',
    'using Qualified = enum ::Model::Item;'
  ].join('\n'));
  const result = f.check([file]);
  assert.deepEqual(result.errors, [], result.stderr);
  assert.deepEqual(result.findings.map(({ rule, location }) => [rule, location.line]), [
    ['named_or_scoped_enum', 1], ['named_or_scoped_enum', 2]
  ], result.stderr);
});

test('preserves established double-underscore names and their suffixes when reporting length', t => {
  const f = fixture(t);
  const file = 'za/src/ZaSuffix.cc';
  const atLimit = 'a'.repeat(26) + '__';
  const overlong = 'b'.repeat(27) + '__';
  const source = [
    'static int read__() { return 1; }',
    'static int read_() { return read__(); }',
    'int read() { return read_(); }',
    `int ${atLimit};`,
    `int ${overlong};`,
    `#define ${overlong.toUpperCase()} 0`,
    '#if 0',
    `struct ${overlong} {};`,
    '#endif'
  ].join('\n');
  const path = f.write(file, source);
  const report = f.check([file, '--apply']);
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, location }) => [rule, location.line]), [
    ['identifier_length', 5], ['identifier_length', 6], ['identifier_length', 8]
  ], report.stderr);
  for (const { evidence } of report.findings)
    assert.match(evidence, /__.*29 bytes.*preserve the trailing underscores/);
  assert.equal(readFileSync(path, 'utf8'), source);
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

test('default argument allocations are reported at the call inside the loop', t => {
  const f = fixture(t);
  f.write('za/src/ZaDefaults.hh', [
    '#ifndef ZaDefaults_HH', '#define ZaDefaults_HH',
    'struct Defs { int value; };',
    'void load(Defs *defs = new Defs{});',
    'inline auto makeDefs() { return new Defs{}; }',
    'void create(Defs *defs = makeDefs());',
    '#endif'
  ].join('\n'));
  f.write('za/src/ZaDefaults.cc', [
    '#include "ZaDefaults.hh"',
    'void init() { load(); }',
    'void run(int n) {',
    '  for (int i = 0; i < n; ++i) {',
    '    load();',
    '    load(new Defs{});',
    '    load(nullptr);',
    '    load(); // @z{suppress: allocation_in_loop}',
    '    create();',
    '  }',
    '}'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, status, location, related }) => [
    rule, status, location.file, location.line,
    related.map(site => [site.file, site.line])
  ]), [
    ['allocation_in_loop', 'proven', 'za/src/ZaDefaults.cc', 5,
      [['za/src/ZaDefaults.cc', 4], ['za/src/ZaDefaults.hh', 4]]],
    ['allocation_in_loop', 'proven', 'za/src/ZaDefaults.cc', 6, [['za/src/ZaDefaults.cc', 4]]],
    ['allocation_in_loop', 'proven', 'za/src/ZaDefaults.cc', 9,
      [['za/src/ZaDefaults.cc', 4], ['za/src/ZaDefaults.hh', 6], ['za/src/ZaDefaults.hh', 5]]]
  ], report.stderr);
});

test('one-shot do statements preserve the surrounding loop context', t => {
  const f = fixture(t);
  f.write('za/src/ZaLoops.cc', [
    '#define CHECK(x) do { delete (x); } while (0)',
    'void once() { CHECK(new int); }',
    'void repeated(int n) {',
    '  for (int i = 0; i < n; ++i)',
    '    CHECK(new int);',
    '}',
    'void single() { do { delete new int; } while (false); }',
    'void loop(int n) {',
    '  do { delete new int; } while (n--);',
    '}'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, status, location, related }) =>
    [rule, status, location.line, related.map(site => site.line)]), [
    ['allocation_in_loop', 'proven', 5, [4]],
    ['allocation_in_loop', 'proven', 9, [9]]
  ], report.stderr);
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

test('lambdas inherit owner and derived access from their enclosing class', t => {
  const f = fixture(t);
  f.write('za/src/ZaLambda.cc', [
    'class Owner {',
    '  friend class Friend;',
    '  friend class Derived;',
    '  int m_value = 1;',
    '  struct Helper;',
    'public:',
    '  int read() const;',
    '  static int read(const Owner &owner);',
    '};',
    'int Owner::read() const {',
    '  return [this] { return [this](auto n) { return m_value + n; }(1); }();',
    '}',
    'int Owner::read(const Owner &owner) {',
    '  return [&owner] { return owner.m_value; }();',
    '}',
    'class Friend { public: int read(const Owner &owner); };',
    'int Friend::read(const Owner &owner) {',
    '  return [&owner] { return owner.m_value; }();',
    '}',
    'struct Owner::Helper {',
    '  int read(const Owner &owner) { return owner.m_value; }',
    '};',
    'class Derived : public Owner { public: int direct() const; int visit() const; };',
    'template <typename L> auto read(L &&l) { return l(); }',
    'int Derived::direct() const { return m_value; }',
    'int Derived::visit() const { return ::read([this] { return m_value; }); }'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(rules(report), ['friend_member_access'], report.stderr);
  assert.equal(report.findings[0].location.line, 18);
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

test('plain nr applies to the callable and a scoped disable covers its implementation', t => {
  const f = fixture(t);
  f.write('za/src/ZaBlock.hh', [
    '#ifndef ZaBlock_HH', '#define ZaBlock_HH',
    '// @z{push; disable: escaping_callback_borrow}',
    'template <typename F> void block(F &&fn /* @z{nr} */) {',
    '  int value = 0; fn([&value] { ++value; });',
    '}',
    '// @z{pop}',
    'template <typename F> void outside(F &&fn, int n) { fn([&n] {}); }',
    '#endif'
  ].join('\n'));
  f.write('za/src/ZaCaller.cc', [
    '#include "ZaBlock.hh"',
    'void opaque(const void *);',
    'template <typename F> void relay(F &&fn /* @z{nr} */) {',
    '  int value = 0; fn([&value] { ++value; });',
    '}',
    'template <typename F> void indexed(F &&fn /* @z{nr(0)} */) { opaque(&fn); }',
    'void caller(int n) {',
    '  block([&n](auto wake) { ++n; wake(); });',
    '  indexed([&n] { ++n; });',
    '}'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, location }) => [rule, location.file, location.line]), [
    ['escaping_callback_borrow', 'za/src/ZaBlock.hh', 8],
    ['escaping_callback_borrow', 'za/src/ZaCaller.cc', 4],
    ['escaping_callback_borrow', 'za/src/ZaCaller.cc', 9]
  ], JSON.stringify(report.findings));
});

test('recognizes one-shot ZmBlock completion and reports a later use of the borrow', t => {
  const f = fixture(t);
  f.write('zu/src/ZuLib.hh', [
    '#ifndef ZuLib_HH', '#define ZuLib_HH',
    'template <typename T> T &&ZuMv(T &value) { return static_cast<T &&>(value); }',
    '#endif'
  ].join('\n'));
  f.write('zm/src/ZmBlock.hh', [
    '#ifndef ZmBlock_HH', '#define ZmBlock_HH',
    'template <typename...> struct ZmBlock;',
    'struct Complete { void operator()(bool) const; };',
    'template <> struct ZmBlock<bool> {',
    '  template <typename F> bool operator()(F fn /* @z{nr} */) const {',
    '    fn(Complete{});',
    '    return true;',
    '  }',
    '};',
    'template <> struct ZmBlock<> {',
    '  template <typename F> void operator()(F fn /* @z{nr} */) const;',
    '};',
    '#endif'
  ].join('\n'));
  f.write('zi/src/ZiMultiplex.hh', [
    '#ifndef ZiMultiplex_HH', '#define ZiMultiplex_HH',
    'class ZiMultiplex {',
    '  unsigned m_txThread;',
    '  template <typename F> void schedule(F fn, unsigned) { fn(); }',
    'public:',
    '  template <typename F> void txRun(F fn) { schedule(fn, m_txThread); }',
    '};',
    '#endif'
  ].join('\n'));
  const file = 'za/src/ZaWait.cc';
  const source = [
    '#include <zof/ZuLib.hh>', '#include <zof/ZmBlock.hh>', '#include <zof/ZiMultiplex.hh>',
    'template <typename F> bool safe(ZiMultiplex &mx, F fn) {',
    '  return ZmBlock<bool>{}([&mx, &fn](auto done) {',
    '    mx.txRun([&fn, done = ZuMv(done)]() mutable { done(fn()); });',
    '  });',
    '}',
    'template <typename F> void safeVoid(ZiMultiplex &mx, F fn) {',
    '  ZmBlock<>{}([&mx, &fn](auto done) {',
    '    mx.txRun([&fn, done]() mutable { fn(); done(); });',
    '  });',
    '}',
    'template <typename F> void unsafe(ZiMultiplex &mx, F fn) {',
    '  ZmBlock<>{}([&mx, &fn](auto done) {',
    '    mx.txRun([&fn, done = ZuMv(done)]() mutable {',
    '      done();',
    '      fn();',
    '    });',
    '  });',
    '}',
    'template <typename F> void unresolved(ZiMultiplex &mx, F fn) {',
    '  ZmBlock<>{}([&mx, &fn](auto done) {',
    '    mx.txRun([&fn, done]() mutable { if (fn()) done(); });',
    '  });',
    '}',
    'bool instantiate(ZiMultiplex &mx) { return safe(mx, [] { return true; }); }'
  ];
  f.write(file, source.join('\n'));
  const report = f.check([file]);
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, status, location, related }) =>
    [rule, status, location.line, related.map(site => site.line)]), [
    ['escaping_callback_borrow', 'proven', 18, [17, 14]],
    ['escaping_callback_borrow', 'needs_review', 24, []]
  ], JSON.stringify(report.findings));
});

test('flags runtime ZuAddr without rejecting constant and unevaluated uses', t => {
  const f = fixture(t);
  f.write('zu/src/ZuLib.hh', [
    '#ifndef ZuLib_HH', '#define ZuLib_HH',
    'template <typename T> constexpr T *ZuAddr(T &value) { return &value; }',
    '#endif'
  ].join('\n'));
  const file = 'za/src/ZaAddress.cc';
  f.write(file, [
    '#include <zof/ZuLib.hh>',
    'int value;',
    'consteval auto immediate() { return ZuAddr(value); }',
    'constexpr auto maybeConstant() { return ZuAddr(value); }',
    'constexpr auto constant = ZuAddr(value);',
    'auto runtime() {',
    '  constexpr auto local = ZuAddr(value);',
    '  static constinit auto initial = ZuAddr(value);',
    '  using T = decltype(ZuAddr(value));',
    '  (void)sizeof(ZuAddr(value));',
    '  if consteval { return ZuAddr(value); }',
    '  return ZuAddr(value);',
    '}',
    'template <typename T> auto capture(T value) {',
    '  return [address = ZuAddr(value)] { return address != nullptr; };',
    '}',
    'struct Other { static int *ZuAddr(int &v) { return &v; } };',
    'auto other() { return Other::ZuAddr(value); }',
    'constexpr auto split() {',
    '  if !consteval { return ZuAddr(value); } else { return ZuAddr(value); }',
    '}'
  ].join('\n'));
  const report = f.check([file]);
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, status, location }) => [rule, status, location.line]), [
    ['runtime_zuaddr', 'proven', 12], ['runtime_zuaddr', 'proven', 15], ['runtime_zuaddr', 'proven', 20]
  ], JSON.stringify(report.findings));
});

test('callback contracts follow ZmFn construction to the receiving parameter', t => {
  const f = fixture(t);
  f.write('za/src/ZaDelegate.cc', [
    'template <typename> struct ZmFn { template <typename L> ZmFn(L &&) {} };',
    'using Fn = ZmFn<void()>;',
    'void visit(Fn /* @z{nr} */, Fn);',
    'void retain(Fn fn /* @z{nr} */) { static Fn saved = fn; }',
    'struct Other { template <typename L> Other(L &&) {} };',
    'void unknown(Other /* @z{nr} */);',
    'void run(int local) {',
    '  visit([&local] {}, [&local] {});',
    '  visit(Fn{[&local] {}}, [] {});',
    '  retain([&local] {});',
    '  unknown([&local] {});',
    '}'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, status, location }) => [rule, status, location.line]), [
    ['escaping_callback_borrow', 'needs_review', 8],
    ['escaping_callback_borrow', 'proven', 10],
    ['escaping_callback_borrow', 'needs_review', 11]
  ], JSON.stringify(report.findings));
  assert.equal(report.findings[0].location.column, 22);
});

test('an enclosing lambda is a boundary for callback argument searches', t => {
  const f = fixture(t);
  f.write('za/src/ZaNested.cc', [
    'template <typename F> void defer(F fn) { static F saved = fn; }',
    'void run(int n) {',
    '  defer([n] {',
    '    int local = n;',
    '    auto report = [&local](int err) { local = err; };',
    '    report(1);',
    '    defer([&local] { ++local; });',
    '  });',
    '}'
  ].join('\n'));
  const result = f.check();
  assert.deepEqual(result.errors, [], result.stderr);
  const sites = new Set(result.findings.map(({ rule, location }) => `${rule}:${location.line}`));
  assert.deepEqual([...sites], [
    'escaping_callback_borrow:7'
  ], result.stderr);
});

test('callback contracts on aliased template members must cover every candidate', t => {
  const f = fixture(t);
  f.write('za/src/ZaMember.cc', [
    'template <typename T> struct Table { template <typename F> void visit(F /* @z{nr} */); };',
    'template <typename T> struct Mixed { template <typename F> void visit(F /* @z{nr} */); };',
    'template <typename T> struct Mixed<T *> { template <typename F> void visit(F); };',
    'template <typename T> struct Owner {',
    '  using Good = Table<T>; using Maybe = Mixed<T>;',
    '  Good table; Maybe other; T arbitrary;',
    '  void use(int n) {',
    '    table.visit([&n] {});',
    '    other.visit([&n] {});',
    '    arbitrary.visit([&n] {});',
    '  }',
    '};'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.errors, [], report.stderr);
  assert.deepEqual(report.findings.map(({ rule, status, location }) => [rule, status, location.line]), [
    ['escaping_callback_borrow', 'needs_review', 9],
    ['escaping_callback_borrow', 'needs_review', 10]
  ], JSON.stringify(report.findings));
});

test('temporary receivers bound a borrow unless a method demonstrably stores it elsewhere', t => {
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
    ['escaping_callback_borrow', 'proven', 12]
  ], JSON.stringify(report.findings));
});

test('instance callback borrows use the lifetime of the receiving object', t => {
  const f = fixture(t);
  const source = [
    'template <typename> struct ZmFn { template <typename F> ZmFn(F &&) {} };',
    'using Fn = ZmFn<void()>;',
    'void opaque(const void *); void freeCall(Fn);',
    'struct Owner {',
    '  void hold(Fn task) const; virtual void visit(Fn /* @z{nr} */); static void global(Fn);',
    '  template <typename F> void set(F &&f) { opaque(&f); }',
    '  void operator()(Fn) const; Owner *self() { return this; }',
    '};',
    'Owner make();',
    'void use(Owner &external, Owner *unknown, int &arg) {',
    '  int early = 0; Owner object; int late = 0;',
    '  object.set([&early] {});',
    '  object.self()->hold([&early] {});',
    '  object.set([&arg] {});',
    '  object.hold([&early, &late] {}); // review',
    '  object.visit([&late] {});',
    '  { Owner nested; nested.hold([&late] {}); }',
    '  { int shorter; object.hold([&shorter] {}); } // review',
    '  Owner &alias = object; alias([&early] {});',
    '  alias([&late] {}); // review',
    '  Owner *const ptr = &object; ptr->hold([&early] {});',
    '  Owner *changed = &object; if (arg) changed = unknown;',
    '  changed->hold([&early] {}); // review',
    '  unknown->hold([&early] {}); // review',
    '  external.hold([&external] {});',
    '  external.hold([&arg] {}); // review',
    '  object.global([&early] {}); // review',
    '  freeCall([&early] {}); // review',
    '  make().hold([&late] {});',
    '  const Owner &extended = make(); int last;',
    '  extended.hold([&last] {}); // review',
    '  auto named = [&late] {}; object.set(named); // review',
    '  auto copy = named; object.set(copy); // review',
    '  Fn erased{[&early] {}}; object.hold(erased);',
    '  Fn erasedLate{[&late] {}}; object.hold(erasedLate); // review',
    '  Fn saved = [] {}; saved = Fn{[&late] {}}; object.hold(saved); // review',
    '  int *const p = &late; object.hold([p] {}); // review',
    '  object.hold([&early, p] {}); // review',
    '}',
    'Owner factory() { int x = 0; Owner o; o.hold([&x] {}); return o; } // review',
    'struct Pair {',
    '  int early; Owner object; int late;',
    '  void run() {',
    '    object.hold([&a = early] {});',
    '    object.hold([&b = late] {}); // review',
    '    object.hold([this] {});',
    '  }',
    '  void watch(Owner &external) { external.hold([this] {}); } // review',
    '};'
  ];
  f.write('za/src/ZaOwner.cc', source.join('\n'));
  const report = f.check();
  assert.deepEqual(report.errors, [], report.stderr);
  const borrows = report.findings.filter(({ rule }) => rule === 'escaping_callback_borrow');
  assert.deepEqual(borrows.map(({ rule, status, location }) => [rule, status, location.line]),
    source.flatMap((line, i) => line.endsWith('// review') ? [['escaping_callback_borrow', 'needs_review', i + 1]] : []),
    JSON.stringify(borrows));
  const at = text => borrows.find(f => source[f.location.line - 1].includes(text)).evidence;
  assert.match(at('object.hold([&early, &late]'), /late passed to hold argument 1 \(task\).*receiver object/);
  assert.match(at('unknown->hold'), /early passed to hold argument 1 \(task\).*pointee of unknown/);
  assert.match(at('freeCall([&early]'), /freeCall argument 1.*retention is unresolved/);
});

test('nested dispatch and direct local calls follow the executing shard', t => {
  const f = fixture(t);
  const source = [
    'struct ZiMultiplex {',
    '  template <typename F> void invoke(F f, unsigned) { f(); }',
    '  template <typename F> void txInvoke(F f) { invoke(f, m_txThread); }',
    '  template <typename F> void rxInvoke(F f) { invoke(f, m_rxThread); }',
    'private: unsigned m_txThread, m_rxThread;',
    '};',
    'struct Conn {',
    '  int rxCount; // Rx-only',
    '  void dispatch(ZiMultiplex &mx) {',
    '    mx.txInvoke([this, &mx] {',
    '      int n = 1; auto local = [&n] { ++n; }; local();',
    '      mx.rxInvoke([this] { ++rxCount; });',
    '      ++rxCount;', // direct Tx access
    '      auto wrong = [this] { ++rxCount; }; wrong();', // also on Tx
    '      auto handed = [this] { ++rxCount; }; mx.txInvoke(handed);',
    '      auto generic = [this](auto) { ++rxCount; }; generic(1);',
    '      mx.rxInvoke([copy = rxCount] { (void)copy; });', // capture constructed on Tx
    '    });',
    '  }',
    '};'
  ];
  f.write('za/src/ZaDispatch.cc', source.join('\n'));
  const report = f.check();
  assert.deepEqual(report.errors, []);
  assert.deepEqual(report.findings.map(f => [f.rule, f.location.line]),
    [13, 14, 15, 16, 17].map(line => ['cross_shard_access', line]), report.stderr);
});

test('file-local singleton accessor belongs with its owner definition', t => {
  const f = fixture(t);
  f.write('za/src/ZaOwner.hh', 'struct Other {};\n');
  f.write('za/src/ZaOwner.cc', [
    '#include "ZaOwner.hh"',
    'template <typename T> struct ZmSingleton { static T *instance(); };',
    'struct Owner {};',
    'static Owner *getOwner() { return ZmSingleton<Owner>::instance(); }',
    'static Other *getOther() { return ZmSingleton<Other>::instance(); }',
    'void dependent() { ZmSingleton<Owner>::instance(); }',
    'struct Duplicate {};',
    'static auto one() { return ZmSingleton<Duplicate>::instance(); }',
    'static auto two() { return ZmSingleton<Duplicate>::instance(); }'
  ].join('\n'));
  const report = f.check();
  assert.deepEqual(report.findings.filter(f => f.rule === 'singleton_lookup').map(f => f.location.line), [5, 6, 8, 9]);
  assert.deepEqual(report.errors, []);
});
