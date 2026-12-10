//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

#include <zof/ZuArray.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmHash.hh>
#include <zof/ZmTrap.hh>
#include <zof/ZmThread.hh>
#include <zof/ZmSpinLock.hh>
#include <zof/ZmTime.hh>
#include <zof/ZmTimeInterval.hh>

#include <zof/ZiLog.hh>

#include <zof/ZiRing.hh>

#include "ZiTest.hh"
#include "ZiTestRing.hh"

using namespace ZuTestUtil;

void usage_()
{
  std::cerr <<
    "Usage: ZiRingTest [OPTION]... NAME\n"
    "  test read/write ring buffer in shared memory\n\n"
	"\tNAME\t- name of shared memory segment\n\n"
    "Options:\n"
    "  -q\t\t- quiet output (default when test-harnessed)\n"
    "  -r\t\t- read from buffer\n"
    "  -w\t\t- write to buffer (default)\n"
    "  -x\t\t- read and write in same process\n"
    "  -X\t\t- reset buffer (overrides -r -w -x)\n"
    "  -W\t\t- multiple writers (default: single writer)\n"
    "  -R\t\t- multiple readers (no-op for intrinsically MR ZiRing)\n"
    "  --expect-full\t- require writer backpressure\n"
    "  --no-eof\t- do not send/wait for EOF\n"
#ifndef _WIN32
    "  -F FD\t- signal reader attachment on FD, then close it\n"
#endif
    "  -l N\t\t- loop N times\n"
    "  -b BUFSIZE\t- set buffer size to BUFSIZE (default: 8192)\n"
    "  -n COUNT\t- set number of messages to COUNT (default: 1)\n"
    "  -i INTERVAL\t- set delay between messages in seconds (default: 0)\n"
    "  -L\t\t- low-latency (readers spin indefinitely and do not yield)\n"
    "  -s SPIN\t- set spin count to SPIN (default: 1000)\n"
    "  -t TIMEOUT\t- set blocking TIMEOUT in milliseconds (default: 1)\n"
    "  -S\t\t- slow reader (sleep INTERVAL seconds in between reads)\n"
    "  -c CPUSET\t- bind memory to CPUSET\n";
  Zm::exit(1);
}

class Msg {
public:
  static constexpr uintptr_t magic() { return 0x8040201080402010ULL; }
  Msg(uint64_t seq_, uint32_t writer_) :
      m_p{reinterpret_cast<uintptr_t>(this)},
      m_q{m_p ^ magic() ^ seq_ ^ writer_},
      m_seq{seq_}, m_writer{writer_} { }
  ~Msg() { m_p = 0; }
  bool ok() const {
    return (m_p ^ m_q ^ m_seq ^ m_writer) == magic();
  }
  uint64_t seq() const { return m_seq; }
  uint32_t writer() const { return m_writer; }

private:
  uintptr_t m_p;
  uintptr_t m_q;
  uint64_t m_seq;
  uint32_t m_writer;
};

ZmHashKVDerive(WriterSeqs, uint32_t, uint64_t,
  (ZmHashLock<ZmNoLock, ZmHashHeapID<"ZiRingTest.WriterSeqs">>));

struct Params {
  ZtString<>		name;
  bool			write = true;
  bool			read = false;
  bool			modeSet = false;
  bool			reset = false;
  bool			mw = false;
  bool			mr = false;
  bool			expectFull = false;
  bool			noEOF = false;
  bool			defaultUnit = false;
  unsigned		bufsize = 8192;
  bool			ll = false;
  unsigned		spin = 1000;
  unsigned		timeout = 1;
  unsigned		loop = 1;
  unsigned		count = 1;
#ifndef _WIN32
  int			readyFD = -1;
#endif
  ZuTime		interval;
  bool			slow = false;
  ZmBitmap		cpuset;
};

template <typename Ring>
class App : public Params {
public:

  App(Params params_) : Params{ZuMv(params_)} {
    m_ring.init(ZiRingParams{name, bufsize}.
	ll(ll).spin(spin).timeout(timeout).cpuset(cpuset));
  }
  ~App() { }

  bool main();

private:
  bool run();

  void reader();
  void writer();

  bool validate(WriterSeqs &, const Msg *);

  template <typename ...Args>
  void fail(Args &&...args) {
    ++m_errors;
    ZiLOG(Error, "ZiRingTest", (ZeString{} << ... << ZuFwd<Args>(args)));
  }

  Ring				m_ring;
  ZuTime			m_start, m_end;
  ZmTimeInterval<ZmSpinLock>	m_readTime, m_writeTime;
  ZmAtomic<unsigned>		m_errors{0};
};

void testOpenExisting()
{
  ZuTestScope(testOpenExisting);

  using Ring = ZiRing<ZmRingT<Msg, ZmRingMW<true>>>;
  ZiTestRing existing{"ZiRingTest-existing"}, fresh{"ZiRingTest-initial"};
  auto name = existing.name();
  Ring opener{ZiRingParams{name, 0}};
  ZuCheck(opener.open(Ring::Write) != Zi::OK);
  ZuCheck(opener.closed());

  Ring creator{ZiRingParams{name, 8192}};
  ZuCheck(creator.open(Ring::Write) == Zi::OK);
  unsigned size = creator.size();
  ZuCheck(size >= 8192);
  ZuCheck(creator.reset() == Zi::OK);
  ZuCheck(opener.open(Ring::Write) == Zi::OK);
  ZuCheck(opener.size() == size);
  Ring initial{ZiRingParams{name, 0}.initial(4096)};
  ZuCheck(initial.open(Ring::Write) == Zi::OK);
  ZuCheck(initial.size() == size);
  initial.close();
  opener.close();
  creator.close();

  name = fresh.name();
  initial.init(ZiRingParams{name, 0}.initial(6000));
  ZuCheck(initial.open(Ring::Write) == Zi::OK);
  size = initial.size();
  ZuCheck(size >= 6000);
  ZuCheck(initial.reset() == Zi::OK);
  opener.init(ZiRingParams{name, 0});
  ZuCheck(opener.open(Ring::Read) == Zi::OK);
  ZuCheck(opener.size() == size);
  opener.close();
  initial.close();
}

static void testFailedRing()
{
  ZuTestScope(testFailedRing);
#ifndef _WIN32
  Zi::Path ctrlPath;
  {
    ZiTestRing owned{"ZiRingTest-failure"};
    ctrlPath << '/' << owned.name() << ".ctrl";
    using Ring = ZiRing<ZmRingT<Msg, ZmRingMW<true>>>;
    Ring writer{ZiRingParams{owned.name(), 8192}};
    ZuCheck(writer.open(Ring::Write) == Zi::OK);
    // A real segment exists even though the fixture cannot complete setup.
    int fd = ::shm_open(ctrlPath, O_RDONLY, 0);
    ZuCheck(fd >= 0);
    if (fd >= 0) ::close(fd);
    Ring shadow{writer};
    ZuCheck(shadow.open(Ring::Write) == Zi::OK);
    ZuCheck(shadow.open(Ring::Read) != Zi::OK);
  }
  int fd = ::shm_open(ctrlPath, O_RDONLY, 0);
  ZuCheck(fd < 0 && errno == ENOENT);
  if (fd >= 0) ::close(fd);
#else
  ZuCheck(true);
#endif
}

int main(int argc, char **argv)
{
  Params params;
  params.defaultUnit = argc == 1;

  ZiTest::init("ZiRingTest");
  ZmTrap::trap();

  ZuTestUtil::parse(1, argv);
  for (int i = 1; i < argc; i++) {
    if (!::strcmp(argv[i], "--expect-full")) {
      params.expectFull = true;
      continue;
    }
    if (!::strcmp(argv[i], "--no-eof")) {
      params.noEOF = true;
      continue;
    }
    if (argv[i][0] != '-') {
      if (params.name) usage_();
      params.name = argv[i];
      continue;
    }
    if (argv[i][2]) usage_();
    switch (argv[i][1]) {
      case 'q':
	verbose = false;
	break;
      case 'w':
	params.modeSet = true;
	params.write = true;
	params.read = false;
	break;
      case 'r':
	params.modeSet = true;
	params.write = false;
	params.read = true;
	break;
      case 'x':
	params.modeSet = true;
	params.write = true;
	params.read = true;
	break;
      case 'X':
	params.reset = true;
	break;
      case 'W':
	params.mw = true;
	break;
      case 'R':
	params.mr = true;
	break;
#ifndef _WIN32
      case 'F':
	if (++i >= argc) usage_();
	params.readyFD = ZuBox<int>{argv[i]};
	if (params.readyFD < 0) usage_();
	break;
#endif
      case 'l':
	if (++i >= argc) usage_();
	params.loop = ZuBox<unsigned>{argv[i]};
	break;
      case 'b':
	if (++i >= argc) usage_();
	params.bufsize = ZuBox<unsigned>{argv[i]};
	break;
      case 'n':
	if (++i >= argc) usage_();
	params.count = ZuBox<unsigned>{argv[i]};
	break;
      case 'i':
	if (++i >= argc) usage_();
	params.interval = ZuTime(ZuBox<double>{argv[i]}.val());
	break;
      case 'L':
	params.ll = true;
	break;
      case 's':
	if (++i >= argc) usage_();
	params.spin = ZuBox<unsigned>{argv[i]};
	break;
      case 't':
	if (++i >= argc) usage_();
	params.timeout = ZuBox<unsigned>{argv[i]};
	break;
      case 'S':
	params.slow = true;
	break;
      case 'c':
	if (++i >= argc) usage_();
	params.cpuset = argv[i];
	break;
      default:
	usage_();
	break;
    }
  }

  ZiTestRing owned;
  if (!params.name) {
    owned.init("ZiRingTest");
    params.name = owned.name();
    if (!params.modeSet) {
      params.write = true;
      params.read = true;
    }
  }
  ZiLog::start();

  ZuTestMain();
  ZuTestCall(testOpenExisting);
  ZuTestCall(testFailedRing);
  bool ok = ZuSwitch::dispatch<4>(
    (static_cast<unsigned>(params.mw)<<1) |
    static_cast<unsigned>(params.mr),
    [params = ZuMv(params)](auto i) mutable {
      using Ring =
	ZiRing<ZmRingT<Msg, ZmRingMW<(i>>1) & 1, ZmRingMR<i & 1>>>>;
      return App<Ring>{ZuMv(params)}.main();
    });
  ZuCheck(ok);

  ZiLog::stop();
  ZiLog::sink(ZmRef<ZiSink>{});
  return 0;
}

template <typename Ring>
bool App<Ring>::main()
{
  if (reset) {
    if (m_ring.open(0) != Zi::OK) {
      fail("open failed: ", name);
      return false;
    }
    if (m_ring.reset() != Zi::OK) {
      fail("reset failed: ", name);
      m_ring.close();
      return false;
    }
    m_ring.close();
    return true;
  }

  for (unsigned i = 0; i < loop; i++) {
    if (!run()) break;
  }
  return m_errors == 0;
}

template <typename Ring>
bool App<Ring>::run()
{
  if (m_ring.open(0) != Zi::OK) {
    fail("open failed: ", name);
    return false;
  }
  if (defaultUnit) count = (m_ring.size() / Ring::MsgSize) + 1;

  log("address: 0x", ZuBoxPtr(m_ring.data()).hex(),
      "  ctrlSize: ", ZuBoxed(m_ring.ctrlSize()),
      "  size: ", ZuBoxed(m_ring.size()),
      "  msgSize: ", ZuBoxed(sizeof(Msg)));

  {
    ZmThread r, w;

    if (read) r = ZmThread{[this]() { reader(); }};
    if (write) w = ZmThread{[this]() { writer(); }};
    if (w) {
      w.join();
      if (!noEOF) {
	Ring writer{m_ring};
	if (writer.open(Ring::Write) != Zi::OK)
	  fail("writer open failed while sending eof: ", name);
	else {
	  writer.eof();
	  writer.close();
	}
      }
    }
    if (r) r.join();
  }

  if (m_start && m_end) {
    m_start = m_end - m_start;
    log("total time: ", m_start.interval(),
	"  avg time: ", ((m_start.as_decimal() / count) * 1000000), " usec");
  }
  {
    ZuCArray<256> s;
    s << "shift: " << m_readTime << "\n"
      << "push:  " << m_writeTime << "\n";
    log(s);
  }

  m_ring.close();
  return m_errors == 0;
}

template <typename Ring>
void App<Ring>::reader()
{
  log("reader started");
  if (!write) m_start = Zm::now();
  Ring reader{m_ring};
  if (reader.open(Ring::Read) != Zi::OK) {
    fail("reader open failed: ", name);
    m_end = Zm::now();
    return;
  }
  if (reader.attach() != Zi::OK) {
    fail("reader attach failed: ", name);
    m_end = Zm::now();
    reader.close();
    return;
  }
#ifndef _WIN32
  if (readyFD >= 0) {
    int fd = readyFD;
    readyFD = -1;
    int n;
    do { n = ::write(fd, "\n", 1); } while (n < 0 && errno == EINTR);
    ::close(fd);
    if (n != 1) {
      fail("reader readiness signal failed");
      m_end = Zm::now();
      reader.detach();
      reader.close();
      return;
    }
  }
#endif
  WriterSeqs seqs;
  for (unsigned j = 0, n = count; j < n; j++) {
    ZuTime readStart = Zm::now();
    if (const Msg *msg = reader.shift()) {
      if (ZuUnlikely(!validate(seqs, msg))) {
	break;
      }
      reader.shift2();
      ZuTime readEnd = Zm::now();
      m_readTime.add(readEnd -= readStart);
    } else {
      int k = reader.readStatus();
      if (k == Zi::EndOfFile) {
	log("reader EOF before message ", ZuBoxed(j));
      } else if (!k)
	log("ring empty");
      else {
	ZuCArray<80> s;
	s << "readStatus() returned " << ZuBoxed(k) << '\n';
	log(s);
      }
      Zm::sleep(.1);
      --j;
      continue;
    }
    if (slow && !!interval) Zm::sleep(interval);
  }
  if (!noEOF && !m_errors) {
    for (;;) {
      if (const Msg *msg = reader.shift()) {
	fail("reader received unexpected message after count: writer ",
	    ZuBoxed(msg->writer()), " sequence ", ZuBoxed(msg->seq()));
	reader.shift2();
	break;
      }
      int k = reader.readStatus();
      if (k == Zi::EndOfFile) {
	log("reader EOF");
	break;
      }
      if (k && k != Zi::NotReady) {
	fail("reader status while waiting for EOF: ", ZuBoxed(k));
	break;
      }
    }
  }
  m_end = Zm::now();
  reader.detach();
  reader.close();
}

template <typename Ring>
bool App<Ring>::validate(WriterSeqs &seqs, const Msg *msg)
{
  if (ZuUnlikely(!msg->ok())) {
    fail("reader msg corruption: writer ", ZuBoxed(msg->writer()),
	" sequence ", ZuBoxed(msg->seq()));
    return false;
  }
  auto seq = msg->seq();
  if (auto node = seqs.findPtr(msg->writer())) {
    if (ZuUnlikely(node->val() != seq)) {
      fail("reader msg sequence: writer ", ZuBoxed(msg->writer()),
	  " expected ", ZuBoxed(node->val()), " received ", ZuBoxed(seq));
      return false;
    }
    node->val() = seq + 1;
  } else {
    if (ZuUnlikely(!noEOF && seq)) {
      fail("reader initial msg sequence: writer ", ZuBoxed(msg->writer()),
	  " expected 0 received ", ZuBoxed(seq));
      return false;
    }
    seqs.add(msg->writer(), seq + 1);
  }
  return true;
}

template <typename Ring>
void App<Ring>::writer()
{
  unsigned failed = 0;
  uint32_t writerID = uint32_t(Zm::getPID());
  log("writer started");
  m_start = Zm::now();
  Ring writer{m_ring};
  if (writer.open(Ring::Write) != Zi::OK) {
    fail("writer open failed: ", name);
    m_end = Zm::now();
    return;
  }
  for (unsigned j = 0; j < count; j++) {
    ZuTime writeStart = Zm::now();
    if (void *ptr = writer.push()) {
      new (ptr) Msg{j, writerID};
      if constexpr (Ring::MW)
	writer.push2(ptr);
      else
	writer.push2();
      ZuTime writeEnd = Zm::now();
      m_writeTime.add(writeEnd -= writeStart);
    } else {
      int k = writer.writeStatus();
      if (k == Zi::EndOfFile) {
	m_end = Zm::now();
	log("writer EOF");
	break;
      } else if (k == Zi::NotReady) {
	log("no readers");
      } else if (k >= static_cast<int>(sizeof(Msg)))
	log("writer OK!");
      else {
	log("Ring Full");
	++failed;
      }
      Zm::sleep(.1);
      --j;
      continue;
    }
    if (!!interval) Zm::sleep(interval);
  }
  {
    ZuCArray<64> s;
    s << "push failed " << ZuBoxed(failed) << " times\n"
      << "ring full " << ZuBoxed(writer.full()) << " times\n";
    log(s);
  }
  if (expectFull && !writer.full()) fail("writer did not encounter a full ring");
  writer.close();
}
