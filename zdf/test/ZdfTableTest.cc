//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifdef _WIN32
#include <process.h>
#else
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <zof/ZuTestUtil.hh>
#include <zof/ZdfTable.hh>

using namespace ZuTestUtil;

namespace ArrayTest {

using Text = ZtCArray<ZtArrayHeapID<"ZdfTableTest.Text">>;
using Bytes = ZtBArray<ZtArrayHeapID<"ZdfTableTest.Bytes">>;

struct Data : public ZmHeap<Data>, public ZmPolymorph {
friend inline ZuStringT<"ZdfTableTest.Data"> ZmHeapID(Data *);

  int8_t	values[3] = {0, -1, 2};
  ZuCSpan	labels[4];
  ZuBSpan	bytes[2];
};

static void columns()
{
  ZuTestScopeRT(columns);
  Zdf::Column<int8_t> empty;
  Zdf::Table batch;
  ZuCheckRT(!empty.size && !empty.owner && !empty.length());
  ZuCheckRT(!batch.rows && !batch.columns.length());
  ZmRef<Data> data = new Data;
  Zdf::Column<int8_t> dst{ZuSpan<int8_t>{data->values, 0}, data, 3};
  ZuCheckRT(dst.span().data() == data->values && !dst.length() && dst.size == 3);
  dst.span() = ZuSpan<int8_t>{data->values, 2};
  auto copy = dst;
  empty = copy;
  for (auto col : {&copy, &empty}) {
    ZuCheckRT(col->span().data() == data->values && col->length() == 2);
    ZuCheckRT(col->size == 3 && col->owner == data.ptr());
  }
  dst = {};
  data = nullptr;
  ZuCheckRT(copy[1] == -1 && empty[0] == 0 && copy.owner->refCount() == 2);
}

static void retain()
{
  ZuTestScopeRT(retain);
  ZmRef<Data> data = new Data;
  char scratch[] = "a\0bcd";
  data->labels[0] = ZuCSpan{scratch, 3};
  data->labels[2] = ZuCSpan{scratch + 3, 2};
  data->labels[3] = "unused";
  ZmRef<Zdf::VColumn> labels = new Zdf::Column<ZuCSpan>{ZuSpan<ZuCSpan>{data->labels, 3}, data, 4};
  Zdf::Column<int8_t> indices{ZuSpan<int8_t>{data->values, 3}, data};
  indices.dictionary = labels;
  Text text;
  text.size(16);
  auto ptr = text.data();
  labels->retain(text);
  ZuCheckRT(text.length() == 5 && text.data() == ptr);
  ZuCheckRT(labels->owner == data.ptr() && labels->size == 4);
  auto spans = indices.dictionary->data.p<ZuSpan<ZuCSpan>>();
  ZuCheckRT(spans.data() == data->labels && spans.length() == 3);
  ZuCheckRT(spans[0].data() == ptr && spans[0].length() == 3);
  ZuCheckRT(!spans[1].data() && spans[2].data() == ptr + 3 && spans[2].length() == 2);
  ZuCheckRT(data->labels[3] == "unused");
  indices.retain(text);
  scratch[0] = scratch[3] = 'x';
  ZuCheckRT(indices.size == 3 && indices.data.p<ZuSpan<int8_t>>()[2] == 2);
  ZuCheckRT(text.length() == 5 && spans[0] == (ZuCSpan{"a\0b", 3}) && spans[2] == "cd");

  uint8_t raw[] = {0, 7, 0};
  data->bytes[0] = ZuBSpan{raw, 2};
  data->bytes[1] = ZuBSpan{raw + 2, 1};
  Zdf::Column<ZuBSpan> column{ZuSpan<ZuBSpan>{data->bytes, 2}, data};
  Bytes bytes;
  column.retain(bytes);
  raw[1] = 9;
  ZuCheckRT(bytes.length() == 3 && column[0][1] == 7 && !column[1][0]);
  ZuCheckRT(column[1].data() == bytes.data() + 2 && column.owner == data.ptr());
  column.span() = ZuSpan<ZuBSpan>{data->bytes, 0};
  column.retain(bytes);
  ZuCheckRT(!bytes.length() && column.size == 2 && column.span().data() == data->bytes);
}

static constexpr const char *abortModes[] = {
  "--owner", "--length", "--pointer", "--overflow"
};

static int abortCase(ZuCSpan mode)
{
  ZmRef<Data> data = new Data;
  ZuSpan<int8_t> span{data->values, 3};
  if (mode == "--owner") Zdf::Column<int8_t>{span, {}};
  else if (mode == "--length") Zdf::Column<int8_t>{span, data, 2};
  else if (mode == "--pointer") Zdf::Column<int8_t>{{}, data, 1};
  else {
    data->labels[0] = ZuCSpan{"a", INT64_MAX};
    data->labels[1] = "b";
    Zdf::Column<ZuCSpan> labels{ZuSpan<ZuCSpan>{data->labels, 2}, data};
    Text text;
    labels.retain(text);
  }
  return 1;
}

static void aborts(const char *exe)
{
  ZuTestScopeRT(aborts);
  for (auto mode : abortModes) {
#ifdef _WIN32
    const char *args[] = {exe, mode, nullptr};
    auto status = _spawnv(_P_WAIT, exe, args);
    ZuCheckRT(status == 3, log_(mode));
#else
    auto pid = fork();
    if (!pid) {
      execl(exe, exe, mode, nullptr);
      _exit(127);
    }
    if (pid < 0) {
      ZuCheckRT(false, log_(mode));
      continue;
    }
    int status = 0;
    pid_t waited;
    do waited = waitpid(pid, &status, 0); while (waited < 0 && errno == EINTR);
    ZuCheckRT(waited == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT, log_(mode));
#endif
  }
}

} // ArrayTest

int main(int argc, char **argv)
{
  if (argc == 2)
    for (auto mode : ArrayTest::abortModes)
      if (ZuCSpan{argv[1]} == mode) return ArrayTest::abortCase(mode);
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(ArrayTest::columns);
  ZuTestCall(ArrayTest::retain);
  ZuTestCall(ArrayTest::aborts, argv[0]);
}
