//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZuArray.hh>
#include <zof/ZuMArray.hh>
#include <zof/ZuVArray.hh>

using namespace ZuTestUtil;

template <typename View, typename = void>
struct CanSet : public ZuFalse { };

template <typename View>
struct CanSet<View, decltype(ZuDeclVal<View &>()[0] = 1, void())> :
  public ZuTrue { };

ZuAssert(CanSet<ZuVArray<int>>{});
ZuAssert((!CanSet<ZuVArray<int, false>>{}));

struct ScaledArray : public ZuMArray<ScaledArray, ZuArray<int, 8>, int> {
  using Base = ZuMArray<ScaledArray, ZuArray<int, 8>, int>;
  using Base::Base;
  using Base::underlying;

  int get(uint64_t i) const { return underlying[i] * 2; }
  void set(uint64_t i, int v) { underlying[i] = v / 2; }
  uint64_t length() const { return underlying.length(); }
};

void testCRTPGetSetAndIteration()
{
  ZuTestScope(testCRTPGetSetAndIteration);

  ZuArray<int, 8> raw;
  raw << 1 << 2 << 3;

  ScaledArray a{raw};
  ZuCheck(a[0] == 2);
  ZuCheck(a[1] == 4);

  a[1] = 10;
  ZuCheck(a[1] == 10);
  ZuCheck(raw[1] == 5);

  const ScaledArray c{raw};
  int sum = 0;
  for (auto v : c) sum += int(v);
  ZuCheck(sum == (2 + 10 + 6));

  a.all<true>([](auto v) {
    v = int(v) + 2;
  });
  ZuCheck(a[0] == 4);
  ZuCheck(a[1] == 12);
  ZuCheck(a[2] == 8);

  ZuVArray<int> v{raw};
  v[1] = 7;
  ZuCheck(v[1] == 7);
  ZuCheck(a[1] == 14);
}

void testIteratorArithmetic()
{
  ZuTestScope(testIteratorArithmetic);

  ZuArray<int, 8> raw;
  raw << 4 << 6 << 8 << 10;
  ScaledArray a{raw};

  auto b = a.begin();
  auto e = a.end();

  ZuCheck((e - b) == 4);
  ZuCheck(int(*b) == 8);

  auto b2 = b;
  ++b2;
  ZuCheck((b2 - b) == 1);
  ZuCheck(int(*b2) == 12);

  --b2;
  ZuCheck(int(*b2) == 8);
}

void testFindStarts()
{
  ZuTestScope(testFindStarts);

  ZuArray<int, 8> raw;
  raw << 1 << 2 << 3 << 4;
  ScaledArray a{raw};
  ZuArray<int, 4> prefix;
  prefix << 2 << 4 << 6;
  ZuArray<int, 4> mismatch;
  mismatch << 2 << 6;

  ZuCheck(a.find([](auto v) { return int(v) == 6; }) == 2);
  ZuCheck(a.find([](auto v) { return int(v) == 9; }) < 0);
  ZuCheck(a.match(prefix));
  ZuCheck(!a.match(mismatch));

  const ScaledArray ca{raw};
  ZuVArray<int, false> v{ca};
  ZuCheck(v.find([](auto e) { return int(e) == 8; }) == 3);
  ZuCheck(v.find([](auto e) { return int(e) == 10; }) < 0);
  ZuCheck(v.match(prefix));
  ZuCheck(!v.match(mismatch));
}

void testViewGrowth()
{
  ZuTestScope(testViewGrowth);

  using Array = ZuArray<int, 4>;
  Array raw;
  raw << 1;

  ZuVArray<int> view{raw};
  ZuCheck(view.writable());
  view[0] = 2;
  view[1] = view[0];
  ZuCheck(raw.length() == 2 && view.length() == 2);
  ZuCheck(raw[0] == 2 && raw[1] == 2);
  view[3] = 4;
  ZuCheck(raw.length() == 4 && view.length() == 4 && raw[3] == 4);
  view[2] = 3;

  view[4] = 9;
  view[6] = 10;
  view[uint64_t(-1)] = 11;
  ZuCheck(raw.length() == 4 && view.length() == 4 && raw[3] == 4);

  const auto &constRaw = raw;
  ZuVArray<int> getterOnly{constRaw};
  ZuCheck(!getterOnly.writable());
  getterOnly[0] = 9;
  getterOnly[4] = 9;
  ZuCheck(raw[0] == 2 && getterOnly.length() == raw.length());

  ZuVArray<int, false> readOnly{raw};
  ZuCheck(!readOnly.writable() && readOnly[2] == 3);
  auto copiedReadOnly = [&constRaw] {
    ZuVArray<int, false> local{constRaw, constRaw.length(),
      [](const void *ptr, uint64_t i) { return (*static_cast<const Array *>(ptr))[i]; }};
    auto copy = local;
    return copy;
  }();
  ZuCheck(copiedReadOnly.length() == 4 && copiedReadOnly[2] == 3);
  int sum = 0;
  for (auto e : copiedReadOnly) sum += int(e);
  ZuCheck(sum == 11);
}

void testCopiedWriter()
{
  ZuTestScope(testCopiedWriter);

  using Array = ZuArray<int, 4>;
  Array raw;
  raw << 4;
  const int bias = 3;
  auto copied = [&raw, &bias] {
    ZuVArray<int> local{raw, raw.length(),
      [](const void *ptr, uint64_t i) { return (*static_cast<const Array *>(ptr))[i]; },
      [](void *ptr, uint64_t i, int v, const void *ctx) -> uint64_t {
	auto &array = *static_cast<Array *>(ptr);
	if (i == array.length())
	  array.push(v + *static_cast<const int *>(ctx));
	return array.length();
      }, &bias};
    auto copy = local;
    return copy;
  }();
  ZuCheck(copied.writable());
  copied[1] = 5;
  ZuCheck(raw.length() == 2 && copied.length() == 2 && copied[1] == 8);
  int sum = 0;
  for (auto e : copied) sum += int(e);
  ZuCheck(sum == 12);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testCRTPGetSetAndIteration);
  ZuTestCall(testIteratorArithmetic);
  ZuTestCall(testFindStarts);
  ZuTestCall(testViewGrowth);
  ZuTestCall(testCopiedWriter);
  return 0;
}
