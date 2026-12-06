//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// singleton logger

#include <zof/ZuBox.hh>
#include <zof/ZuDateTime.hh>
#include <zof/ZuMatcher.hh>

#include <zof/ZmPlatform.hh>
#include <zof/ZmSingleton.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>
#include <zof/ZtRegex.hh>
#include <zof/ZfJSON.hh>

#include <zof/ZiLog.hh>

struct ZiLogFacilityIDs {
  using Keys = ZuStringTL<"daemon", "local0", "local1", "local2", "local3",
    "local4", "local5", "local6", "local7">;
};

ZtEnumImplNS(ZiSinkType);

#ifdef _WIN32
static constexpr auto &ZiLog_stderrPath = L"&2";
#else
static constexpr auto &ZiLog_stderrPath = "&2";
#endif

ZiLog::ZiLog() : m_level{1}
{
  init_();
}

ZiLog::~ZiLog()
{
  if (!m_ring.closed()) {
    if (m_thread) {
      m_ring.eof(true);
      // protect against blocking on self-destruction, do NOT use ZmSelf()
      // - ZmSelf() depends on TLS and should not be called during exit
      if (m_thread.tid() != Zm::getTID()) m_thread.join();
    }
    m_ring.close();
  }
}

ZiLog *ZiLog::instance()
{
  static constexpr auto ctor = []() { return new ZiLog(); };
  return
    ZmSingleton<ZiLog,
      ZmSingletonCtor<ctor,
	ZmSingletonCleanup<ZmCleanup::Library>>>::instance();
}

#ifndef _WIN32

struct ZePlatform_Syslogger {
  using Lock = ZmLock;
  using Guard = ZmGuard<Lock>;

public:
  ZePlatform_Syslogger() { openlog("", 0, LOG_USER); }
  ~ZePlatform_Syslogger() { closelog(); }

  void init(const char *program, int facility = LOG_USER) {
    Guard guard(m_lock);

    closelog();
    openlog(program, 0, m_facility = facility);
  }

  int facility() { return m_facility; }

private:
  ZmLock	m_lock;
    int		  m_facility;
};

static ZePlatform_Syslogger *syslogger() {
  // The file-local accessor owns the platform logger singleton.
  return
    ZmSingleton<ZePlatform_Syslogger, // @z{suppress: singleton_lookup}
      ZmSingletonCleanup<ZmCleanup::Platform>>::instance();
}

static int sysloglevel(int i) {
  static const int levels[] = {
    LOG_DEBUG,		// Debug
    LOG_INFO,		// Info
    LOG_WARNING,	// Warning
    LOG_ERR,		// Error
    LOG_CRIT		// Fatal
  };

  return (i < 0 || i > 4) ? LOG_ERR : levels[i];
}

#else /* !_WIN32 */

static int eventlogtype(int i) {
  static const int types[] = {
    EVENTLOG_SUCCESS,		// Debug
    EVENTLOG_INFORMATION_TYPE,	// Info
    EVENTLOG_WARNING_TYPE,	// Warning
    EVENTLOG_ERROR_TYPE,	// Error
    EVENTLOG_ERROR_TYPE		// Fatal
  };
  enum { N = sizeof(types) / sizeof(types[0]) };

  return (i < 0 || i >= N) ? EVENTLOG_WARNING_TYPE : types[i];
}

#endif /* !_WIN32 */

void ZiLog::init_()
{
  Guard guard(m_lock);
  init__();
}

void ZiLog::init__()
{
  if (m_facility) return;
  init__(m_program, "user");
}

void ZiLog::init_(const char *program)
{
  Guard guard(m_lock);
  init__(program, "user");
}

void ZiLog::init_(const char *program, const char *facility)
{
  Guard guard(m_lock);
  init__(program, facility);
}

void ZiLog::init__(const char *program, const char *facility)
{
  // intentionally not idempotent - permit re-initialization
  m_program = program;
  m_facility = facility;
#ifndef _WIN32
  static const int values[] = {
    LOG_DAEMON,
    LOG_LOCAL0, LOG_LOCAL1, LOG_LOCAL2, LOG_LOCAL3,
    LOG_LOCAL4, LOG_LOCAL5, LOG_LOCAL6, LOG_LOCAL7
  };
  static constexpr auto matcher = ZuMatcher<ZiLogFacilityIDs>();
  if (facility) {
    int i = matcher.exact(ZuCSpan{facility});
    if (i >= 0) {
      syslogger()->init(program, values[i]);
      return;
    }
  }
  syslogger()->init(program, LOG_USER);
#else
  ZmTrap::winProgram(program);
#endif
}

void ZiLog::sink_(ZmRef<ZiSink> sink)
{
  Guard guard(m_lock);
  m_sink = sink;
}

void ZiLog::start_()
{
  Guard guard(m_lock);
  start__();
}

void ZiLog::start__()
{
  if (m_thread) return;
  m_ring.init(ZmRingParams{m_ringBufSize});
  {
    int r;
    if ((r = m_ring.open(Ring::Read | Ring::Write)) != Zi::OK) // idempotent
      throw Zu::IOResult{r};
  }
  m_thread = ZmThread{[this]() { work_(); },
      ZmThreadParams().name("log").priority(ZmThreadPriority::Low)};
}

void ZiLog::forked_()
{
  Guard guard(m_lock);
  try { start__(); } catch (...) {
    throw ZeEXCEPT(Fatal, "ZiLog", "start failed!");
  }
}

void ZiLog::stop_()
{
  ZmThread thread;
  {
    Guard guard(m_lock);
    thread = ZuMv(m_thread);
    m_thread = {};
  }
  if (!thread) return;
  ZmSemaphore drained;
  if (m_queueCount.load_()) {
    // The overflow FIFO transfers this sentinel after every earlier entry.
    // Keep its semaphore alive through the worker join after it executes.
    auto complete = [&drained](ZiLog *) { drained.post(); };
    Fn fn{complete};
    m_queue.push(ZuMv(fn));
    ++m_queueCount;
    // An empty ring may have put the worker to sleep while the queue grew.
    // A full ring already has work that wakes it; no retry is necessary.
    auto noop = [](ZiLog *) { };
    Fn wake{noop};
    tryPush_(wake);
    drained.wait();
  }
  m_ring.eof(true);
  thread.join();		// wait for ring buffer to drain
  m_ring.close();
}

void ZiLog::work_()
{
  for (;;) {
    if (ZuLikely(!m_queueCount.load_())) goto shift;
    if (Fn fn = m_queue.shift()) {
      if (ZuLikely(tryPush_(fn)))
	--m_queueCount;
      else
	m_queue.unshift(ZuMv(fn));
    }
shift:
    if (void *ptr = m_ring.shift()) {
      m_ring.shift2(Fn::invoke(ptr, this));
    } else {
      if (m_ring.readStatus() == Zi::EndOfFile) break;
    }
  }
}

ZmRef<ZiSink> ZiLog::sink_()
{
  Guard guard(m_lock);
  if (ZuUnlikely(!m_sink)) {
#ifdef _WIN32
    m_sink = sysSink(); // on Windows, default to the event log
#else
    m_sink = fileSink(); // on Unix, default to stderr
#endif
  }
  return m_sink;
}

void ZiLog::log__(Fn &fn)
{
  if (ZuUnlikely(!m_ring.ctrl())) {
    Guard guard(m_lock);
    if (!m_facility) init__();
    try { start__(); } catch (...) {
      throw ZeEXCEPT(Fatal, "ZiLog", "start failed!");
    }
  }
  if (ZuLikely(tryPush_(fn))) return;
  m_queue.push(ZuMv(fn));
  ++m_queueCount;
}

bool ZiLog::tryPush_(Fn &fn)
{
  unsigned size = fn.pushSize();
  void *ptr;
  if (ZuLikely(ptr = m_ring.tryPush(size))) {
    fn.push(ptr);
    m_ring.push2(ptr, size);
    return true;
  }
  return false;
}

void ZiLog::age_()
{
  ZmRef<ZiSink> sink;
  {
    Guard guard(m_lock);
    sink = m_sink;
  }
  if (sink) sink->age();
}

void ZiSysSink::pre(ZeLogBuf &buf, const ZeEventInfo &info)
{
#ifdef _WIN32
  buf << ZuBoxed(info.tid) << " - ";
#endif
  if (info.severity == Ze::Debug || info.severity == Ze::Fatal)
    buf << '\"' << Ze::file(info.file) << "\":" <<
      ZuBoxed(info.line) << ' ';
  buf << '[' << info.component << "] " << Ze::function(info.function) << "() ";
}

void ZiSysSink::post(ZeLogBuf &buf, const ZeEventInfo &info)
{
  buf << '\n';

  {
    unsigned len = buf.length();

    if (buf[len - 1] != '\n') buf[len - 1] = '\n';
  }

#ifndef _WIN32
  ::syslog(syslogger()->facility() | sysloglevel(info.severity),
      "%.*s", (int)buf.length(), buf.data());
#else
  ZmTrap::winErrLog(eventlogtype(info.severity), buf);
#endif
}

void ZiFileSink::init()
{
  if (!m_path) m_path << ZiLog::program() << ".log";

  if (m_path != ZiLog_stderrPath) {
    ZiFile::age(m_path, m_age);
    m_file.open(m_path, ZiFile::Write | ZiFile::GC);
  }

  if (!m_file) m_file = ZiFile::stdErr();
}

ZiFileSink::~ZiFileSink()
{
}

void ZiFileSink::pre(ZeLogBuf &buf, const ZeEventInfo &info)
{
  ZuDateTime d{info.time};

  buf << d.fmt(m_dateFmt) << ' ' <<
    ZuBoxed(info.tid) << ' ' <<
    Ze::severity(info.severity) << ' ';
  if (info.severity == Ze::Debug || info.severity == Ze::Fatal)
    buf << '\"' << Ze::file(info.file) << "\":" <<
      ZuBoxed(info.line) << ' ';
  buf << '[' << info.component << "] " << Ze::function(info.function) << "() ";
}

void ZiFileSink::post(ZeLogBuf &buf, const ZeEventInfo &info)
{
  buf << '\n';

  unsigned len = buf.length();

  if (buf[len - 1] != '\n') buf[len - 1] = '\n';

  m_file.write(buf.data(), len);
}

void ZiFileSink::age()
{
  if (m_path == ZiLog_stderrPath) return;

  m_file.close();
  ZiFile::age(m_path, m_age);
  m_file.open(m_path, ZiFile::Write | ZiFile::GC);
}

void ZiCSVSink::init()
{
  if (!m_path) m_path << ZiLog::program() << ".csv";

  ZiFile::age(m_path, m_age);

  new (m_writer.new_<Writer>()) Writer(m_path, ZiCSV::Create);
}

ZiCSVSink::~ZiCSVSink() { }

void ZiCSVSink::pre(ZeLogBuf &, const ZeEventInfo &) { }

void ZiCSVSink::post(ZeLogBuf &buf, const ZeEventInfo &info)
{
  ZiSinkEvent event(buf, info);
  m_writer.p<Writer>()(event);
}

void ZiCSVSink::age()
{
  m_writer = {};
  ZiFile::age(m_path, m_age);
  new (m_writer.new_<Writer>()) Writer(m_path, ZiCSV::Create);
}

void ZiDebugSink::init()
{
  if (!m_path) {
    m_path << ZiLog::program() << ".log." << ZuBoxed(Zm::getPID());
  }

  if (m_path != "&2")
    m_file.open(m_path, ZiFile::Write | ZiFile::GC);

  if (!m_file) m_file = ZiFile::stdErr();
}

ZiDebugSink::~ZiDebugSink()
{
}

void ZiDebugSink::pre(ZeLogBuf &buf, const ZeEventInfo &info)
{
  ZuTime d = info.time - m_started;

  buf << '+' << d.interval() << ' ' <<
    ZuBoxed(info.tid) << ' ' <<
    Ze::severity(info.severity) << ' ';
  if (info.severity == Ze::Debug || info.severity == Ze::Fatal)
    buf << '\"' << Ze::file(info.file) << "\":" <<
      ZuBoxed(info.line) << ' ';
  buf << '[' << info.component << "] " << Ze::function(info.function) << "() ";
}

void ZiDebugSink::post(ZeLogBuf &buf, const ZeEventInfo &info)
{
  buf << '\n';

  unsigned len = buf.length();

  if (buf[len - 1] != '\n') buf[len - 1] = '\n';

  m_file.write(buf.data(), len);
}

void ZiLambdaSink_::pre(ZeLogBuf &buf, const ZeEventInfo &info)
{
  ZuDateTime d{info.time};

  buf << d.fmt(m_dateFmt) << ' ' <<
    ZuBoxed(info.tid) << ' ' <<
    Ze::severity(info.severity) << ' ';
  if (info.severity == Ze::Debug || info.severity == Ze::Fatal)
    buf << '\"' << Ze::file(info.file) << "\":" <<
      ZuBoxed(info.line) << ' ';
  buf << '[' << info.component << "] " << Ze::function(info.function) << "() ";
}
