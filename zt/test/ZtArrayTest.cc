//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string>
#include <sstream>
#include <iostream>
#include <vector>
#include <cassert>

#include <zof/ZuLib.hh>

#include <zof/ZuTestUtil.hh>
#include <zof/ZuBox.hh>
#include <zof/ZuArray.hh>
#include <zof/ZuJoin.hh>

#include <zof/ZmList.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtBuiltin.hh>
#include <zof/ZtScratch.hh>
#include <zof/ZtString.hh>
#include <zof/ZtHexDump.hh>
#include <zof/ZtCase.hh>

// @z{disable: allocation_in_loop array_heap_id}

#ifdef _MSC_VER
#pragma warning(disable:4355)
#endif

using namespace ZuTestUtil;

ZuDerive(SecretScratch, (ZtBArray<ZtArraySharded<true,
  ZtArraySecret<true, ZtArrayHeapID<"ZtArrayTest.Secret">>>>));

template <typename T>
void out(T &&v) {
  if (verbose)
    std::cerr << ZuFwd<T>(v) << '\n';
}

void foo(const ZtString<> &s, ZtString<> t)
{
  if (verbose) {
    std::cerr << s << '\n';
    std::cerr << t << '\n';
  }
}

void bar(bool b, ZtString<> &s)
{
  ZtString<> baz;
  if (b)
    baz = s;
  else
    baz = "bah";
  if (verbose)
    std::cerr << baz << '\n';
}

template <auto &ZuTest_scope>
void testStringEquiv()
{
  ZtString<> s1, s2, s3, s4;

  s1 = (char *)0;
  s2 = "hello";
  s3 = "world";
  s4 = s3;

  if (verbose) {
    std::cerr << (s2 + s1) << '\n';
    std::cerr << (s3 + s1) << '\n';
    std::cerr << (s2 + " " + s3) << '\n';
  }
  s2 += ZtString<>(" ") + s3;
  if (verbose) {
    std::cerr << s2 << '\n';
    std::cerr << s4 << '\n';
  }

  ZuCheck((s3 == s4));
  ZuCheck((s3 == s3));
  ZuCheck((s2 == s2));
  ZuCheck((s1 == s1));
  ZuCheck((s2 != s3));
  ZuCheck((s1 != s3));
  ZuCheck(!s1);

  ZuCheck((s3 > s2));
  ZuCheck((s3 > s1));
  ZuCheck((s3 >= s4));
  ZuCheck((s3 >= s3));
  ZuCheck((s3 >= s2));
  ZuCheck((s3 >= s1));
  ZuCheck((s2 < s3));
  ZuCheck((s1 < s3));
  ZuCheck((s3 <= s4));
  ZuCheck((s3 <= s3));
  ZuCheck((s2 <= s3));
  ZuCheck((s1 <= s3));

  s2.splice(0, 5, "'bye ");

  ZuCheck(s2 == "'bye  world");

  s2.splice(16, 3, "!!!");

  ZuCheck(s2 == "'bye  world     !!!");

  s1.splice(2, 17, "hello world again");

  ZuCheck(s1 == "  hello world again");

  s1.splice(0, 0, ZtString<>(0));

  ZuCheck(s1 == "  hello world again");

  s1.splice(14, 15, "again and again");

  ZuCheck(s1 == "  hello world again and again");

  s1 = "this string";
  ZuCheck(s1 == "this string");
  s1.splice(0, 0, "beginning of ");
  ZuCheck(s1 == "beginning of this string");
  s1.splice(0, 0, "inserted at ");
  ZuCheck(s1 == "inserted at beginning of this string");

  s1 = "the string";
  ZuCheck(s1 == "the string");
  s1.splice(4, 0, "middle of this ");
  ZuCheck(s1 == "the middle of this string");
  s1.splice(s2, 0, 4, "inserted at the ");
  ZuCheck(s2 == "the ");
  ZuCheck(s1 == "inserted at the middle of this string");

  {
    ZtString<> s;
    s.sprintf("%s %.1d %.2d %.3d %s", "hello", 1, 2, 3, "world");
    ZuCheck(s == "hello 1 02 003 world");
  }
  {
    ZtString<> s =
      ZtString<>().sprintf("%s %.1d %.2d %.3d %s", "goodbye", 1, 2, 3, "world");
    ZuCheck(s == "goodbye 1 02 003 world");
  }
  {
    ZtWString<> w;
    w.sprintf(L"%ls %.1d %.2d %.3d %ls", L"hello", 1, 2, 3, L"world");
    ZtString<> s = w;
    ZuCheck(s == "hello 1 02 003 world");
  }
  {
    ZtWString<> w = ZtWString<>{}.sprintf(
      L"%ls %.1d %.2d %.3d %ls", L"goodbye", 1, 2, 3, L"world");
    ZtString<> s = ZtString<>{w};
    ZuCheck(s == "goodbye 1 02 003 world");
  }

  {
    ZtString<> s1, s3;
    ZtWString<> w1, w2, w3;

    s1 += "Hello";
    w1 += ZtWString<>(s1);
    w1 += L" ";
    s1 += ZtString<>(w2 = L" ");
    s3 = "World";
    w3 = L"World";
    s1 += s3;
    w1 += w3;
    ZuCheck(s1 == ZtString<>{w1});
    ZuCheck(w1 == ZtWString<>{s1});
  }

  {
    ZtWString<> w;
    w << L"hello " << "world" << L'!' << ' ' << 42;
    ZtString<> s = w;
    ZuCheck(s == "hello world! 42");
    s = {};
    s << L"hello " << "world" << L'!' << ' ' << 42;
    w = s;
    ZuCheck(w == L"hello world! 42");
  }

  {
    ZtString<> s;

    s += "Foo";

    bar(true, s);
    bar(false, s);
  }

  foo(ZtSprintf<ZtString<>>("%d = %s %s", 42, "Hello", "World"),
      ZtSprintf<ZtString<>>("%d = %s %s", 43, "Goodbye", "World"));

  {
    ZtString<> s(256);

    using uint = unsigned int;
    using ldouble = long double;

    s = int(42);
    s += ' ';
    s += uint(42);
    s += ' ';
    s += int16_t(42);
    s += ' ';
    s += uint16_t(42);
    s += ' ';
    s += int32_t(42);
    s += ' ';
    s += uint32_t(42);
    s += ' ';
    s += int64_t(42);
    s += ' ';
    s += uint64_t(42);
    s += ' ';
    s += float(42);
    s += ' ';
    s += double(42);
    s += ' ';
    s += ldouble(42);
    s += ' ';
    s += "Hello";
    s += ' ';
    s += "World!";
    s += ' ';
    s += "(11 x 42)";

    ZuCheck(s == "42 42 42 42 42 42 42 42 42 42 42 Hello World! (11 x 42)");
  }

  {
    using Queue = ZmList<ZtString<>>;

    Queue q;

    ZtString<> msg = "Hello World";
    q.push(msg);
    ZtString<> res = q.shiftVal();
    ZuCheck(res == "Hello World");
  }

  {
    ZtString<> s = "Hello World \r\n";
    s.chomp();
    ZuCheck(s == "Hello World");
    s.null(); s.chomp();
    ZuCheck(!s);
    s = "\r\n-\r\n\r\n\r\n"; s.chomp();
    ZuCheck(s == "\r\n-");
    s = " \t \t \r\n\r\n Hello World";
    s.strip();
    ZuCheck(s == "Hello World");
    s = " \t \t \r\n\r\n Hello World \r\n";
    s.strip();
    ZuCheck(s == "Hello World");
    s.null(); s.strip();
    ZuCheck(!s);
    s = " \t \t \r\n \r\n\r\n\r\n \t \t \r\n \r\n\r\n\r\n"; s.strip();
    ZuCheck(!s);
  }

  {
    char buf[12];
    ZtString<> s(buf, 0, 12, false);
    s += "Hello World";
    ZuCheck(s == "Hello World");
    ZuCheck(!s.vallocd());
    ZuCheck(s.data() == buf);
    s.splice(0, 5, "'Bye");
    ZuCheck(s == "'Bye World");
    ZuCheck(!s.vallocd());
    ZuCheck(s.data() == buf);
    s += " - and what a nice day";
    ZuCheck(s == "'Bye World - and what a nice day");
    ZuCheck(s.length() < ZtString<>::BuiltinSize || s.vallocd());
    ZuCheck(s.data() != buf);
  }

  {
    ZuCArray<16> s;
    s = "Hello World";
    s += ZuBox<int>(123456789);
    ZuCheck(s == "Hello World");
    s += ZuBox<int>(12345);
    ZuCheck(s == "Hello World");
    s << (ZuCArray<12>() << ZuBox<int>(1234));
    if (verbose)
      std::cerr << s.terminate() << '\n';
    ZuCheck(s == "Hello World1234");
    s = "";
    s << "Hello ";
    s << "World";
    ZuCheck(s == "Hello World");
  }

  {
    ZuCArray<2> s = "x";
    ZuCheck(s);
  }
  {
    ZuCArray<2> s = "";
    ZuCheck(!s);
  }
  {
    std::string s;
    s += ZuCArray<4>("foo");
    ZuCheck(s == "foo");
    s += ZtString<>(" bar");
    ZuCheck(s == "foo bar");
  }
  {
    std::stringstream s;
    s << ZuCArray<4>("foo");
    char buf[64];
    buf[s.rdbuf()->sgetn(buf, 63)] = 0;
    ZuCheck(!strcmp(buf, "foo"));
    s << ZuCArray<4>("foo") << ' ' << ZtString<>("bar");
    buf[s.rdbuf()->sgetn(buf, 63)] = 0;
    ZuCheck(!strcmp(buf, "foo bar"));
  }

  if (verbose)
    std::cerr << (ZtString<>{} << "hello " << "world") << '\n';

  {
    ZtString<> j = (ZtString<>{} << ZuJoin({ "x", "y" }, ","));
    ZuCheck(j == "x,y");
  }

  if (verbose) {
    std::cerr << ZuCSpan("Hello World 2\n") << std::flush;
    std::cerr << ZtHexDump{
      "Whoot!", "This\x1cis\x09""a\x05test\x01of\x04the\x1ehexadecimal\x13""dumper!", 42};
  }

  {
    ZtString<> s{"inline const char *"};
    // s[0] = 'X';
  }

  {
    using namespace ZtCase;
    snakeCamel("", [](ZuCSpan s) {
      ZuCheck(!s);
    });
    snakeCamel("a", [](ZuCSpan s) {
      ZuCheck(s == "a");
    });
    snakeCamel("aa", [](ZuCSpan s) {
      ZuCheck(s == "aa");
    });
    snakeCamel("aA0a", [](ZuCSpan s) {
      ZuCheck(s == "aA0a");
    });
    snakeCamel("_", [](ZuCSpan s) {
      ZuCheck(s == "_");
    });
    snakeCamel("__", [](ZuCSpan s) {
      ZuCheck(s == "__");
    });
    snakeCamel("___", [](ZuCSpan s) {
      ZuCheck(s == "___");
    });
    snakeCamel("_a_", [](ZuCSpan s) {
      ZuCheck(s == "A_");
    });
    snakeCamel("_a", [](ZuCSpan s) {
      ZuCheck(s == "A");
    });
    snakeCamel("_aa", [](ZuCSpan s) {
      ZuCheck(s == "Aa");
    });
    snakeCamel("a_a", [](ZuCSpan s) {
      ZuCheck(s == "aA");
    });
    snakeCamel("a_a_a", [](ZuCSpan s) {
      ZuCheck(s == "aAA");
    });
    snakeCamel("a_a_a_", [](ZuCSpan s) {
      ZuCheck(s == "aAA_");
    });
    snakeCamel("a_a_a__", [](ZuCSpan s) {
      ZuCheck(s == "aAA__");
    });
    camelSnake("", [](ZuCSpan s) {
      ZuCheck(!s);
    });
    camelSnake("a", [](ZuCSpan s) {
      ZuCheck(s == "a");
    });
    camelSnake("A", [](ZuCSpan s) {
      ZuCheck(s == "_a");
    });
    camelSnake("A_", [](ZuCSpan s) {
      ZuCheck(s == "_a_");
    });
    camelSnake("_A", [](ZuCSpan s) {
      ZuCheck(s == "__a");
    });
    camelSnake("_A0_", [](ZuCSpan s) {
      ZuCheck(s == "__a0_");
    });
  }
  {
    char buf[ZtString<>::BuiltinSize + 1];
    memset(buf, 'x', ZtString<>::BuiltinSize + 1);
    ZuCSpan span(&buf[0], ZtString<>::BuiltinSize);
    ZuCSpan under(&buf[0], ZtString<>::BuiltinSize - 1);
    ZuCSpan over(&buf[0], ZtString<>::BuiltinSize + 1);
    {
      ZtString<> s;
      s << span;
      ZuCheck(s == span);
    }
    {
      ZtString<> s;
      s << under;
      ZuCheck(s == under);
      s << 'x';
      ZuCheck(s == span);
      s << 'x';
      ZuCheck(s == over);
    }
  }
}

struct E {
  void	*m_ptr;
  int	m_copied;
  int	m_moved;

  E() : m_ptr(this), m_copied(0), m_moved(0) { }
  ~E() {
    m_ptr = 0;
  }

  E(const E &e) :
      m_ptr(this), m_copied(e.m_copied + 1), m_moved(e.m_moved) { }
  E &operator =(const E &e) {
    if (this == &e) return *this;
    m_ptr = this;
    m_copied = e.m_copied + 1;
    m_moved = e.m_moved;
    return *this;
  }
  E(E &&e) :
      m_ptr(this), m_copied(e.m_copied), m_moved(e.m_moved + 1) {
    e.m_ptr = 0;
  }
  E &operator =(E &&e) {
    m_ptr = this;
    m_copied = e.m_copied;
    m_moved = e.m_moved + 1;
    e.m_ptr = 0;
    return *this;
  }

  void *ptr() const { return m_ptr; }
  int copied() const { return m_copied; }
  int moved() const { return m_moved; }
};

void validate(const ZtArray<E> &a, uint64_t length)
{
  ZuTestScopeRT(validate);
  ZuCheckRT(a.length() == length);
  uint64_t n = a.length();
  for (uint64_t i = 0; i < n; i++)
    ZuCheckRT(a[i].ptr() == (const void *)&a[i],
      log_(i, ' ', ZuBoxPtr(a[i].ptr()).hex(), " != ", ZuBoxPtr(&a[i]).hex()),
      log_(i, ':', a[i].copied(), ':', a[i].moved()));
}

struct Foo {
  ZtString<> bar;

  Foo() { }
  template <typename S> Foo(const S &s) : bar(s) { }
};

struct RefObj : public ZmObject { };

template <auto &ZuTest_scope>
void testShadow()
{
  using Items = ZtArray<E, ZtArrayHeapID<"ZtArrayTest.Shadow">>;
  Items source(3, 3), a;
  auto intact = [&source] {
    for (auto &e : source)
      if (e.ptr() != &e) return false;
    return true;
  };

  a.own();
  ZuCheck(!a.data() && !a.size());
  a -= source;
  a.own();
  auto ptr = a.data();
  ZuCheck(intact() && a.mutable_() && ptr != source.data() && a.length() == 3);
  a.own();
  ZuCheck(a.data() == ptr && a[0].copied() == 1 && !a[0].moved());

  a -= source;
  a.ensure(a.size());
  ZuCheck(intact() && a.mutable_() && a[0].copied() == 1 && !a[0].moved());
  ptr = a.size(6);
  a.own();
  ZuCheck(a.data() == ptr && a.size() == 6 && a[0].copied() == 1 && a[0].moved() == 1);

  a -= source;
  a.set(1, E{});
  ZuCheck(intact() && a.mutable_() && a[0].copied() && a[2].copied());
  a -= source;
  a.set(4, E{});
  ZuCheck(intact() && a.length() == 5 && a[2].copied());
  a -= source;
  a.push(E{});
  ZuCheck(intact() && a.length() == 4 && a[0].copied());
  a -= source;
  a.unshift(E{});
  ZuCheck(intact() && a.length() == 4 && a[3].copied());

  a -= source;
  Items removed;
  a.splice(removed, 1, 1);
  ZuCheck(intact() && a.length() == 2 && a[0].copied() && a[1].copied());
  ZuCheck(removed.length() == 1 && removed[0].copied());
  a -= source;
  a.shift(2);
  ZuCheck(intact() && a.length() == 1 && a.data() == source.data() + 2);
  Items dst;
  dst << ZuMv(a);
  ZuCheck(intact() && dst.length() == 1 && dst[0].copied());

  ZtBuiltin<Items, 3> b;
  b -= source;
  ZtBuiltin<Items, 3> moved{ZuMv(b)};
  ZuCheck(intact() && moved[0].copied() && !moved.vallocd());

  using Text = ZtCArray<ZtArrayHeapID<"ZtArrayTest.TextShadow">>;
  constexpr char text[] = {'a', 0, 'b'};
  Text borrowed;
  borrowed -= ZuCSpan{text, sizeof(text)};
  Text retained{ZuMv(borrowed)};
  ZuCheck(retained.data() == text && retained.length() == 3 && !retained.mutable_());
  retained.own();
  ZuCheck(retained.data() != text && retained.mutable_() &&
    ZuCSpan{retained} == (ZuCSpan{text, sizeof(text)}));
}

template <auto &ZuTest_scope>
void testNonStringArrays()
{
  {
    using Items = ZtArray<E, ZtArrayHeapID<"ZtArrayTest.Pop">>;
    Items owned;
    new (owned.push()) E{};
    Items borrowed;
    borrowed -= owned;
    auto copied = borrowed.pop();
    ZuCheck(!borrowed && copied.copied() && owned[0].ptr() == owned.data());
    auto moved = owned.pop();
    ZuCheck(!owned && !moved.copied() && moved.moved());
  }
  {
    struct Item {
      int value = -1;

      Item() = default;
      explicit Item(int v) : value{v} { }
      Item(Item &&) = default;
    };
    ZtArray<Item, ZtArrayHeapID<"ZtArrayTest.MoveOnly">> items;
    items.push(Item{42});
    items.size(items.size() + 1);
    items.own();
    ZuCheck(items.pop().value == 42 && !items);
    ZuCheck(items.pop().value == -1);
  }
  {
    E e[8];
    ZtArray<E> a;
    a = ZtArray<E>{e, 8, 8, false};
    ZtArray<E> b;

    ZuTestCall_("validate a len=8 (1)", validate, a, 8);
    a.splice(0, 0, ZuSpan(e, 4));
    ZuTestCall_("validate a len=12 (1)", validate, a, 12);
    a.splice(b, 0, 4);
    ZuTestCall_("validate a len=8 (2)", validate, a, 8);
    ZuTestCall_("validate b len=4 (1)", validate, b, 4);
    a.splice(0, 0, b);
    ZuTestCall_("validate a len=12 (2)", validate, a, 12);
    ZuTestCall_("validate b len=4 (2)", validate, b, 4);
    b.splice(8, 100, ZtArray<E>{b});
    ZuTestCall_("validate b len=12", validate, b, 12);
    for (int i = 0; i < 8; i++) a.push(a.shift());
    ZuTestCall_("validate a len=12 (3)", validate, a, 12);
  }
#if 0
  {
    ZtArray<ZtString<>> b = (const char *[]){ "hello", "world" };
    out(b[0]);
    out(b[1]);
  }
#endif

  {
    std::vector<const char *> v = { { "hello", "world" } };
    ZtArray<ZuCSpan> b = v;
    out(b[0].data());
    out(b[1].data());
  }

  {
    ZtArray<Foo> a;
    a.push(Foo("hello"));
    a.push(Foo("world"));
    out(a[0].bar);
    out(a[1].bar);
  }

  {
    ZuArray<ZmRef<RefObj>, 64> owners;
    ZtArray<ZmRef<RefObj>> array;
    for (unsigned i = 0, n = owners.length(); i < n; ++i) {
      owners[i] = new RefObj;
      array.push(owners[i]);
    }
    bool valid = true;
    for (unsigned i = 0, n = owners.length(); i < n; ++i)
      valid &= owners[i]->refCount() == 2 && array[i] == owners[i];
    ZuCheck(valid);
    array.length(0);
    valid = true;
    for (unsigned i = 0, n = owners.length(); i < n; ++i)
      valid &= owners[i]->refCount() == 1;
    ZuCheck(valid);
  }

#if 0
  {
    // typedef const char *P;
    // typedef P N[];
    ZtArray<const char *> a {
      std::initializer_list<const char *>{ [1] = "Foo", [0] = "Bar" } };
    out(a[0]);
    out(a[1]);
  }
#endif

  {
    ZtArray<ZuCSpan> a = { "Foo", "Bar" };
    out(a[0]);
    out(a[1]);
    for (auto &&s: a) out(s);
  }
  {
    ZtArray<ZtString<>> a = { "Foo", "Bar" };
    out(a[0]);
    out(a[1]);
    for (auto &&s: a) out(s);
  }

  {
    ZtArray<char> a = "hello world";
    auto ptr = a.data();
    ZtArray<unsigned char> b = ZuMv(a);
    ZtArray<signed char> c = ZuMv(b);
    a = ZuMv(c);
    ZuCheck(ptr == a.data());
  }

  {
    ZtArray<wchar_t> w;
    w << L"hello " << "world" << L'!' << ' ' << 42;
    ZtArray<char> s = w;
    ZuCheck(s == "hello world! 42");
    s = {};
    s << L"hello " << "world" << L'!' << ' ' << 42;
    w = s;
    ZuCheck(w == L"hello world! 42");
  }

  // Array iteration finishes while the captured output is alive.
  // @z{push; disable: escaping_callback_borrow}
  {
    ZtArray<ZtString<>> a = { "foo", "bar", "baz", "bah" };
    ZtString<> o;
    a.all([&o, first = true](const ZtString<> &s) mutable {
      if (first) first = false; else o << '.';
      o << s;
    });
    ZuCheck(o == "foo.bar.baz.bah");
    ZuCheck(a.find([](const ZtString<> &s) { return s == "baz"; }) == 2);
    ZuCheck(a.find([](const ZtString<> &s) { return s == "qux"; }) < 0);
    ZuCheck(a.rfind([](const ZtString<> &s) { return s == "bah"; }) == 3);
    ZuCheck(a.rfind([](const ZtString<> &s) { return s == "qux"; }) < 0);
    ZuCheck(a.match(ZuSpan<ZtString<>>(a.data(), 2)));
    ZuCheck(a.rmatch(ZuSpan<ZtString<>>(a.data() + 2, 2)));
    ZtArray<ZtString<>> b = { "foo", "baz" };
    ZuCheck(!a.match(b));
    ZuCheck(!a.rmatch(b));
  }
  // @z{pop}

  {
    using Array =
      ZtArray<char,
	ZtArrayHeapID<"Bah",
	  ZtArrayHeapMin<1, ZtArrayHeapMax<1024>>>>;
    Array buf{1};
    buf << "foo";
    for (unsigned i = 0; i < 100; i++) buf << " bar";
  }

  {
    ZtArray<char> s = "aababc";
    ZuCheck(s.rfind("ab") == 3);
    ZuCheck(s.rfind<"abc">() == 3);
    ZuCheck(s.rfind([](char c) { return c == 'a'; }) == 3);
    ZuCheck(s.rmatch("abc"));
    ZuCheck(s.rmatch<"abc">());
    ZuCheck(!s.rmatch("aab"));
  }

  {
    using Builtin =
      ZtBuiltin<ZtArray<char, ZtArrayHeapID<"ZtArrayTest.Builtin">>, 4>;
    Builtin b;
    auto ptr = b.data();
    b.length(0);
    ZuCheck(b.data() == ptr && b.size() == 4 && !b.vallocd() && !b.length());
    b.length(4);
    ZuCheck(b.data() == ptr && b.size() == 4 && !b.vallocd() &&
      b.length() == 4);
    b.length(0);
    ZuCheck(b.data() == ptr && b.size() == 4 && !b.vallocd() && !b.length());
  }

  {
    using Builtin =
      ZtBuiltin<ZtArray<char, ZtArrayHeapID<"ZtArrayTest.Move">>, 8>;
    Builtin a;
    a << "12345678";
    Builtin b{ZuMv(a)};
    ZuCheck(b == "12345678");

    ZtArray<Builtin> array;
    for (unsigned i = 0; i < 16; i++) {
      Builtin value;
      value << "12345678";
      array.push(ZuMv(value));
    }
    ZuCheck(array.length() == 16);
    bool valid = true;
    for (unsigned i = 0, n = array.length(); i < n; i++)
      valid &= array[i] == "12345678";
    ZuCheck(valid);
  }
}

template <auto &ZuTest_scope>
void testSecretArray()
{
  using SecretArray = ZtBArray<ZtArraySecret<true,
    ZtArrayHeapID<"ZtArrayTest.Secret">>>;
  SecretArray a;
  a.size(32);
  a.length(8);
  memcpy(a.data(), "abcdefgh", 8);
  a.splice([](ZuSpan<uint8_t>) { }, 2, 1,
    [](ZuSpan<uint8_t> span) -> uint64_t {
      span[0] = 'X';
      return 1;
  }, 4);
  ZuCheck(a.length() == 8 && !memcmp(a.data(), "abXdefgh", 8));
  bool cleared = true;
  for (unsigned i = 8; i < 11; i++) cleared &= !a.data()[i];
  ZuCheck(cleared);
  a.length(4);
  cleared = true;
  for (unsigned i = 4; i < 8; i++) cleared &= !a.data()[i];
  ZuCheck(cleared);
  uint8_t replacement[] = {'q', 'r'};
  a.copy(replacement, 2);
  ZuCheck(a.length() == 2 && a[0] == 'q' && a[1] == 'r');
  ZuCheck(a.data()[2] == 0 && a.data()[3] == 0);
  a.clear();
  ZuCheck(!a.length() && a.data()[0] == 0 && a.data()[1] == 0);

  a.copy(ZuBSpan{"abcdefgh"});
  auto oldData = a.data();
  a.copy(a.data() + 2, 4);
  ZuCheck(a.data() == oldData && a.length() == 4 &&
    !memcmp(a.data(), "cdef", 4));
  a.copy(a.data(), 2);
  ZuCheck(a.length() == 2 && !memcmp(a.data(), "cd", 2));
  ZuCheck(a.data()[2] == 0 && a.data()[3] == 0);

  a.copy(ZuBSpan{"abcd"});
  a.size(4);
  a.splice(2, 1, ZuBSpan{"0123456789"});
  ZuCheck(a == ZuBSpan{"ab0123456789d"});
  a.null();
  ZuCheck(!a);

  SecretArray owner{ZuBSpan{"abc"}};
  SecretArray shadow;
  shadow -= owner;
  ZuCheck(!shadow.mutable_());
  shadow.null();
  ZuCheck(owner == ZuBSpan{"abc"});

  auto scratch = ZtScratch(SecretScratch, 16);
  scratch.copy(ZuBSpan{"secret"});
  scratch.clear();
  ZuCheck(!scratch.length() && !scratch.data()[0]);

  a.copy(ZuBSpan{"abcd"});
  a.size(32);
  a.splice([](ZuSpan<uint8_t>) { }, 6, 0,
    [](ZuSpan<uint8_t> span) -> uint64_t {
      memset(span.data(), 'X', span.length());
      return 1;
    }, 4);
  ZuCheck(a.length() == 7 && a[4] == SecretArray::Cmp::null() &&
    a[5] == SecretArray::Cmp::null() && a[6] == 'X');
  ZuCheck(!a.data()[7] && !a.data()[8] && !a.data()[9]);

  a.copy(ZuBSpan{"abcdefghijklmnopqrstuvwx"});
  a.size(24);
  a.splice([](ZuSpan<uint8_t>) { }, 22, 2,
    [](ZuSpan<uint8_t> span) -> uint64_t {
      memset(span.data(), 'X', span.length());
      return 1;
    }, 8);
  ZuCheck(a == ZuBSpan{"abcdefghijklmnopqrstuvX"});
  cleared = true;
  for (unsigned i = 23; i < 30; ++i) cleared &= !a.data()[i];
  ZuCheck(cleared);

  using Wide = ZtWArray<ZtArraySecret<true,
    ZtArrayHeapID<"ZtArrayTest.Secret">>>;
  Wide formatted{ZuBox<int>{12}.fmt()};
  ZuCheck(formatted == L"12");
  formatted = ZuBox<int>{34};
  formatted << ZuBox<int>{56};
  ZuCheck(formatted == L"3456");
  ZuCheck(formatted + ZuBox<int>{78} == L"345678");
  ZuCheck(ZtWArray<>{L"v="} + ZuBox<int>{12} == L"v=12");
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();

  testStringEquiv<ZuTest_scope>();
  testShadow<ZuTest_scope>();
  testNonStringArrays<ZuTest_scope>();
  testSecretArray<ZuTest_scope>();

  return 0;
}
