//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#ifndef _WIN32
#include <poll.h>
#include <sys/socket.h>
#endif


#include <zof/ZmSemaphore.hh>
#include <zof/ZmTime.hh>

#include <zof/ZiMultiplex.hh>

#include "zdfarrowtest.hh"

using namespace ZuTestUtil;
using namespace ZdfArrowTest;

#ifndef _WIN32

static bool notify(int fd, uint64_t value)
{
  return write(fd, &value, sizeof(value)) == sizeof(value);
}

static bool receive(int fd, uint64_t &value, int timeout = 5000)
{
  pollfd p{fd, POLLIN, 0};
  return poll(&p, 1, timeout) == 1 && read(fd, &value, sizeof(value)) == sizeof(value);
}

static bool subscriber(int fd, uint8_t *region, const Zi::Path &path, uint64_t extent)
{
  auto base = mappedBytes();
  FileReader file;
  if (!ok(file.open(path, extent)) || mappedBytes() != base + extent) return false;
  BatchView mapped;
  bool held = false;
  if (!ok(file.read(0, [&file, &mapped, &held, base, extent](const BatchView &batch) {
    mapped = take(batch.slice(0, 1));
    file.close();
    held = mappedBytes() == base + extent && batch.columns()[1].text(0) == "XNAS";
    mapped = take(mapped.own());
  })) || !held || mappedBytes() != base) return false;

  BatchView saved;
  unsigned calls = 0;
  unsigned cancelled = 0;
  bool valid = true;
  StreamReader *current = nullptr;
  StreamReader reader{{}, [&saved, &calls, &valid, &current, fd](const BatchView &batch) {
    if (++calls == 1) {
      uint64_t release;
      valid &= notify(fd, 9) && receive(fd, release) && release == 1;
      valid &= batch.columns()[1].text(0) == "XNAS";
      saved = take(batch.slice(0, 1));
      saved = take(saved.own());
    } else {
      current->cancel();
      valid &= batch.columns()[1].text(0) == "XNYS";
    }
  }, [&cancelled](Result<> result) {
    cancelled += result.is<ZeException>();
  }};
  current = &reader;

  uint64_t length;
  if (!receive(fd, length) || !length || length > 4096) return false;
  if (!ok(reader.feed(Buffer{{region, length}})) || !notify(fd, 10)) return false;
  if (!receive(fd, length) || !length || length > 4096) return false;
  if (!reader.feed(Buffer{{region, length}}).is<ZeException>() ||
      !notify(fd, 11)) return false;
  if (!receive(fd, length) || length != 0) return false;
  return valid && calls == 2 && cancelled == 1 && saved.columns()[1].text(0) == "XNAS" &&
    mapped.columns()[1].text(0) == "XNAS";
}

static bool live(
  const char *self, const Bytes &first, const Bytes &next, const Zi::Path &path, uint64_t extent)
{
  constexpr unsigned Capacity = 4096;
  if (first.length() > Capacity || next.length() > Capacity) return false;
  auto sharedPath = path + ".region";
  ZuGuard cleanup{[&sharedPath] { ZiFile::remove(sharedPath); }};
  ZiMMapFile shared;
  if (shared.mmap(sharedPath, ZiFile::Create | ZiFile::GC, Capacity) != Zi::OK) return false;
  auto region = shared.span().data();
  int fds[2];
  if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, fds)) return false;
  auto fdText = ZtString<ZtStringHeapID<"ZdfArrow.Test">>{} << fds[1];
  auto sizeText = ZtString<ZtStringHeapID<"ZdfArrow.Test">>{} << extent;
  const char *args[] = {
    self, "subscriber", fdText.data(), path.data(), sizeText.data(), sharedPath.data(), nullptr
  };
  auto pid = fork();
  if (pid < 0) { close(fds[0]); close(fds[1]); return false; }
  if (!pid) {
    close(fds[0]);
    execv(self, const_cast<char *const *>(args));
    _exit(127);
  }
  close(fds[1]);
  uint64_t reply;
  auto fd = fds[0];
  memcpy(region, first.data(), first.length());
  bool ok = notify(fd, first.length()) && receive(fd, reply) && reply == 9;
  if (ok) {
    pollfd pending{fd, POLLIN, 0};
    ok = poll(&pending, 1, 20) == 0;
    ok &= notify(fd, 1) && receive(fd, reply) && reply == 10;
  }
  if (ok) {
    // The subscriber is idle after retirement, and retains an independent slice.
    memset(region, 'Q', Capacity);
    memcpy(region, next.data(), next.length());
    ok = notify(fd, next.length()) && receive(fd, reply) && reply == 11;
    memset(region, 'R', Capacity);
    ok &= notify(fd, 0);
  }
  close(fd);
  int status;
  pid_t ended;
  do { ended = waitpid(pid, &status, 0); } while (ended < 0 && errno == EINTR);
  return ok && ended == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

#endif

// References captured by scheduled work live through the explicit drain.
// @z{push; disable: escaping_callback_borrow}
static bool handoff(Bytes &image, uint64_t schemaSize, bool retained)
{
  constexpr unsigned Worker = 3;
  ZiMultiplex mx{ZiMxParams{}.scheduler([](auto &s) { s.nThreads(3); })
    .rxThread(1).txThread(2)};
  auto alloc = mx.allocator<Zi::IOBufType::App>();
  if (!alloc || !mx.start()) return false;

  Batch saved;
  bool worker = false, rx = false, finished = false;
  ZmSemaphore done;
  StreamReader reader{{}, [&saved, &worker, &mx](Batch batch) {
    worker = mx.invoked(Worker);
    saved = ZuMv(batch);
  }, {}};
  mx.rxRun([&image, &reader, &mx, &rx, &finished, &done, alloc, retained, schemaSize] {
    auto buf = alloc->allocBuf(nullptr, image.length());
    if (!buf) { done.post(); return; }
    memcpy(buf->data(), image.data(), image.length());
    auto data = buf->cspan();
    Buffer source = retained ? Buffer{data, buf} : Buffer{{data.data(), schemaSize}};
    reader.feed(mx, Worker, ZuMv(source),
      [&mx, &rx, &reader, data, schemaSize, retained](Result<> result) {
	rx = mx.invoked(mx.rxThread()) && ok(ZuMv(result));
	// Retirement can synchronously supply the next message.
	if (!retained)
	  reader.feed(mx, Worker,
	    Buffer{{data.data() + schemaSize, data.length() - schemaSize}}, {});
      });
    if (!retained) memset(buf->data(), 'q', buf->length);
    buf = nullptr;
    reader.cancel(mx, Worker, [&finished, &done](Result<> result) {
      finished = ok(ZuMv(result));
      done.post();
    });
  });
  bool completed = !done.timedwait(Zm::now(5));
  bool stopped = mx.stop();
  return completed && stopped && worker && rx && finished && saved && saved->rows == 3 &&
    values<int32_t>(saved, 0)[2] == 97 && values<int32_t>(saved, 1)[0] == 0 &&
    saved->columns[1]->dictionary->data.p<ZuSpan<ZuCSpan>>()[0] == "XNAS";
}
static bool txHandoff()
{
  constexpr unsigned Worker = 3;
  ZiMultiplex mx{ZiMxParams{}.scheduler([](auto &s) { s.nThreads(3); })
    .rxThread(1).txThread(2)};
  if (!mx.start()) return false;
  ZmSemaphore ready, settled;
  DoneFn txDone;
  Buffer txBuffer;
  uint64_t txOffset = 0;
  bool tx = true, worker = false, cancelled = false;
  auto schema = trade();
  StreamWriter writer{txOutput(mx, Worker,
    [&mx, &ready, &txDone, &txBuffer, &txOffset, &tx](Buffer bytes, DoneFn done) {
      tx &= mx.invoked(mx.txThread()) && !txDone;
      txBuffer = ZuMv(bytes);
      // Model a transport that has consumed the IPC prefix and still owns the frame.
      txOffset = 8;
      tx &= txBuffer.bytes().length() > txOffset;
      txDone = ZuMv(done);
      ready.post();
    })};
  mx.run([&writer, &schema, &mx, &worker, &cancelled, &settled] {
    auto result = writer.open(*schema, tradeMeta(), Compression::Plain,
      [&writer, &schema, &mx, &worker, &cancelled, &settled](Result<> opened) {
	worker = mx.invoked(Worker);
	if (!ok(ZuMv(opened))) { settled.post(); return; }
	auto submitted = writer.write(schema,
	  [&mx, &worker, &cancelled, &settled](Result<> result) {
	    worker &= mx.invoked(Worker);
	    cancelled = result.is<ZeException>();
	    settled.post();
	  });
	if (!ok(ZuMv(submitted))) settled.post();
      });
    if (!ok(ZuMv(result))) settled.post();
  }, Worker);
  auto completeTx = [&txDone, &txBuffer, &txOffset, &tx] {
    tx &= txBuffer.slice(txOffset, txBuffer.bytes().length() - txOffset).bytes().length() > 0;
    txBuffer = {};
    auto done = ZuMv(txDone);
    done(Result<>{});
  };
  bool completed = !ready.timedwait(Zm::now(5));
  if (completed) {
    mx.txRun(completeTx);
    completed = !ready.timedwait(Zm::now(5));
  }
  if (completed) {
    mx.run([&mx, &writer, &completeTx] {
      writer.cancel();
      mx.txRun(completeTx);
    }, Worker);
    completed = !settled.timedwait(Zm::now(5));
  }
  bool stopped = mx.stop();
  return completed && stopped && tx && worker && cancelled;
}
// @z{pop}

int main(int argc, char **argv)
{
#ifndef _WIN32
  if (argc == 6 && !strcmp(argv[1], "subscriber")) {
    int fd = atoi(argv[2]);
    Zi::Path path{argv[3]}, sharedPath{argv[5]};
    uint64_t size = strtoull(argv[4], nullptr, 10);
    ZiMMapFile shared;
    bool ok = shared.mmap(sharedPath, ZiFile::ReadOnly | ZiFile::GC, 4096) == Zi::OK &&
      subscriber(fd, shared.span().data(), path, size);
    close(fd);
    return ok ? 0 : 1;
  }
#endif
  parse(argc, argv);
  ZuTestMain();
  unsigned reset[] = {1};

  auto schema = trade(true);
  Bytes completed;
  FileWriter file{collect(completed)};
  ZuCHECK(ok(file.open(*schema, tradeMeta(), Compression::Plain, {})));
  ZuCHECK(ok(file.write(schema, {})));
  ZuCHECK(ok(file.finish({})));

  auto name = ZtString<ZtStringHeapID<"ZdfArrow.Test">>{} << "zdf_arrow-live-" << Zm::getPID();
  Zi::Path path{name};
  ZuGuard cleanup{[&path] { ZiFile::remove(path); }};
  {
    ZiFile output{path, ZiFile::Write | ZiFile::GC};
    ZuCHECK(output && output.write(completed.data(), completed.length()) == Zi::OK);
  }
  {
    FileReader invalid;
    auto base = mappedBytes();
    ZuCHECK(invalid.open(path, completed.length() - 1).is<ZeException>());
    ZuCHECK(mappedBytes() == base);
  }

  Bytes region;
  StreamWriter writer{collect(region)};
  ZuCHECK(ok(writer.open(*schema, tradeMeta(), Compression::Plain, {})));
  auto schemaSize = region.length();
  ZuCHECK(ok(writer.write(schema, {})));
  ZuCHECK(handoff(region, schemaSize, true));
  ZuCHECK(handoff(region, schemaSize, false));
  ZuCHECK(txHandoff());
#ifndef _WIN32
  Bytes first;
  first.append(region.data(), region.length());
  region.clear();
  ZuCHECK(ok(writer.write(trade(true, "XNYS"), {}, reset)));
  ZuCHECK(live(argv[0], first, region, path, completed.length()));
#endif
}
