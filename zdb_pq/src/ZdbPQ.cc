//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZdbPQ.hh>

#include <zof/ZuMatcher.hh>

#include <zof/ZmTime.hh>
#include <zof/ZmDemangle.hh>
#include <zof/ZmScratch.hh>

#include <zof/ZtCase.hh>

#include <zof/ZiLog.hh>

namespace ZdbPQ {

struct InternalFieldIDs {
  using Keys = ZuStringTL<"_shard", "_un", "_sn", "_vn">;
};

ZtEnumImplNS(SendState);

const char *OIDs::name(unsigned i)
{
  switch (i) {
    case Value::Index<String>{}: return "text";
    case Value::Index<Bytes>{}: return "bytea";
    case Value::Index<Bool>{}: return "bool";
    case Value::Index<Int16>{}: return "int2";
    case Value::Index<Int32>{}: return "int4";
    case Value::Index<Int64>{}: return "int8";
    case Value::Index<Float>{}: return "float8";
    case Value::Index<IP>{}: return "inet";
    case Value::Index<StringVec>{}: return "_text";
    case Value::Index<BytesVec>{}: return "_bytea";
    case Value::Index<Int16Vec>{}: return "_int2";
    case Value::Index<Int32Vec>{}: return "_int4";
    case Value::Index<Int64Vec>{}: return "_int8";
    case Value::Index<FloatVec>{}: return "_float8";
#if ZdbPQ_USE_PGXS
    case Value::Index<Int8>{}: return "int1";
    case Value::Index<UInt8>{}: return "uint1";
    case Value::Index<UInt16>{}: return "uint2";
    case Value::Index<UInt32>{}: return "uint4";
    case Value::Index<UInt64>{}: return "uint8";
    case Value::Index<Decimal>{}: return "zdecimal";
    case Value::Index<Time>{}: return "ztime";
    case Value::Index<DateTime>{}: return "ztime";
    case Value::Index<Int128>{}: return "int16";
    case Value::Index<UInt128>{}: return "uint16";
    case Value::Index<Bitmap>{}: return "zbitmap";
    case Value::Index<Int8Vec>{}: return "_int1";
    case Value::Index<UInt8Vec>{}: return "_uint1";
    case Value::Index<UInt16Vec>{}: return "_uint2";
    case Value::Index<UInt32Vec>{}: return "_uint4";
    case Value::Index<UInt64Vec>{}: return "_uint8";
    case Value::Index<Int128Vec>{}: return "_int16";
    case Value::Index<UInt128Vec>{}: return "_uint16";
    case Value::Index<DecimalVec>{}: return "_zdecimal";
    case Value::Index<TimeVec>{}: return "_ztime";
    case Value::Index<DateTimeVec>{}: return "_ztime";
#else
    case Value::Index<Int8>{}:
    case Value::Index<UInt8>{}:
    case Value::Index<UInt16>{}:
    case Value::Index<UInt32>{}:
    case Value::Index<UInt64>{}:
    case Value::Index<Decimal>{}:
    case Value::Index<Time>{}:
    case Value::Index<DateTime>{}:
    case Value::Index<Int128>{}:
    case Value::Index<UInt128>{}:
    case Value::Index<Bitmap>{}:
      return "bytea";
    case Value::Index<Int8Vec>{}:
    case Value::Index<UInt8Vec>{}:
    case Value::Index<UInt16Vec>{}:
    case Value::Index<UInt32Vec>{}:
    case Value::Index<UInt64Vec>{}:
    case Value::Index<Int128Vec>{}:
    case Value::Index<UInt128Vec>{}:
    case Value::Index<DecimalVec>{}:
    case Value::Index<TimeVec>{}:
    case Value::Index<DateTimeVec>{}:
      return "_bytea";
#endif
    default: return nullptr;
  }
}

struct SQLType {
  unsigned type;

  template <typename S>
  void print(S &s) const {
    const char *name = OIDs::name(type);
#if !ZdbPQ_USE_PGXS
    s << "pg_catalog.";
#endif
    if (isVec(type))
      s << (name + 1) << "[]";
    else
      s << name;
  }
  friend ZuPrintFn ZuPrintType(SQLType *);
};

template <typename T>
static constexpr auto sqlType = SQLType{Value::Index<T>{}};

InitResult Store::init(
    const ZfCf::AnyNode *cf, ZiMultiplex *mx, unsigned nShards,
    FailFn failFn)
{
  m_mx = mx;
  m_nShards = nShards;
  m_oids = OIDs{};
  m_failFn = ZuMv(failFn);

  bool replicated;

  try {
    StoreCf config;
    ZfCf::handler<StoreCf>(cf).update(config);
    const auto &tid = config.thread;
    auto sid = m_mx->sid(tid);
    if (!sid ||
	sid > m_mx->params().nThreads() ||
	sid == m_mx->rxThread() ||
	sid == m_mx->txThread())
      return ZeEXCEPT(Fatal, "ZdbPQ", ([tid = ZeString{tid}](auto &s, const auto &) {
	s << "Store::init() failed: invalid thread configuration \""
	  << tid << '"';
      }));
    m_sid = sid;
    m_connect = ZuMv(config.connect);
    replicated = config.replicated;
  } catch (const ZeException &e) {
    return ZeEXCEPT(Fatal, "ZdbPQ", ([e](auto &s) {
      s << "Store::init() failed: invalid configuration: " << e;
    }));
  }

  if (!m_storeTbls) m_storeTbls = new StoreTbls{};

  return InitData{.replicated = replicated};
}

void Store::final()
{
  m_size.set(0, 0);
  m_eventLoop.final();
  m_failFn = FailFn{};
  m_storeTbls->clean();
  m_storeTbls = nullptr;
}

void Store::start(StartFn fn)
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  m_mx->push([this, fn = ZuMv(fn)]() mutable {
    if (m_conn || m_failed) {
      fn(StartResult{ZeEXCEPT(Error, "ZdbPQ", "PostgreSQL store has not stopped")});
      return;
    }
    m_stopping = false;
    m_startState.reset();
    m_sizeBytes = 0;
    m_sizeOpening = 0;
    m_sizeDirty = m_sizeValid = false;
    m_startFn = ZuMv(fn);
    m_stopFn = StopFn{};
    m_eventLoop.init(m_mx, m_sid,
      [this, generation = ++m_loopGeneration](ZeException e) {
	loopFailed(generation, ZuMv(e));
      });
    auto e = start_();
    if (!!e) {
      start_failed(false, ZuMv(e));
      return;
    }
    m_loopSetup = true;
    m_eventLoop.start(
      ZiEvent::StartFn{
	this,
	[](Store *store, ZiEvent::StartResult result) {
	  if (ZuUnlikely(result.is<ZiEvent::Exception>())) {
	    store->start_failed(false, ZuMv(result).p<ZiEvent::Exception>());
	    return;
	  }
	  auto ok = store->m_eventLoop.addSocket(store->m_connFD,
	    ZiEvent::SocketSendFn{
	      store, [](Store *store, Zi::Socket) { store->send(); }},
	    ZiEvent::SocketRecvFn{
	      store, [](Store *store, Zi::Socket) { store->recv(); }});
	  if (ZuUnlikely(!ok)) {
	    store->start_failed(
	      true,
	      ZeEXCEPT(Fatal, "ZdbPQ", "ZiEventLoop::addSocket() failed"));
	    return;
	  }
	  store->m_loopSetup = false;
	  if (!store->m_terminal) store->getOIDs();
	}});
  }, m_sid);
}

static ZeString connError(PGconn *conn)
{
  ZeString error = PQerrorMessage(conn);
  error.chomp();
  return error;
}

static ZeException transportError(PGconn *conn, ZuCSpan operation)
{
  return ZeEXCEPT(Fatal, "ZdbPQ", ([operation, e = connError(conn)](auto &s) {
    s << operation << " failed: " << e;
  }));
}

void Store::loopFailed(uint64_t generation, ZeException e)
{
  if (m_mx->invoked(m_sid)) {
    if (generation != m_loopGeneration || m_terminal) return;
    if (m_loopSetup) {
      // Loop creation and socket registration also return a failure result.
      m_failed = true;
      if (!m_startError) m_startError = ZuMv(e);
      return;
    }
    if (!latchTerminal()) return;
    m_mx->push([store = ZmRef<Store>{this}, generation, e = ZuMv(e)]() mutable {
      store->drainFailed(generation, ZuMv(e));
    }, m_sid);
    return;
  }
  // An off-thread error comes from the scheduler wake. A run() here would
  // attempt the same wake again while it is still failing.
  m_mx->push([store = ZmRef<Store>{this}, generation, e = ZuMv(e)]() mutable {
    store->loopFailed_(generation, ZuMv(e));
  }, m_sid);
}

void Store::loopFailed_(uint64_t generation, ZeException e)
{
  ZmAssert(m_mx->invoked(m_sid));
  if (generation == m_loopGeneration && latchTerminal())
    drainFailed(generation, ZuMv(e));
}

bool Store::latchTerminal()
{
  ZmAssert(m_mx->invoked(m_sid));
  if (!m_conn || m_terminal || m_eventLoop.stopping()) return false;
  m_failed = m_terminal = true;
  m_sizeValid = false;
  return true;
}

void Store::terminalFailed(ZeException e)
{
  if (!latchTerminal()) return;
  // Leave the active libpq call and its request node before retiring queues.
  run([store = ZmRef<Store>{this}, generation = m_loopGeneration, e = ZuMv(e)]() mutable {
    store->drainFailed(generation, ZuMv(e));
  });
}

void Store::drainFailed(uint64_t generation, ZeException e)
{
  ZmAssert(m_mx->invoked(m_sid));
  if (generation != m_loopGeneration || !m_terminal) return;
  while (auto work = m_sent.shift())
    if (!work->data().is<Work::Start>()) failed(work, e);
  while (auto work = m_queue.shift())
    if (!work->data().is<Work::Start>()) failed(work, e);

  if (m_startFn) {
    start_failed(true, ZuMv(e));
    return;
  }
  if (m_failFn) m_failFn(ZuMv(e));
  if (m_stopFn) stop_();
}

static void notice_(void *this_, const PGresult *res) {
  static_cast<Store *>(this_)->notice(res);
}

void Store::notice(const PGresult *res) {
  ZeString msg = PQresultErrorMessage(res);

  msg.chomp();
  ZtREGEX("^NOTICE:\s+").s(msg, "");

  if (PQstatus(m_conn) != CONNECTION_OK) {
    auto e = connError(m_conn);
    auto event = ZeEXCEPT(Fatal, "ZdbPQ", ([msg = ZuMv(msg), e](auto &s, const auto &) {
      s << msg << " (" << e << ')';
    }));
    terminalFailed(ZuMv(event));
    return;
  }

  ZiLOG(Info, "ZdbPQ", ([msg = ZuMv(msg)](auto &s) { s << msg; }));
}

ZeException Store::start_()
{
  m_conn = PQconnectdb(m_connect);
  if (!m_conn || PQstatus(m_conn) != CONNECTION_OK)
    return transportError(m_conn, "PQconnectdb()");

  m_connFD = PQsocket(m_conn);

  if (PQsetnonblocking(m_conn, 1) != 0)
    return transportError(m_conn, "PQsetnonblocking()");

  if (PQenterPipelineMode(m_conn) != 1)
    return transportError(m_conn, "PQenterPipelineMode()");

  PQsetNoticeReceiver(m_conn, notice_, this);
  m_syncSRM = false;
  return {};
}

void Store::stop(StopFn fn)
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  run([this, fn = ZuMv(fn)]() mutable {
    if (!m_conn) {
      if (fn) fn(StopResult{});
      return;
    }
    m_stopFn = ZuMv(fn);
    m_stopping = true; // store-thread admission fence
    if (m_terminal) stop_();
    else enqueue(Work::Stop{});
  });
}

void Store::stop_()	// called after dequeuing Stop
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  if (!m_queue.count_() && !m_sent.count_()) stop_0();
}

void Store::stop_0()
{
  // send() and recv() can both observe the drained queue in one event turn.
  // Only one continuation may close the loop and release the stop callback.
  if (m_eventLoop.stopping()) return;
  m_eventLoop.stop(ZiEvent::StopFn{
    this,
    [](Store *store, ZiEvent::StopResult) {
      // The loop's last wake can queue a notification behind this callback.
      store->m_mx->push([store]() {
	store->stop_1();
	StopFn stopFn = ZuMv(store->m_stopFn);
	if (stopFn) stopFn(StopResult{});
      }, store->m_sid);
    }});
}

void Store::stop_1()
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  StoreTbls::CIter iter{*m_storeTbls};
  while (auto table = iter()) table->connectionClosed();

  // close PG connection
  if (m_conn) {
    PQfinish(m_conn);
    m_conn = nullptr;
    m_connFD = -1;
  }
  m_stopping = true;
  m_failed = m_terminal = false;
}

void Store::wake()
{
  m_eventLoop.run([this]() { run_(); });
}

static bool isSync(Work::Queue::Node *work)
{
  if (!work) return false;
  const auto &task = work->data();
  return task.is<Work::TblQuery>() ? task.p<Work::TblQuery>().sync : false;
}

static bool mayWrite(const Work::Task &task)
{
  if (!task.is<Work::TblQuery>()) return task.is<Work::Start>();
  const auto &query = task.p<Work::TblQuery>().query;
  return query.is<Work::Open>() || query.is<Work::Write>();
}

static bool isSRM(Work::Queue::Node *work)
{
  if (!work) return false;
  const auto &task = work->data();
  return task.is<Work::TblQuery>() ? task.p<Work::TblQuery>().srm : false;
}

void Store::run_()
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  send();
  recv();
}

// simulate connection failure, for testing purposes only
void Store::disconnect()
{
  m_eventLoop.disconnect(m_connFD);
  m_connFD = -1;
}

void Store::recv()
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  if (m_eventLoop.stopping() || m_terminal || !m_conn) return;
  bool stop = false;

  bool consumed;
  do {
    consumed = false;
    if (!PQconsumeInput(m_conn)) {
      terminalFailed(transportError(m_conn, "PQconsumeInput()"));
      return;
    }
    if (m_terminal) return;
    if (!PQisBusy(m_conn)) {
      PGresult *res = PQgetResult(m_conn);
      while (res && !m_terminal) {
	consumed = true;
	if (auto pending = m_sent.headNode())
	  switch (PQresultStatus(res)) { // ExecStatusType
	    case PGRES_COMMAND_OK: {
	      const auto &task = pending->data();
	      if (task.is<Work::TblQuery>() &&
		  task.p<Work::TblQuery>().query.is<Work::Write>())
		rcvd(pending, res);
	    } break;
	    case PGRES_TUPLES_OK: // query succeeded - 0..N tuples
	      rcvd(pending, res);
	      break;
	    case PGRES_SINGLE_TUPLE: // query succeeded - 1 of N tuples
	      rcvd(pending, res);
	      break;
	    case PGRES_PIPELINE_SYNC: // pipeline sync
	      if (m_syncSRM) { m_syncSRM = false; setSRM(); }
	      break;
	    case PGRES_EMPTY_QUERY:
	    case PGRES_BAD_RESPONSE:
	    case PGRES_NONFATAL_ERROR:
	    case PGRES_FATAL_ERROR:
	    case PGRES_PIPELINE_ABORTED: {
	      ZeString message{PQresultErrorMessage(res)};
	      message.chomp();
	      if (!message) message = PQresStatus(PQresultStatus(res));
	      auto e = ZeEXCEPT(Fatal, "ZdbPQ", ([message = ZuMv(message)](auto &s) {
		s << "PostgreSQL query failed: " << message;
	      }));
	      if (PQstatus(m_conn) != CONNECTION_OK)
		terminalFailed(ZuMv(e));
	      else
		failed(pending, ZuMv(e));
	    } break;
	    default: // ignore everything else
	      break;
	  }
	PQclear(res);
	res = nullptr;
	if (m_terminal || m_eventLoop.stopping()) return;
	if (PQisBusy(m_conn)) goto done; // nothing more to read (for now)
	res = PQgetResult(m_conn);
      }
      if (m_terminal) {
	if (res) PQclear(res);
	return;
      }
      if (!res) { // PQgetResult() returned nullptr, i.e. query completed
	if (auto pending = m_sent.headNode()) {
	  rcvd(pending, nullptr);
	  bool syncing = isSync(pending);
	  m_sent.shift();
	  if (m_terminal || m_eventLoop.stopping()) return;
	  stop = m_stopFn && !m_queue.count_() && !m_sent.count_();
	  if (!stop && isSRM(m_sent.headNode())) {
	    if (syncing)
	      m_syncSRM = true;
	    else
	      setSRM();
	  }
	}
      }
    }
  } while (consumed);

done:
  publishSize();
  if (stop) stop_0();
  else if (m_failed && m_queue.count_()) send();
}

void Store::rcvd(Work::Queue::Node *work, PGresult *res)
{
  /* ZiLOG(Debug, "ZdbPQ", ([res, n = (res ? int(PQntuples(res)) : 0)](auto &s) {
    s << "res=" << ZuBoxPtr(res).hex() << " n=" << n;
  })); */

  using namespace Work;

  switch (work->data().type()) {
    case Task::Index<Start>{}:
      start_rcvd(res);
      break;
    case Task::Index<TblQuery>{}: {
      auto &tblQuery = work->data().p<TblQuery>();
      switch (tblQuery.query.type()) {
	case Query::Index<Open>{}:
	  tblQuery.tbl->open_rcvd(res);
	  break;
	case Query::Index<Count>{}:
	  tblQuery.tbl->count_rcvd(tblQuery.query.p<Count>(), res);
	  break;
	case Query::Index<Select>{}:
	  tblQuery.tbl->select_rcvd(tblQuery.query.p<Select>(), res);
	  break;
	case Query::Index<Find>{}:
	  tblQuery.tbl->find_rcvd(tblQuery.query.p<Find>(), res);
	  break;
	case Query::Index<Recover>{}:
	  tblQuery.tbl->recover_rcvd(tblQuery.query.p<Recover>(), res);
	  break;
	case Query::Index<Write>{}:
	  tblQuery.tbl->write_rcvd(tblQuery.query.p<Write>(), res);
	  break;
      }
    } break;
  }
}

void Store::failed(Work::Queue::Node *work, ZeException e)
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  using namespace Work;

  bool first = !m_failed;
  m_failed = true;
  switch (work->data().type()) {
    case Task::Index<Start>{}:
      start_failed(true, ZuMv(e));
      return;
    case Task::Index<TblQuery>{}: {
      auto &tblQuery = work->data().p<TblQuery>();
      switch (tblQuery.query.type()) {
	case Query::Index<Open>{}:
	  tblQuery.tbl->open_failed(ZuMv(e));
	  return;
	case Query::Index<Count>{}:
	  tblQuery.tbl->count_failed(tblQuery.query.p<Count>(), e);
	  break;
	case Query::Index<Select>{}:
	  tblQuery.tbl->select_failed(tblQuery.query.p<Select>(), e);
	  break;
	case Query::Index<Find>{}:
	  tblQuery.tbl->find_failed(tblQuery.query.p<Find>(), e);
	  break;
	case Query::Index<Recover>{}:
	  tblQuery.tbl->recover_failed(tblQuery.query.p<Recover>(), e);
	  break;
	case Query::Index<Write>{}:
	  tblQuery.tbl->write_failed(tblQuery.query.p<Write>(), ZuMv(e));
	  return;
      }
    } break;
    default: return;
  }
  if (first && m_failFn) m_failFn(ZuMv(e));
}

// send() is called after every enqueue to prevent starvation; sequence is:
// wake(), enqueue(), dequeue(), send() (possible pushback), ZiEventLoop wait

// to match results to requests, each result is matched to the head request
// on the sent request list, which is removed when the last tuple has
// been received

void Store::send()
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  if (m_eventLoop.stopping() || m_terminal || !m_conn) return;
  int sendState = SendState::Unsent;

  using namespace Work;

  // the queue includes queries and non-query tasks such as Start, Stop
  while (auto work = m_queue.shift()) {
    if (m_failed && mayWrite(work->data())) {
      failed(work, ZeEXCEPT(Error, "ZdbPQ", "PostgreSQL store has failed"));
      continue;
    }
    switch (work->data().type()) {
      case Task::Index<Start>{}:
	sendState = start_send();
	break;
      case Task::Index<Stop>{}:
	stop_();
	return;
      case Task::Index<TblQuery>{}: {
	auto &tblQuery = work->data().p<TblQuery>();
	switch (tblQuery.query.type()) {
	  case Query::Index<Open>{}:
	    sendState = tblQuery.tbl->open_send();
	    break;
	  case Query::Index<Count>{}:
	    sendState = tblQuery.tbl->count_send(tblQuery.query.p<Count>());
	    break;
	  case Query::Index<Select>{}:
	    sendState = tblQuery.tbl->select_send(tblQuery.query.p<Select>());
	    break;
	  case Query::Index<Find>{}:
	    sendState = tblQuery.tbl->find_send(tblQuery.query.p<Find>());
	    break;
	  case Query::Index<Recover>{}:
	    sendState = tblQuery.tbl->recover_send(tblQuery.query.p<Recover>());
	    break;
	  case Query::Index<Write>{}:
	    sendState = tblQuery.tbl->write_send(tblQuery.query.p<Write>());
	    break;
	}
      } break;
    }
    if (m_terminal ||
	(sendState == SendState::Again && PQstatus(m_conn) != CONNECTION_OK)) {
      // Make the current request visible to the deferred terminal drain.
      if (sendState >= SendState::Sent) m_sent.pushNode(ZuMv(work).release());
      else if (sendState == SendState::Again) m_queue.unshiftNode(ZuMv(work).release());
      if (!m_terminal)
	terminalFailed(transportError(m_conn, "PostgreSQL query send"));
      return;
    }
    if (m_eventLoop.stopping()) return;
    if (sendState != SendState::Unsent) {
      if (sendState != SendState::Again) {
	if (!m_sent.count_() && isSRM(work)) setSRM();
	m_sent.pushNode(ZuMv(work).release());
      } else
	m_queue.unshiftNode(ZuMv(work).release());
      break;
    }
  }

  if (m_terminal) return;
  // server-side flush or sync as required by the last sent query
  switch (sendState) {
    case SendState::Flush:
      if (PQsendFlushRequest(m_conn) != 1) {
	terminalFailed(transportError(m_conn, "PQsendFlushRequest()"));
	return;
      }
      break;
    case SendState::Sync:
      if (PQpipelineSync(m_conn) != 1) {
	terminalFailed(transportError(m_conn, "PQpipelineSync()"));
	return;
      }
      break;
  }

  // client-side flush unless already performed by PQpipelineSync()
  if (!m_terminal && sendState != SendState::Sync) {
    // ... PQflush() regardless, to ensure client-side send buffer drainage
    // and correct write-readiness signalling through ZiEventLoop
    if (PQflush(m_conn) < 0) {
      terminalFailed(transportError(m_conn, "PQflush()"));
      return;
    }
  }
}

void Store::start_enqueue()
{
  using namespace Work;

  enqueue(Task{Start{}});
}

int Store::start_send()
{
  switch (m_startState.phase()) {
    case StartState::GetOIDs:		return getOIDs_send();
    case StartState::MkSchema:		return mkSchema_send();
    case StartState::MkTblMeta:		return mkTblMeta_send();
    case StartState::SetNShards:	return setNShards_send();
    case StartState::GetNShards:	return getNShards_send();
    case StartState::MkTblMRD:		return mkTblMRD_send();
    case StartState::Size:		return size_send();
  }
  return SendState::Unsent;
}

void Store::start_rcvd(PGresult *res)
{
  switch (m_startState.phase()) {
    case StartState::GetOIDs:	getOIDs_rcvd(res); break;
    case StartState::MkSchema:	mkSchema_rcvd(res); break;
    case StartState::MkTblMeta:	mkTblMeta_rcvd(res); break;
    case StartState::SetNShards:	setNShards_rcvd(res); break;
    case StartState::GetNShards:	getNShards_rcvd(res); break;
    case StartState::MkTblMRD:	mkTblMRD_rcvd(res); break;
    case StartState::Size:	size_rcvd(res); break;
  }
}

void Store::start_failed(bool running, ZeException e)
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  if (m_startState.phase() == StartState::Started) return;
  m_failed = true;
  m_stopping = true;
  m_sizeValid = false;
  m_loopSetup = false;
  m_startState.phase(StartState::Started);
  m_startState.setFailed();

  if (running) {
    m_eventLoop.stop(
      [store = this, e = ZuMv(e)](ZiEvent::StopResult) mutable {
	store->m_mx->push([store, e = ZuMv(e)]() mutable {
	  store->start_failed_(ZuMv(e));
	}, store->m_sid);
      });
    return;
  }

  start_failed_(ZuMv(e));
}

void Store::start_failed_(ZeException e)
{
  m_queue.clean();
  m_sent.clean();
  stop_1();

  if (!!m_startError) e = ZuMv(m_startError);
  auto startFn = ZuMv(m_startFn);
  if (startFn) startFn(StartResult{ZuMv(e)});
}

void Store::started()
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  m_startState.phase(StartState::Started);

  auto startFn = ZuMv(m_startFn);

  m_startFn = StartFn{};

  startFn(StartResult{});
}

void Store::getOIDs()
{
  m_startState.phase(StartState::GetOIDs);
  m_oids.init(Value::Index<String>{}, 25);	// TEXTOID
  start_enqueue();
}
int Store::getOIDs_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_startState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  unsigned type = m_startState.type() + 1;
  // skip re-querying previously resolved OIDs
skip:
  auto name = m_oids.name(type);
  if (!name) {
    auto e = ZeEXCEPT(Fatal, "ZdbPQ",
      ([type](auto &s, const auto &) {
	s << "OID name for type index " << type
	  << " is null - check OIDs::name()";
      }));
    start_failed(true, ZuMv(e));
    return SendState::Unsent;
  }
  if (auto oid = m_oids.oid(name)) {
    m_oids.init(type, oid);
    m_startState.incType();
    if (++type >= Value::N) {
      // all OIDs resolved
      mkSchema();
      return SendState::Unsent;
    }
    goto skip;
  }

  Tuple params = { Value{String(name)} };
#if ZdbPQ_USE_PGXS
  constexpr char query[] =
    "SELECT oid FROM pg_catalog.pg_type WHERE typname = $1::pg_catalog.text";
#else
  constexpr char query[] =
    "SELECT oid FROM pg_catalog.pg_type WHERE typname = $1::pg_catalog.text "
    "AND typnamespace = 'pg_catalog'::pg_catalog.regnamespace";
#endif
  return sendQuery<SendState::Flush>(query, params);
}
void Store::getOIDs_rcvd(PGresult *res)
{
  unsigned type = m_startState.type() + 1;

  /* ZiLOG(Debug, "ZdbPQ", ([type](auto &s) {
    s << "type=" << type << " Value::N=" << Value::N;
  })); */

  if (!res) {
    if (m_startState.failed()) {
      // OID resolution failed
      auto e = ZeEXCEPT(Fatal, "ZdbPQ",
	([type = ZeString{m_oids.name(type)}](auto &s, const auto &) {
	  s << "failed to resolve OID for \"" << type << '"';
	}));
      start_failed(true, ZuMv(e));
    } else if (type + 1 >= Value::N) {
      // all OIDs resolved
      mkSchema();
    } else {
      // resolve next OID
      m_startState.incType();
      start_enqueue();
    }
    return;
  }

  if (PQntuples(res) != 1 ||
      PQnfields(res) != 1 ||
      PQgetlength(res, 0, 0) != 4) {
    // invalid query result
    m_startState.setFailed();
    return;
  }

  auto oid = uint32_t(reinterpret_cast<UInt32 *>(PQgetvalue(res, 0, 0))->v);

  /* ZiLOG(Debug, "ZdbPQ", ([type, name = ZeString{m_oids.name(type)}, oid](auto &s) {
    s << "type=" << type << " name=" << name << " oid=" << oid;
  })); */

  m_oids.init(type, oid);
}

void Store::mkSchema()
{
#if ZdbPQ_USE_PGXS
  m_startState.phase(StartState::MkSchema);
  start_enqueue();
#else
  mkTblMeta();
#endif
}
int Store::mkSchema_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_startState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  return sendQuery<SendState::Sync>(
    "CREATE SCHEMA IF NOT EXISTS \"zdb\"", Tuple{});
}
void Store::mkSchema_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_startState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!res) mkTblMeta();
}

#if !ZdbPQ_USE_PGXS
// Advisory lock for portable bootstrap, scoped to the current database.
static constexpr char bootstrapBegin[] =
  "DO $zdb$ BEGIN PERFORM pg_catalog.pg_advisory_xact_lock(2053399040, 1); ";

enum { StorageVersion = 1 };

// Layout validation also distinguishes a missing relation (no result row) from
// an existing relation with an incompatible layout (false).
static SQLString layoutQuery(
  ZuCSpan relation, ZuCSpan columns, ZuCSpan primaryKey)
{
  SQLString query;
  query << "SELECT c.relkind = 'r' AND ("
    "SELECT pg_catalog.array_agg(a.attname::pg_catalog.text || ':' || "
      "t.typname::pg_catalog.text ORDER BY a.attnum) "
    "FROM pg_catalog.pg_attribute a "
    "JOIN pg_catalog.pg_type t ON t.oid = a.atttypid "
      "AND t.typnamespace = 'pg_catalog'::pg_catalog.regnamespace "
    "WHERE a.attrelid = c.oid AND a.attnum > 0 AND NOT a.attisdropped "
      "AND a.attnotnull) = '" << columns << "'::pg_catalog.text[] "
    "AND (SELECT pg_catalog.count(*) FROM pg_catalog.pg_attribute a "
      "WHERE a.attrelid = c.oid AND a.attnum > 0 AND NOT a.attisdropped) = "
      "pg_catalog.cardinality('" << columns << "'::pg_catalog.text[]) "
    "AND EXISTS (SELECT 1 FROM pg_catalog.pg_constraint p "
      "WHERE p.conrelid = c.oid AND p.contype = 'p' AND NOT p.condeferrable "
        "AND p.conkey = '" << primaryKey << "'::pg_catalog.int2[]) "
    "FROM pg_catalog.pg_class c WHERE c.oid = pg_catalog.to_regclass('"
    << relation << "')";
  return query;
}

static bool validLayout(PGresult *res)
{
  return PQntuples(res) == 1 && PQnfields(res) == 1 &&
    PQgetlength(res, 0, 0) == 1 && *PQgetvalue(res, 0, 0);
}
#endif

void Store::mkTblMeta()
{
  m_startState.phase(StartState::MkTblMeta);
  start_enqueue();
}
int Store::mkTblMeta_send()
{
#if ZdbPQ_USE_PGXS
  SQLString query;
  query << "CREATE TABLE IF NOT EXISTS \"zdb\".\"meta\" ("
    "\"id\" " << sqlType<String> << " NOT NULL PRIMARY KEY, "
    "\"value\" " << sqlType<UInt32> << " NOT NULL)";
  return sendQuery<SendState::Sync>(query, Tuple{});
#else
  // Publish the table and both metadata rows in one transaction. Serialize
  // concurrent initializers using a lock scoped to this database and statement.
  SQLString query;
  query << bootstrapBegin
    << "IF pg_catalog.to_regclass('zdb.meta') IS NULL THEN "
      "CREATE SCHEMA IF NOT EXISTS \"zdb\"; "
      "IF pg_catalog.to_regclass('zdb.mrd') IS NOT NULL THEN "
        "RAISE EXCEPTION 'missing zdb.meta for an existing zdb.mrd'; "
      "END IF; "
      "CREATE TABLE \"zdb\".\"meta\" ("
        "\"id\" " << sqlType<String> << " NOT NULL PRIMARY KEY, "
        "\"value\" " << sqlType<UInt32> << " NOT NULL); "
      "INSERT INTO \"zdb\".\"meta\" (\"id\", \"value\") "
        "VALUES ('storageVersion', pg_catalog.int4send(" << int(StorageVersion)
        << ")), ('nShards', pg_catalog.int4send(" << m_nShards << ")); "
    "END IF; "
    "END $zdb$";
  return sendQuery<SendState::Sync>(query, Tuple{});
#endif
}
void Store::mkTblMeta_rcvd(PGresult *res)
{
  if (!res) setNShards();
}

void Store::setNShards()
{
  m_startState.phase(StartState::SetNShards);
  start_enqueue();
}
int Store::setNShards_send()
{
#if ZdbPQ_USE_PGXS
  SQLString query;
  query << "INSERT INTO \"zdb\".\"meta\" (\"id\", \"value\") "
    "VALUES ('nShards', $1::" << sqlType<UInt32> << ") "
    "ON CONFLICT (\"id\") DO NOTHING";
  return sendQuery<SendState::Sync>(query, Tuple{Value{UInt32{m_nShards}}});
#else
  return sendQuery<SendState::Sync>(
    layoutQuery("zdb.meta", "{id:text,value:bytea}", "{1}"), Tuple{});
#endif
}
void Store::setNShards_rcvd(PGresult *res)
{
#if !ZdbPQ_USE_PGXS
  if (res && !validLayout(res)) {
    start_failed(true, ZeEXCEPT(Fatal, "ZdbPQ", ([](auto &s) {
      s << "incompatible portable metadata layout in zdb.meta";
    })));
    return;
  }
#endif
  if (!res) getNShards();
}

void Store::getNShards()
{
  m_startState.phase(StartState::GetNShards);
  m_storedNShards = 0;
  start_enqueue();
}
int Store::getNShards_send()
{
  return sendQuery<SendState::Sync>(
#if ZdbPQ_USE_PGXS
    "SELECT \"value\" FROM \"zdb\".\"meta\" WHERE \"id\" = 'nShards'",
#else
    "SELECT (SELECT \"value\" FROM \"zdb\".\"meta\" WHERE \"id\" = 'nShards'), "
      "(SELECT \"value\" FROM \"zdb\".\"meta\" WHERE \"id\" = 'storageVersion')",
#endif
    Tuple{});
}
void Store::getNShards_rcvd(PGresult *res)
{
  if (!res) {
    if (m_startState.failed()) {
      auto e = ZeEXCEPT(Fatal, "ZdbPQ", ([
	nShards = m_nShards, storedNShards = m_storedNShards
      ](auto &s, const auto &) {
	s << "configured shard count " << nShards
	  << " differs from stored shard count " << storedNShards;
      }));
      start_failed(true, ZuMv(e));
    } else
      mkTblMRD();
    return;
  }
#if ZdbPQ_USE_PGXS
  if (PQntuples(res) != 1 || PQnfields(res) != 1 ||
      PQgetlength(res, 0, 0) != sizeof(UInt32)) {
#else
  if (PQntuples(res) != 1 || PQnfields(res) != 2 ||
      PQgetlength(res, 0, 1) != sizeof(UInt32) ||
      uint32_t(reinterpret_cast<const UInt32 *>(PQgetvalue(res, 0, 1))->v) != StorageVersion) {
    start_failed(true, ZeEXCEPT(Fatal, "ZdbPQ", ([](auto &s) {
      s << "missing or unsupported storageVersion in zdb.meta";
    })));
    return;
  }
  if (PQgetlength(res, 0, 0) != sizeof(UInt32)) {
#endif
    m_startState.setFailed();
    return;
  }
  m_storedNShards =
    uint32_t(reinterpret_cast<UInt32 *>(PQgetvalue(res, 0, 0))->v);
  if (m_storedNShards != m_nShards) m_startState.setFailed();
}

void Store::mkTblMRD()
{
  m_startState.phase(StartState::MkTblMRD);
  start_enqueue();
}
int Store::mkTblMRD_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_startState.v](auto &s) { s << ZuBoxed(v).hex(); }));

#if !ZdbPQ_USE_PGXS
  if (!m_startState.create())
    return sendQuery<SendState::Sync>(
      layoutQuery("zdb.mrd", "{tbl:text,shard:bytea,un:bytea,sn:bytea}", "{1,2}"),
      Tuple{});
#endif
  SQLString query;
#if !ZdbPQ_USE_PGXS
  query << bootstrapBegin;
#endif
  query << "CREATE TABLE IF NOT EXISTS \"zdb\".\"mrd\" ("
    "\"tbl\" " << sqlType<String> << " NOT NULL, "
    "\"shard\" " << sqlType<UInt8> << " NOT NULL, "
    "\"un\" " << sqlType<UInt64> << " NOT NULL, "
    "\"sn\" " << sqlType<UInt128> << " NOT NULL, "
    "PRIMARY KEY (\"tbl\", \"shard\"))";
#if !ZdbPQ_USE_PGXS
  query << "; END $zdb$";
#endif
  return sendQuery<SendState::Sync>(query, Tuple{});
}
void Store::mkTblMRD_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_startState.v](auto &s) { s << ZuBoxed(v).hex(); }));

#if !ZdbPQ_USE_PGXS
  if (m_startState.create()) {
    if (!res) {
      m_startState.clrCreate();
      start_enqueue();
    }
    return;
  }
  if (res) {
    if (!PQntuples(res)) {
      m_startState.setFailed();	// missing, create on query completion
    } else if (!validLayout(res)) {
      start_failed(true, ZeEXCEPT(Fatal, "ZdbPQ", ([](auto &s) {
	s << "incompatible portable recovery layout in zdb.mrd";
      })));
    }
    return;
  }
  if (m_startState.failed()) {
    m_startState.clrFailed();
    m_startState.setCreate();
    start_enqueue();
    return;
  }
#endif
  if (!res) {
    m_startState.phase(StartState::Size);
    start_enqueue();
  }
}

int Store::size_send()
{
  return sendQuery<SendState::Sync>(
    "SELECT pg_catalog.pg_total_relation_size('zdb.meta'::regclass) + "
    "pg_catalog.pg_total_relation_size('zdb.mrd'::regclass)", Tuple{});
}

bool Store::loadSize(PGresult *res, uint64_t &bytes)
{
  constexpr Oid Int8OID = 20;
  if (PQntuples(res) != 1 || PQnfields(res) != 1 ||
      PQftype(res, 0) != Int8OID || PQfformat(res, 0) != 1 ||
      PQgetisnull(res, 0, 0) || PQgetlength(res, 0, 0) != sizeof(Int64))
    return false;
  auto value = int64_t(reinterpret_cast<const Int64 *>(PQgetvalue(res, 0, 0))->v);
  if (value < 0) return false;
  bytes = uint64_t(value);
  return true;
}

void Store::size_rcvd(PGresult *res)
{
  if (res) {
    if (!m_sizeValid && loadSize(res, m_sizeBytes)) {
      m_sizeValid = true;
      return;
    }
  } else if (m_sizeValid) {
    // A restart must preserve the previous complete table observation
    // until the next opening batch has measured its tables.
    if (!m_storeTbls->count_()) {
      m_sizeDirty = true;
      publishSize();
    }
    started();
    return;
  }
  start_failed(true,
    ZeEXCEPT(Fatal, "ZdbPQ", "Invalid PostgreSQL metadata size result"));
}

void Store::sizeChanged(uint64_t removed, uint64_t added)
{
  m_sizeBytes = m_sizeBytes - removed + added;
  m_sizeDirty = true;
}

void Store::publishSize()
{
  if (!m_sizeDirty || !m_sizeValid || m_sizeOpening) return;
  if (auto time = Zm::monotonicNS()) {
    m_size.set(m_sizeBytes, time);
    m_sizeDirty = false;
  }
}

void Store::open(
  bool internal,
  IDString id,
  ZfVFieldSpan fields, ZfVKeyFieldSpan keyFields,
  Schema schema,
  IOBufAllocFn bufAllocFn, OpenFn openFn)
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  run([
    this, internal, id = ZuMv(id),
    fields = ZuMv(fields), keyFields = ZuMv(keyFields),
    schema, bufAllocFn = ZuMv(bufAllocFn), openFn = ZuMv(openFn)
  ]() mutable {
    if (m_failed || stopping() || m_startFn) {
      openFn(OpenResult{ZeEXCEPT(Error, "ZdbPQ",
	  ([id = ZuMv(id)](auto &s, const auto &) {
	    s << "open(" << id << ") failed - store unavailable";
	  }))});
      return;
    }
    if (auto storeTbl =
        m_storeTbls->find(ZuTuple<bool, ZuCSpan>{internal, id})) {
      if (!storeTbl->canOpen()) {
	openFn(OpenResult{ZeEXCEPT(Error, "ZdbPQ",
	    ([id = ZuMv(id)](auto &s, const auto &) {
	      s << "open(" << id << ") failed - already open";
	    }))});
	return;
      }
      storeTbl->schema(schema);
      storeTbl->bufAllocFn(ZuMv(bufAllocFn));
      storeTbl->open(ZuMv(openFn));
      return;
    }
    auto storeTbl = new StoreTbls::Node{
      this, internal, ZuMv(id), m_nShards,
      ZuMv(fields), ZuMv(keyFields), schema, ZuMv(bufAllocFn)};
    m_storeTbls->addNode(storeTbl);
    storeTbl->open(ZuMv(openFn));
  });
}

void Store::enqueue(Work::Task task)
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  m_queue.push(ZuMv(task));
  wake();
}

// resolve Value union discriminator from flatbuffers reflection data
static unsigned resolveType(R::FieldView fbField, const ZfVField *field)
{
  if (!fbField) return 0;
  unsigned type = 0;
  auto ftype = field->type;
  switch (R::type(fbField).get<R::ZfField(Type, baseType)>()) {
    case R::BaseType::String:
      if (ftype->code == ZfFieldTC::CString ||
	  ftype->code == ZfFieldTC::String)
	type = Value::Index<String>{};
      break;
    case R::BaseType::Bool:
      if (ftype->code == ZfFieldTC::Bool)
	type = Value::Index<Bool>{};
      break;
    case R::BaseType::Byte:
      if (ftype->code == ZfFieldTC::Int8)
	type = Value::Index<Int8>{};
      break;
    case R::BaseType::UByte:
      if (ftype->code == ZfFieldTC::UInt8)
	type = Value::Index<UInt8>{};
      break;
    case R::BaseType::Short:
      if (ftype->code == ZfFieldTC::Int16)
	type = Value::Index<Int16>{};
      break;
    case R::BaseType::UShort:
      if (ftype->code == ZfFieldTC::UInt16)
	type = Value::Index<UInt16>{};
      break;
    case R::BaseType::Int:
      if (ftype->code == ZfFieldTC::Int32)
	type = Value::Index<Int32>{};
      break;
    case R::BaseType::UInt:
      if (ftype->code == ZfFieldTC::UInt32)
	type = Value::Index<UInt32>{};
      break;
    case R::BaseType::Long:
      if (ftype->code == ZfFieldTC::Int64)
	type = Value::Index<Int64>{};
      break;
    case R::BaseType::ULong:
      if (ftype->code == ZfFieldTC::UInt64)
	type = Value::Index<UInt64>{};
      break;
    case R::BaseType::Float:
    case R::BaseType::Double:
      if (ftype->code == ZfFieldTC::Float)
	type = Value::Index<Float>{};
      break;
    case R::BaseType::Obj: {
      switch (ftype->code) {
	case ZfFieldTC::Int128:
	  type = Value::Index<Int128>{};
	  break;
	case ZfFieldTC::UInt128:
	  type = Value::Index<UInt128>{};
	  break;
	case ZfFieldTC::Decimal:
	  type = Value::Index<Decimal>{};
	  break;
	case ZfFieldTC::Time:
	  type = Value::Index<Time>{};
	  break;
	case ZfFieldTC::DateTime:
	  type = Value::Index<DateTime>{};
	  break;
	case ZfFieldTC::UDT:
	  if (ftype->info.udt->id == "Bitmap") type = Value::Index<Bitmap>{};
	  break;
      }
    } break;
    case R::BaseType::Union:
      if (ftype->code == ZfFieldTC::UDT && ftype->info.udt->id == "IP")
	type = Value::Index<IP>{};
      break;
    case R::BaseType::Vector:
      switch (R::type(fbField).get<R::ZfField(Type, element)>()) {
	default: break;
	case R::BaseType::String:
	  if (ftype->code == ZfFieldTC::CStringVec || ftype->code == ZfFieldTC::StringVec)
	    type = Value::Index<StringVec>{};
	  break;
	case R::BaseType::Byte:
	  if (ftype->code == ZfFieldTC::Int8Vec)
	    type = Value::Index<Int8Vec>{};
	  break;
	case R::BaseType::UByte:
	  if (ftype->code == ZfFieldTC::Bytes)
	    type = Value::Index<Bytes>{};
	  else if (ftype->code == ZfFieldTC::UInt8Vec)
	    type = Value::Index<UInt8Vec>{};
	  break;
	case R::BaseType::Short:
	  if (ftype->code == ZfFieldTC::Int16Vec)
	    type = Value::Index<Int16Vec>{};
	  break;
	case R::BaseType::UShort:
	  if (ftype->code == ZfFieldTC::UInt16Vec)
	    type = Value::Index<UInt16Vec>{};
	  break;
	case R::BaseType::Int:
	  if (ftype->code == ZfFieldTC::Int32Vec)
	    type = Value::Index<Int32Vec>{};
	  break;
	case R::BaseType::UInt:
	  if (ftype->code == ZfFieldTC::UInt32Vec)
	    type = Value::Index<UInt32Vec>{};
	  break;
	case R::BaseType::Long:
	  if (ftype->code == ZfFieldTC::Int64Vec)
	    type = Value::Index<Int64Vec>{};
	  break;
	case R::BaseType::ULong:
	  if (ftype->code == ZfFieldTC::UInt64Vec)
	    type = Value::Index<UInt64Vec>{};
	  break;
	case R::BaseType::Float:
	case R::BaseType::Double:
	  if (ftype->code == ZfFieldTC::FloatVec)
	    type = Value::Index<FloatVec>{};
	  break;
	case R::BaseType::Obj:
	  switch (ftype->code) {
	    case ZfFieldTC::BytesVec:
	      type = Value::Index<BytesVec>{};
	      break;
	    case ZfFieldTC::Int128Vec:
	      type = Value::Index<Int128Vec>{};
	      break;
	    case ZfFieldTC::UInt128Vec:
	      type = Value::Index<UInt128Vec>{};
	      break;
	    case ZfFieldTC::DecimalVec:
	      type = Value::Index<DecimalVec>{};
	      break;
	    case ZfFieldTC::TimeVec:
	      type = Value::Index<TimeVec>{};
	      break;
	    case ZfFieldTC::DateTimeVec:
	      type = Value::Index<DateTimeVec>{};
	      break;
	  }
	  break;
      }
      break;
    default:
      break;
  }
  return type;
}

StoreTbl::StoreTbl(
  Store *store, bool internal, IDString id, unsigned nShards,
  ZfVFieldSpan fields, ZfVKeyFieldSpan keyFields,
  Schema schema, IOBufAllocFn bufAllocFn
) :
  m_store{store}, m_id{ZuMv(id)},
  m_bufAllocFn{ZuMv(bufAllocFn)}, m_internal{internal}
{
  ZtCase::camelSnake(m_id, [this](ZuCSpan id) { m_id_ = id; });
  char ns = m_internal ? 'i' : 'a';
  m_stmtID << ns << m_id_;
  m_relation << '"' << (m_internal ? "zdb" : "public")
    << "\".\"" << m_id_ << '"';
  unsigned n = fields.length();
  m_xFields.size(n);
  {
    unsigned j = 0;
    for (unsigned i = 0; i < n; i++)
      if (fields[i]->props & ZfVFieldProp::Mutable()) j++;
    j += keyFields[0].length();
    m_xUpdFields.size(j);
  }
  for (unsigned i = 0; i < n; i++)
    ZtCase::camelSnake(fields[i]->id,
      [this, fields, schema, i](ZuCSpan id) {
	auto type = resolveType(schema.field(fields[i]->id), fields[i]);
	m_xFields.push(XField{{}, IDString{id}, fields[i], type});
	if (type == Value::Index<String>{} ||
	    type == Value::Index<Bytes>{} ||
	    type == Value::Index<IP>{} || isVar(type))
	  ++m_xOffsets;
	if (fields[i]->props & ZfVFieldProp::Mutable()) {
	  m_xUpdFields.push(XFieldIx(i));
	}
	m_fieldMap.add(m_xFields[i].id_, i);
      });
  n = keyFields.length();
  m_xKeys.size(n);
  for (unsigned i = 0; i < n; i++) {
    unsigned m = keyFields[i].length();
    auto xKey = new (m_xKeys.push()) XKey{};
    xKey->fields.size(m);
    unsigned k = 0; // number of descending fields in key
    for (unsigned j = 0; j < m; j++) {
      auto field = keyFields[i][j];
      if (field->group & (uint64_t(1)<<i)) xKey->group = j + 1;
      bool descend = field->descend & (uint64_t(1)<<i);
      k += descend;
      ZtCase::camelSnake(field->id, [this, xKey, i, descend](ZuCSpan id) {
	auto field = m_fieldMap.findVal(id);
	ZmAssert(!ZuNull(field));
	xKey->fields.push(XKeyField{XFieldIx(field), uint8_t(descend)});
	auto type = m_xFields[field].type;
	if (type == Value::Index<String>{} ||
	    type == Value::Index<Bytes>{} ||
	    type == Value::Index<IP>{} || isVar(type))
	  ++xKey->offsets;
	if (!i) m_xUpdFields.push(XFieldIx(field));
      });
    }
    xKey->descending = k;
    xKey->direction = !k ? XKey::Ascending : k == m ? XKey::Descending : XKey::Mixed;
    if (xKey->direction == XKey::Mixed)
      for (unsigned j = 0; j < m; j++)
	if (xKey->fields[j].descend())
	  xKey->fields[j].flags |= XKeyField::IndexDesc;
    if (k > 0 && k < m)
      ZiLOG(Warning, "ZdbPQ", ([id = m_id, i](auto &s) {
	s << id << " key " << i << " has mixed ascending/descending fields";
      }));
  }
  this->schema(schema);
  m_maxUN.length(nShards);
}

StoreTbl::~StoreTbl()
{
}

void StoreTbl::initFieldMap()
{
  unsigned n = m_xFields.length();
  m_fieldMap.clean();
  for (unsigned i = 0; i < n; i++)
    m_fieldMap.add(m_xFields[i].id_, i);
}

void StoreTbl::open(OpenFn openFn)
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  unsigned n = m_maxUN.length();
  for (unsigned i = 0; i < n; i++) m_maxUN[i] = ZdbNullUN();
  m_maxSN = ZdbNullSN();
  m_openFn = ZuMv(openFn);
  ++m_store->m_sizeOpening;
  if (m_openState.phase() == OpenState::Reopen) { openCount(); return; }
  if (!m_fieldMap.count_()) initFieldMap();
  m_openState.reset();
  m_badField = ZuCmp<unsigned>::null();
  mkTable();
}

template <int State>
int Store::sendQuery(const SQLString &query, const Tuple &params)
{
  unsigned n = params.length();
  unsigned words = ParamLayout::words(n, true);
  auto paramBuf = ZmScratch(uintptr_t, words, QueryParams::VHeap);
  ParamLayout layout(paramBuf.data(), n, true);
  for (unsigned i = 0; i < n; i++) {
    int type = params[i].type();
    layout.oids[i] = m_oids.oid(type);
    ZuSwitch::dispatch<Value::N>(type,
      [&params, &layout, i](auto I) {
	layout.values[i] = params[i].template data<I>();
        layout.lengths[i] = params[i].template length<I>();
      });
    layout.formats[i] = 1;
  }
  /* ZiLOG(Debug, "ZdbPQ", ([query = ZeString{query}, n](auto &s) {
    s << '"' << query << "\", n=" << n;
  })); */

  int r = PQsendQueryParams(
    m_conn, query.data(),
    n, layout.oids, layout.values, layout.lengths, layout.formats, 1);
  if (r != 1) return SendState::Again;
  return State;
}

void Store::setSRM()
{
  if (PQsetSingleRowMode(m_conn) != 1)
    ZiLOG(Error, "ZdbPQ", ([e = connError(m_conn)](auto &s) {
      s << "PQsetSingleRowMode() failed: " << e;
    }));
}

int Store::sendPrepare(
  const IDString &id, const SQLString &query, ZuSpan<Oid> oids)
{
  /* ZiLOG(Debug, "ZdbPQ", ([id = ZeString{id}, query = ZeString{query}](auto &s) {
    s << '"' << id << "\", \"" << query << '"';
  })); */

  int r = PQsendPrepare(
    m_conn, id.data(), query.data(), oids.length(), oids.data());
  if (r != 1) return SendState::Again;
  return SendState::Sync;
}

template <int State, typename Params>
int Store::sendPrepared(const IDString &id, const Params &params)
{
  unsigned n = params.length();

  /* ZiLOG(Debug, "ZdbPQ", ([id = ZeString{id}, params = params](auto &s) {
    s << '"' << id << "\" params=[";
    bool first = true;
    params.all([&s, &first](const auto &param) mutable {
      if (first) first = false; else s << ", ";
      s << param;
    });
    s << ']';
  })); */

  unsigned words = ParamLayout::words(n, false);
  auto paramBuf = ZmScratch(uintptr_t, words, PrepParams::VHeap);
  ParamLayout layout(paramBuf.data(), n, false);
  for (unsigned i = 0; i < n; i++) {
    ZuSwitch::dispatch<Value::N>(params[i].type(),
      [&params, &layout, i](auto I) {
        layout.values[i] = params[i].template data<I>();
	layout.lengths[i] = params[i].template length<I>();
      });
    layout.formats[i] = 1;
  }

  int r = PQsendQueryPrepared(
    m_conn, id.data(),
    n, layout.values, layout.lengths, layout.formats, 1);
  if (r != 1) return SendState::Again;
  return State;
}

void StoreTbl::open_enqueue(bool sync, bool srm)
{
  using namespace Work;
  m_store->enqueue(TblQuery{this, {Open{}}, sync, srm});
}

int StoreTbl::open_send()
{
  switch (m_openState.phase()) {
    case OpenState::MkTable:	return mkTable_send();
    case OpenState::MkIndices:	return mkIndices_send();
    case OpenState::PrepCount:	return prepCount_send();
    case OpenState::PrepSelectKIX:
    case OpenState::PrepSelectKNX:
    case OpenState::PrepSelectKNI:
    case OpenState::PrepSelectRIX:
    case OpenState::PrepSelectRNX:
    case OpenState::PrepSelectRNI: return prepSelect_send();
    case OpenState::PrepFind:	return prepFind_send();
    case OpenState::PrepInsert:	return prepInsert_send();
    case OpenState::PrepUpdate:	return prepUpdate_send();
    case OpenState::PrepDelete:	return prepDelete_send();
    case OpenState::PrepMRD:	return prepMRD_send();
    case OpenState::Count:	return openCount_send();
    case OpenState::MaxUN:	return maxUN_send();
    case OpenState::EnsureMRD:	return ensureMRD_send();
    case OpenState::MRD:	return mrd_send();
    case OpenState::Size:	return sizeOpen_send();
  }
  return SendState::Unsent;
}

void StoreTbl::open_rcvd(PGresult *res)
{
  switch (m_openState.phase()) {
    case OpenState::MkTable:	mkTable_rcvd(res); break;
    case OpenState::MkIndices:	mkIndices_rcvd(res); break;
    case OpenState::PrepCount:	prepCount_rcvd(res); break;
    case OpenState::PrepSelectKIX:
    case OpenState::PrepSelectKNX:
    case OpenState::PrepSelectKNI:
    case OpenState::PrepSelectRIX:
    case OpenState::PrepSelectRNX:
    case OpenState::PrepSelectRNI: prepSelect_rcvd(res); break;
    case OpenState::PrepFind:	prepFind_rcvd(res); break;
    case OpenState::PrepInsert:	prepInsert_rcvd(res); break;
    case OpenState::PrepUpdate:	prepUpdate_rcvd(res); break;
    case OpenState::PrepDelete:	prepDelete_rcvd(res); break;
    case OpenState::PrepMRD:	prepMRD_rcvd(res); break;
    case OpenState::Count:	openCount_rcvd(res); break;
    case OpenState::MaxUN:	maxUN_rcvd(res); break;
    case OpenState::EnsureMRD:	ensureMRD_rcvd(res); break;
    case OpenState::MRD:	mrd_rcvd(res); break;
    case OpenState::Size:	sizeOpen_rcvd(res); break;
  }
}

void StoreTbl::open_failed(Event e)
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  if (!m_openFn) return;
  m_store->m_failed = true;
  m_store->m_sizeValid = false;
  m_openState.phase(OpenState::Opened);
  m_openState.setFailed();
  m_fieldMap.clean();
  m_indexMap.clean();
  m_indexStates.null();
  m_missingIndices.null();

  auto openFn = ZuMv(m_openFn);

  m_openFn = OpenFn{};

  --m_store->m_sizeOpening;
  openFn(OpenResult{ZuMv(e)});
}

void StoreTbl::opened()
{
  // ZiLOG(Debug, "ZdbPQ", ([](auto &s) { }));

  m_openState.phase(OpenState::Opened);
  m_fieldMap.clean();
  m_indexMap.clean();
  m_indexStates.null();
  m_missingIndices.null();

  auto openFn = ZuMv(m_openFn);

  m_openFn = OpenFn{};

  --m_store->m_sizeOpening;
  m_store->publishSize();
  openFn(OpenResult{OpenData{
    .storeTbl = this,
    .count = m_count,
    .un = m_maxUN,
    .sn = m_maxSN
  }});
}

void StoreTbl::mkTable()
{
  m_openState.phase(OpenState::MkTable);
  open_enqueue(false, true);
}
int StoreTbl::mkTable_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!m_openState.create()) {
    Tuple params = {
      Value{String(m_id_)},
      Value{String(m_internal ? ZuCSpan{"zdb"} : ZuCSpan{"public"})}
    };
    return m_store->sendQuery<SendState::Flush>(
      "SELECT a.attname AS name, a.atttypid AS oid "
      "FROM pg_catalog.pg_attribute a "
      "JOIN pg_catalog.pg_class c ON a.attrelid = c.oid "
      "JOIN pg_catalog.pg_namespace n ON c.relnamespace = n.oid "
      "WHERE c.relname = $1::text "
	"AND n.nspname = $2::text "
	"AND a.attnum > 0 "
	"AND NOT a.attisdropped", params);
  } else {
    SQLString query;
    query << "CREATE TABLE " << m_relation << " ("
      "\"_shard\" " << sqlType<UInt8> << " NOT NULL, "
      "\"_un\" " << sqlType<UInt64> << " NOT NULL, "
      "\"_sn\" " << sqlType<UInt128> << " NOT NULL, "
      "\"_vn\" " << sqlType<Int64> << " NOT NULL";
    unsigned n = m_xFields.length();
    for (unsigned i = 0; i < n; i++) {
      auto type = m_xFields[i].type;
      if (!OIDs::name(type)) {
	ZiLOG(Fatal, "ZdbPQ", ([type](auto &s) {
	  s << "missing OID name for type=" << type;
	}));
	return SendState::Unsent;
      }
      query << ", \"" << m_xFields[i].id_ << "\" "
	<< SQLType{type};
      if (isVar(type) ||
	  type == Value::Index<String>{} ||
	  type == Value::Index<Bytes>{})
	query << " STORAGE EXTERNAL";
      query << " NOT NULL";
    }
    query << ", PRIMARY KEY (\"_shard\", \"_un\"))";
    return m_store->sendQuery<SendState::Sync>(query, Tuple{});
  }
}
void StoreTbl::mkTable_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (m_openState.create()) {
    if (!res) {
      m_fieldMap.clean();
      mkIndices();
    }
    return;
  }

  if (!res) {
    if (!m_openState.failed() && m_openState.field() >= m_xFields.length()) {
      // table exists, all fields ok, proceed to indices
      m_fieldMap.clean();
      mkIndices();
    } else if (!m_openState.failed() && !m_openState.field()) {
      // table does not exist, create it
      m_openState.setCreate();
      open_enqueue(true, false);
    } else {
      // table exists but not all fields matched
      auto i = m_badField;
      auto e = ZeEXCEPT(Fatal, "ZdbPQ", ([
	id = m_id_,
	failed = m_openState.failed(), matched = m_openState.field(),
	i, field = ZuNull(i) ? nullptr : m_xFields[i].vfield,
	nFields = m_xFields.length()
      ](auto &s, const auto &) {
	s << "inconsistent schema for table " << id;
	if (!field) {
	  s << " failed=" << failed << " matched=" << matched << " nFields=" << nFields;
	  return;
	}
	auto ftype = field->type;
	s << " field[" << i << "]={id=" << field->id
	  << " typeCode=" << ZfFieldTC::name(field->type->code);
	if (ftype->code == ZfFieldTC::UDT) {
	  auto udtInfo = ftype->info.udt;
	  s << " typeID=" << udtInfo->id
	    << " typeName=" << ZmDemangle_{udtInfo->info->name()};
	}
	s << "} nFields=" << nFields;
      }));
      open_failed(ZuMv(e));
    }
    return;
  }

  if (m_openState.failed()) return;

  unsigned n = PQntuples(res);
  if (n && (PQnfields(res) != 2)) {
    m_openState.setFailed();
    return;
  }
  for (unsigned i = 0; i < n; i++) {
    const char *id_ = PQgetvalue(res, i, 0);
    ZuCSpan id(id_);
    if (PQgetlength(res, i, 1) != 4) {
      m_openState.setFailed();
      return;
    }
    unsigned oid = reinterpret_cast<UInt32 *>(PQgetvalue(res, i, 1))->v;
    unsigned field = ZuCmp<unsigned>::null();
    unsigned type = ZuCmp<unsigned>::null();
    static constexpr auto matcher = ZuMatcher<InternalFieldIDs>();
    switch (matcher.exact(id)) {
      case 0: type = Value::Index<UInt8>{}; break;
      case 1: type = Value::Index<UInt64>{}; break;
      case 2: type = Value::Index<UInt128>{}; break;
      case 3: type = Value::Index<Int64>{}; break;
      default:
	field = m_fieldMap.findVal(id);
	if (!ZuNull(field)) {
	  m_openState.incField();
	  type = m_xFields[field].type;
	}
      break;
    }
    bool match = false;
    if (!ZuNull(type))
      match = m_store->oids().match(oid, type);

    /* ZiLOG(Debug, "ZdbPQ", ([
      id = ZeString{id}, oid, field, match, state = m_openState.v
    ](auto &s) {
      int field_ = ZuNull(field) ? -1 : int(field);
      s << "id=" << id << " oid=" << oid
	<< " field=" << field_ << " match=" << (match ? 'T' : 'F')
	<< " openState=" << ZuBoxed(state).hex();
    })); */

    if (!m_openState.failed() && !match) {
      m_badField = field;
      m_openState.setFailed();
      return;
    }
  }
}

void StoreTbl::mkIndices()
{
  m_openState.phase(OpenState::MkIndices);
  unsigned n = m_xKeys.length();
  m_indexMap.clean();
  m_indexStates.size(n);
  for (unsigned i = 0; i < n; i++) {
    auto state = new (m_indexStates.push()) IndexState{};
    state->id << m_id_ << '_' << ZuBoxed(i);
    state->keyID = KeyID(i);
    m_indexMap.add(ZuCSpan(state->id), i);
  }
  m_missingIndices.null();
  m_missingPos = 0;
  open_enqueue(false, true);
}
int StoreTbl::mkIndices_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!m_openState.create()) {
    Tuple params = {
      Value{String(m_id_)},
      Value{String(m_internal ? ZuCSpan{"zdb"} : ZuCSpan{"public"})}
    };
    return m_store->sendQuery<SendState::Flush>(
      "SELECT d.relname, i.indisunique, k.ordinality::int4, "
	"a.attname, a.atttypid, i.indnkeyatts::int4, i.indnatts::int4, "
	"((i.indoption[(k.ordinality - 1)::int] & 1) <> 0) "
      "FROM pg_catalog.pg_class t "
      "JOIN pg_catalog.pg_namespace n ON n.oid = t.relnamespace "
      "JOIN pg_catalog.pg_index i ON i.indrelid = t.oid "
      "JOIN pg_catalog.pg_class d ON d.oid = i.indexrelid "
      "CROSS JOIN LATERAL unnest(i.indkey) WITH ORDINALITY "
	"AS k(attnum, ordinality) "
      "LEFT JOIN pg_catalog.pg_attribute a "
	"ON a.attrelid = t.oid AND a.attnum = k.attnum "
      "WHERE t.relname = $1::text AND n.nspname = $2::text "
      "ORDER BY d.relname, k.ordinality", params);
  } else {
    KeyID keyID = m_missingIndices[m_missingPos];
    IDString name;
    name << m_id_ << '_' << ZuBoxed(keyID);
    SQLString query;
    query << "CREATE ";
    if (!keyID) query << "UNIQUE ";
    query << "INDEX \"" << name << "\" ON " << m_relation << " (";
    const auto &xKey = m_xKeys[keyID];
    const auto &xKeyFields = xKey.fields;
    unsigned n = xKeyFields.length();
    for (unsigned i = 0; i < n; i++) {
      if (i) query << ", ";
      query << '"' << m_xFields[xKeyFields[i].field].id_ << '"';
      // if mixed, the index itself needs to be descending for this column
      // - Postgres optimizes appending at the tail, but not inserting
      //   at the head; while descending fields are queried in that order
      //   (sequence numbers, integer IDs, etc.), they are rarely if ever
      //   inserted in descending order
      // - meanwhile B-Tree indices query just as efficiently in either
      //   direction as long as the select direction is consistent among the
      //   columns comprising the index, but if the directions are mixed
      //   then the column should be specified as descending:
      // - inserting in the opposite direction to the index costs ~60% more
      //   CPU time (as of Postgres v16, 2024)
      if (xKeyFields[i].indexDesc())
	query << " DESC";
    }
    query << ")";
    return m_store->sendQuery<SendState::Sync>(query, Tuple{});
  }
}
void StoreTbl::mkIndices_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (m_openState.create()) {
    if (res) return;
    if (++m_missingPos < m_missingIndices.length()) {
      open_enqueue(true, false);
      return;
    }
    m_missingIndices.null();
    prepCount();
    return;
  }

  if (!res) {
    if (!m_openState.failed()) {
      unsigned count = m_indexStates.length();
      for (unsigned i = 0; i < count; i++) {
	const auto &state = m_indexStates[i];
	unsigned n = m_xKeys[state.keyID].fields.length();
	if (ZuNull(state.next))
	  m_missingIndices.push(state.keyID);
	else if (state.next != n) {
	  m_openState.setFailed();
	  break;
	}
      }
    }
    m_indexMap.clean();
    m_indexStates.null();
    if (m_openState.failed()) {
      m_missingIndices.null();
      open_failed(ZeEXCEPT(Fatal, "ZdbPQ", ([id = m_id_](auto &s, const auto &) {
	s << "inconsistent schema for table " << id;
      })));
      return;
    }
    if (!m_missingIndices) {
      prepCount();
      return;
    }
    m_openState.setCreate();
    m_missingPos = 0;
    open_enqueue(true, false);
    return;
  }

  if (m_openState.failed()) return;

  unsigned n = PQntuples(res);
  if (n && (PQnfields(res) != 8)) {
    m_openState.setFailed();
    return;
  }
  for (unsigned i = 0; i < n; i++) {
    ZuCSpan id(PQgetvalue(res, i, 0), PQgetlength(res, i, 0));
    unsigned index = m_indexMap.findVal(id);
    if (ZuNull(index)) continue;
    if (PQgetlength(res, i, 1) != 1 ||
	PQgetlength(res, i, 2) != sizeof(UInt32) ||
	PQgetisnull(res, i, 3) ||
	PQgetlength(res, i, 4) != sizeof(UInt32) ||
	PQgetlength(res, i, 5) != sizeof(UInt32) ||
	PQgetlength(res, i, 6) != sizeof(UInt32) ||
	PQgetlength(res, i, 7) != 1) {
      m_openState.setFailed();
      return;
    }
    auto &state = m_indexStates[index];
    const auto &xKey = m_xKeys[state.keyID];
    unsigned oid = reinterpret_cast<const UInt32 *>(
      PQgetvalue(res, i, 4))->v;
    unsigned field = uint32_t(
      reinterpret_cast<const UInt32 *>(PQgetvalue(res, i, 2))->v);
    unsigned type = field && field <= xKey.fields.length() ?
      m_xFields[xKey.fields[field - 1].field].type : 0;
    IndexRow row{
      .indexID = id,
      .fieldID = ZuCSpan(
	PQgetvalue(res, i, 3), PQgetlength(res, i, 3)),
      .oid = oid,
      .field = field,
      .nKey = uint32_t(
	reinterpret_cast<const UInt32 *>(PQgetvalue(res, i, 5))->v),
      .nTotal = uint32_t(
	reinterpret_cast<const UInt32 *>(PQgetvalue(res, i, 6))->v),
      .unique = bool(*PQgetvalue(res, i, 1)),
      .descending = bool(*PQgetvalue(res, i, 7))
    };
    if (!matchIndex(
	state, state.id, m_xFields, xKey, state.keyID, row,
	m_store->oids().match(oid, type))) {
      m_openState.setFailed();
      return;
    }
  }
}

void StoreTbl::prepCount()
{
  m_openState.phase(OpenState::PrepCount);
  open_enqueue(true, false);
}
int StoreTbl::prepCount_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  KeyID keyID = m_openState.keyID();
  const auto &xKey = m_xKeys[keyID];

  IDString id;
  id << m_stmtID << "_count_" << ZuBoxed(keyID);

  SQLString query;
  query << "SELECT COUNT(*) FROM " << m_relation;
  ZtArray<Oid> oids;
  unsigned i, k = xKey.group;
  for (i = 0; i < k; i++) {
    const auto &xField = m_xFields[xKey.fields[i].field];
    auto type = xField.type;
    if (!i)
      query << " WHERE ";
    else
      query << " AND ";
    query << '"' << xField.id_
      << "\"=$" << (i + 1) << "::" << SQLType{type};
    oids.push(m_store->oids().oid(type));
  }

  return m_store->sendPrepare(id, query, oids);
}
void StoreTbl::prepCount_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!res) {
    m_openState.incKey();
    if (m_openState.keyID() >= m_xKeys.length())
      prepSelect();
    else
      open_enqueue(true, false);
  }
}

void StoreTbl::prepSelect()
{
  switch (m_openState.phase()) {
    default:
      m_openState.phase(OpenState::PrepSelectKIX);
      break;
    case OpenState::PrepSelectKIX:
      m_openState.phase(OpenState::PrepSelectKNX);
      break;
    case OpenState::PrepSelectKNX:
      m_openState.phase(OpenState::PrepSelectKNI);
      break;
    case OpenState::PrepSelectKNI:
      m_openState.phase(OpenState::PrepSelectRIX);
      break;
    case OpenState::PrepSelectRIX:
      m_openState.phase(OpenState::PrepSelectRNX);
      break;
    case OpenState::PrepSelectRNX:
      m_openState.phase(OpenState::PrepSelectRNI);
      break;
  }
  open_enqueue(true, false);
}
int StoreTbl::prepSelect_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  KeyID keyID = m_openState.keyID();
  const auto &xKey = m_xKeys[keyID];

  IDString id;
  id << m_stmtID << "_sel";
  switch (m_openState.phase()) {
    case OpenState::PrepSelectKIX: id << "KIX_"; break;
    case OpenState::PrepSelectKNX: id << "KNX_"; break;
    case OpenState::PrepSelectKNI: id << "KNI_"; break;
    case OpenState::PrepSelectRIX: id << "RIX_"; break;
    case OpenState::PrepSelectRNX: id << "RNX_"; break;
    case OpenState::PrepSelectRNI: id << "RNI_"; break;
  }
  id << ZuBoxed(keyID);

  unsigned n;

  SQLString query;
  query << "SELECT ";
  if (m_openState.phase() == OpenState::PrepSelectKIX ||
      m_openState.phase() == OpenState::PrepSelectKNX ||
      m_openState.phase() == OpenState::PrepSelectKNI) { // selectKeys
    n = xKey.fields.length();
    for (unsigned i = 0; i < n; i++) {
      if (i) query << ", ";
      query << '"' << m_xFields[xKey.fields[i].field].id_ << '"';
    }
  } else { // selectRows
    n = m_xFields.length();
    for (unsigned i = 0; i < n; i++) {
      if (i) query << ", ";
      query << '"' << m_xFields[i].id_ << '"';
    }
    n = xKey.fields.length();
  }
  query << " FROM " << m_relation;
  ZtArray<Oid> oids;
  unsigned i, k = xKey.group;
  for (i = 0; i < k; i++) {
    const auto &xField = m_xFields[xKey.fields[i].field];
    auto type = xField.type;
    if (!i)
      query << " WHERE ";
    else
      query << " AND ";
    query << '"' << xField.id_
      << "\"=$" << (i + 1) << "::" << SQLType{type};
    oids.push(m_store->oids().oid(type));
  }
  if (m_openState.phase() == OpenState::PrepSelectKNX ||
      m_openState.phase() == OpenState::PrepSelectKNI ||
      m_openState.phase() == OpenState::PrepSelectRNX ||
      m_openState.phase() == OpenState::PrepSelectRNI) { // continuation
    bool inclusive = m_openState.phase() == OpenState::PrepSelectKNI ||
      m_openState.phase() == OpenState::PrepSelectRNI;
    for (i = k; i < n; ++i)
      oids.push(m_store->oids().oid(m_xFields[xKey.fields[i].field].type));
    auto param = [this, &xKey](SQLString &query, unsigned field) {
      const auto &xField = m_xFields[xKey.fields[field].field];
      query << '$' << (field + 1) << "::" << SQLType{xField.type};
    };
    if (k < n) {
      query << (k ? " AND " : " WHERE ");
      continuation(query, m_xFields, xKey, k, inclusive, param);
    }
  }
  if (k < n) {
    query << " ORDER BY ";
    for (i = k; i < n; i++) {
      if (i > k) query << ", ";
      query << '"' << m_xFields[xKey.fields[i].field].id_ << '"';
      if (xKey.fields[i].descend())
	query << " DESC";
    }
  }
  query << " LIMIT $" << (oids.length() + 1) << "::" << sqlType<Int64>;
  oids.push(m_store->oids().oid(Value::Index<Int64>{}));

  return m_store->sendPrepare(id, query, oids);
}
void StoreTbl::prepSelect_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!res) {
    m_openState.incKey();
    if (m_openState.keyID() >= m_xKeys.length()) {
      if (m_openState.phase() < OpenState::PrepSelectRNI)
	prepSelect();
      else
	prepFind();
    } else
      open_enqueue(true, false);
  }
}

void StoreTbl::prepFind()
{
  m_openState.phase(OpenState::PrepFind);
  open_enqueue(true, false);
}
int StoreTbl::prepFind_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  KeyID keyID = m_openState.keyID();
  IDString id;
  id << m_stmtID;
  if (!keyID)
    id << "_recover";
  else
    id << "_find_" << ZuBoxed(keyID - 1);

  SQLString query;
  query << "SELECT \"_shard\", \"_un\", \"_sn\", \"_vn\"";
  unsigned n = m_xFields.length();
  for (unsigned i = 0; i < n; i++) {
    query << ", \"" << m_xFields[i].id_ << '"';
  }
  query << " FROM " << m_relation << " WHERE ";
  ZtArray<Oid> oids;
  if (!keyID) {
    query << "\"_shard\"=$1::" << sqlType<UInt8> << " AND \"_un\"=$2::" << sqlType<UInt64>;
    oids.push(m_store->oids().oid(Value::Index<UInt8>{}));
    oids.push(m_store->oids().oid(Value::Index<UInt64>{}));
  } else {
    const auto &xKeyFields = m_xKeys[keyID - 1].fields;
    n = xKeyFields.length();
    oids.size(n);
    for (unsigned i = 0; i < n; i++) {
      const auto &xField = m_xFields[xKeyFields[i].field];
      auto type = xField.type;
      if (i) query << " AND ";
      query << '"' << xField.id_
	<< "\"=$" << (i + 1) << "::" << SQLType{type};
      oids.push(m_store->oids().oid(type));
    }
  }
  query << " LIMIT 1";

  return m_store->sendPrepare(id, query, oids);
}
void StoreTbl::prepFind_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!res) {
    m_openState.incKey();
    if (m_openState.keyID() > m_xKeys.length()) // not >=
      prepInsert();
    else
      open_enqueue(true, false);
  }
}

void StoreTbl::prepInsert()
{
  m_openState.phase(OpenState::PrepInsert);
  open_enqueue(true, false);
}
int StoreTbl::prepInsert_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  IDString id;
  id << m_stmtID << "_ins";

  SQLString query;
  unsigned n = m_xFields.length();
  ZtArray<Oid> oids(n + 4);
  query << "INSERT INTO " << m_relation
    << " (\"_shard\", \"_un\", \"_sn\", \"_vn\"";
  for (unsigned i = 0; i < n; i++) {
    query << ", \"" << m_xFields[i].id_ << '"';
  }
  query << ") VALUES ($1::" << sqlType<UInt8>
    << ", $2::" << sqlType<UInt64> << ", $3::" << sqlType<UInt128>
    << ", $4::" << sqlType<Int64>;
  oids.push(m_store->oids().oid(Value::Index<UInt8>{}));
  oids.push(m_store->oids().oid(Value::Index<UInt64>{}));
  oids.push(m_store->oids().oid(Value::Index<UInt128>{}));
  oids.push(m_store->oids().oid(Value::Index<Int64>{}));
  for (unsigned i = 0; i < n; i++) {
    auto type = m_xFields[i].type;
    query << ", $" << (i + 5) << "::" << SQLType{type};
    oids.push(m_store->oids().oid(type));
  }
  query << ") ON CONFLICT (";
  const auto &primary = m_xKeys[0].fields;
  for (unsigned i = 0, n = primary.length(); i < n; ++i) {
    if (i) query << ", ";
    query << '"' << m_xFields[primary[i].field].id_ << '"';
  }
  query << ") DO NOTHING";

  return m_store->sendPrepare(id, query, oids);
}
void StoreTbl::prepInsert_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!res) prepUpdate();
}

void StoreTbl::prepUpdate()
{
  m_openState.phase(OpenState::PrepUpdate);
  open_enqueue(true, false);
}
int StoreTbl::prepUpdate_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  IDString id;
  id << m_stmtID << "_upd";

  SQLString query;
  unsigned n = m_xFields.length();
  const auto &keyFields = m_xKeys[0].fields;
  ZtArray<Oid> oids(n + 3 + keyFields.length());
  query << "UPDATE " << m_relation
    << " SET \"_un\"=$1::" << sqlType<UInt64> << ", \"_sn\"=$2::" << sqlType<UInt128>
    << ", \"_vn\"=$3::" << sqlType<Int64>;
  oids.push(m_store->oids().oid(Value::Index<UInt64>{}));
  oids.push(m_store->oids().oid(Value::Index<UInt128>{}));
  oids.push(m_store->oids().oid(Value::Index<Int64>{}));
  unsigned j = 4;
  for (unsigned i = 0; i < n; i++) {
    if (!(m_xFields[i].vfield->props & ZfVFieldProp::Mutable())) continue;
    auto type = m_xFields[i].type;
    query << ", \"" << m_xFields[i].id_
      << "\"=$" << j << "::" << SQLType{type};
    oids.push(m_store->oids().oid(type));
    j++;
  }
  query << " WHERE ";
  const auto &xKeyFields = m_xKeys[0].fields;
  n = xKeyFields.length();
  for (unsigned i = 0; i < n; i++) {
    const auto &xField = m_xFields[xKeyFields[i].field];
    auto type = xField.type;
    if (i) query << " AND ";
    query << '"' << xField.id_
      << "\"=$" << j << "::" << SQLType{type};
    oids.push(m_store->oids().oid(type));
    j++;
  }

  return m_store->sendPrepare(id, query, oids);
}
void StoreTbl::prepUpdate_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!res) prepDelete();
}

void StoreTbl::prepDelete()
{
  m_openState.phase(OpenState::PrepDelete);
  open_enqueue(true, false);
}
int StoreTbl::prepDelete_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  IDString id;
  id << m_stmtID << "_del";

  SQLString query;
  const auto &xKeyFields = m_xKeys[0].fields;
  unsigned n = xKeyFields.length();
  ZtArray<Oid> oids(n);
  query << "DELETE FROM " << m_relation << " WHERE ";
  for (unsigned i = 0; i < n; i++) {
    const auto &xField = m_xFields[xKeyFields[i].field];
    auto type = xField.type;
    if (i) query << " AND ";
    query << '"' << xField.id_
      << "\"=$" << (i + 1) << "::" << SQLType{type};
    oids.push(m_store->oids().oid(type));
  }

  return m_store->sendPrepare(id, query, oids);
}
void StoreTbl::prepDelete_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!res) prepMRD();
}

void StoreTbl::prepMRD()
{
  m_openState.phase(OpenState::PrepMRD);
  open_enqueue(true, false);
}
int StoreTbl::prepMRD_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  IDString id;
  id << m_stmtID << "_mrd";

  SQLString query;
  const auto &oids_ = m_store->oids();
  Oid oids[] = {
    oids_.oid(Value::Index<UInt8>{}),
    oids_.oid(Value::Index<UInt64>{}),
    oids_.oid(Value::Index<UInt128>{})
  };
  query << "UPDATE \"zdb\".\"mrd\" SET \"un\"=$2::" << sqlType<UInt64>
    << ", \"sn\"=$3::" << sqlType<UInt128>
    << " WHERE \"tbl\"='" << m_stmtID << "' AND \"shard\"=$1::" << sqlType<UInt8>;

  return m_store->sendPrepare(id, query, oids);
}
void StoreTbl::prepMRD_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!res) openCount();
}

void StoreTbl::openCount()
{
  m_openState.phase(OpenState::Count);
  open_enqueue(false, false);
}
int StoreTbl::openCount_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  SQLString query;
  query << "SELECT COUNT(*) FROM " << m_relation;
  return m_store->sendQuery<SendState::Flush>(query, Tuple{});
}
void StoreTbl::openCount_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!res) { maxUN(); return; }

  if (PQntuples(res) != 1 ||
      PQnfields(res) != 1 ||
      PQgetlength(res, 0, 0) != sizeof(Int64)) {
    // invalid query result
    open_failed(ZeEXCEPT(Fatal, "ZdbPQ", ([id = m_id_](auto &s, const auto &) {
      s << "inconsistent count() result for table " << id;
    })));
    return;
  }

  m_count = uint64_t(int64_t(reinterpret_cast<const Int64 *>(PQgetvalue(res, 0, 0))->v));
}

void StoreTbl::maxUN()
{
  m_openState.phase(OpenState::MaxUN);
  open_enqueue(false, false);
}
int StoreTbl::maxUN_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  Tuple params = { Value{UInt8{m_openState.shard()}} };
  SQLString query;
  query << "SELECT \"_un\", \"_sn\" FROM " << m_relation
    << " WHERE \"_shard\"=$1::" << sqlType<UInt8>
    << " ORDER BY \"_un\" DESC LIMIT 1";
  return m_store->sendQuery<SendState::Flush>(query, params);
}
void StoreTbl::maxUN_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!res) {
    m_openState.incShard();
    if (m_openState.shard() >= m_maxUN.length())
      ensureMRD();
    else
      open_enqueue(false, false);
    return;
  }

  auto shard = m_openState.shard();

  unsigned n = PQntuples(res);
  if (n && (PQnfields(res) != 2)) goto inconsistent;
  for (unsigned i = 0; i < n; i++) {
    if (PQgetlength(res, i, 0) != sizeof(UInt64) ||
	PQgetlength(res, i, 1) != sizeof(UInt128)) goto inconsistent;
    auto un = uint64_t(
      reinterpret_cast<const UInt64 *>(PQgetvalue(res, i, 0))->v);
    auto sn = uint128_t(
      reinterpret_cast<const UInt128 *>(PQgetvalue(res, i, 1))->v);

    /* ZiLOG(Debug, "ZdbPQ", ([un, sn](auto &s) {
      s << "un=" << un << " sn=" << ZuBoxed(sn);
    })); */

    auto &maxUN = m_maxUN[shard];
    if (maxUN == ZdbNullUN() || un > maxUN) maxUN = un;
    if (m_maxSN == ZdbNullSN() || sn > m_maxSN) m_maxSN = sn;
  }
  return;

inconsistent:
  open_failed(ZeEXCEPT(Fatal, "ZdbPQ", ([id = m_id_](auto &s, const auto &) {
    s << "inconsistent last live row result for table " << id;
  })));
}

void StoreTbl::ensureMRD()
{
  m_openState.phase(OpenState::EnsureMRD);
  open_enqueue(true, false);
}
int StoreTbl::ensureMRD_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  Tuple params = {
    Value{String(m_stmtID)}, Value{UInt8{m_openState.shard()}},
    Value{UInt64{ZdbNullUN()}}, Value{UInt128{ZdbNullSN()}}
  };
  SQLString query;
  query << "INSERT INTO \"zdb\".\"mrd\" (\"tbl\", \"shard\", \"un\", \"sn\") "
    "VALUES ($1::" << sqlType<String> << ", $2::" << sqlType<UInt8>
    << ", $3::" << sqlType<UInt64> << ", $4::" << sqlType<UInt128>
    << ") ON CONFLICT (\"tbl\", \"shard\") DO NOTHING";
  return m_store->sendQuery<SendState::Sync>(query, params);
}
void StoreTbl::ensureMRD_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!res) {
    m_openState.incShard();
    if (m_openState.shard() >= m_maxUN.length())
      mrd();
    else
      open_enqueue(true, false);
  }
}

void StoreTbl::mrd()
{
  m_openState.phase(OpenState::MRD);
  open_enqueue(true, false);
}
int StoreTbl::mrd_send()
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  Tuple params = {
    Value{String(m_stmtID)}, Value{UInt8{m_openState.shard()}}
  };
  SQLString query;
  query << "SELECT \"un\", \"sn\" FROM \"zdb\".\"mrd\" "
    "WHERE \"tbl\"=$1::" << sqlType<String> << " AND \"shard\"=$2::" << sqlType<UInt8>;
  return m_store->sendQuery<SendState::Sync>(query, params);
}
void StoreTbl::mrd_rcvd(PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!res) {
    m_openState.incShard();
    if (m_openState.shard() >= m_maxUN.length())
      sizeOpen();
    else
      open_enqueue(true, false);
    return;
  }

  auto shard = m_openState.shard();

  unsigned n = PQntuples(res);
  if (n && (PQnfields(res) != 2)) goto inconsistent;
  for (unsigned i = 0; i < n; i++) {
    if (PQgetlength(res, i, 0) != sizeof(UInt64) ||
	PQgetlength(res, i, 1) != sizeof(UInt128)) goto inconsistent;
    auto un = uint64_t(
      reinterpret_cast<const UInt64 *>(PQgetvalue(res, i, 0))->v);
    auto sn = uint128_t(
      reinterpret_cast<const UInt128 *>(PQgetvalue(res, i, 1))->v);

    /* ZiLOG(Debug, "ZdbPQ", ([un, sn](auto &s) {
      s << "un=" << un << " sn=" << ZuBoxed(sn);
    })); */

    auto &maxUN = m_maxUN[shard];
    if (un != ZdbNullUN() && (maxUN == ZdbNullUN() || un > maxUN))
      maxUN = un;
    if (sn != ZdbNullSN() && (m_maxSN == ZdbNullSN() || sn > m_maxSN))
      m_maxSN = sn;
  }
  return;

inconsistent:
  open_failed(ZeEXCEPT(Fatal, "ZdbPQ", ([id = m_id_](auto &s, const auto &) {
    s << "inconsistent SELECT FROM zdb.mrd result for table " << id;
  })));
}

void StoreTbl::sizeOpen()
{
  m_openState.phase(OpenState::Size);
  m_sizeObserved = false;
  open_enqueue(true, false);
}

int StoreTbl::sizeOpen_send()
{
  return m_store->sendQuery<SendState::Sync>(
    "SELECT pg_catalog.pg_total_relation_size($1::text::regclass)",
    Tuple{Value{String{m_relation}}});
}

void StoreTbl::sizeOpen_rcvd(PGresult *res)
{
  if (!res && m_sizeObserved) {
    opened();
    return;
  }
  uint64_t size;
  if (res && !m_sizeObserved && Store::loadSize(res, size)) {
    m_store->sizeChanged(m_sizeBytes, size);
    m_sizeBytes = size;
    m_sizeObserved = true;
    return;
  }
  open_failed(ZeEXCEPT(Fatal, "ZdbPQ", ([id = m_id_](auto &s) {
    s << "Invalid PostgreSQL relation size result for table " << id;
  })));
}

void StoreTbl::close(CloseFn fn)
{
  m_store->run([this, fn = ZuMv(fn)]() mutable {
    m_openState.phase(m_openState.failed() ?
      OpenState::Closed : OpenState::Reopen);
    fn();
  });
}

void StoreTbl::warmup() { /* LATER */ }

void StoreTbl::count(KeyID keyID, ZmRef<IOBuf> buf, CountFn countFn)
{
  ZmAssert(keyID < m_xKeys.length());

  using namespace Work;

  m_store->run([
    this, keyID, buf = ZuMv(buf), countFn = ZuMv(countFn)
  ]() mutable {
    if (m_store->m_terminal || m_store->stopping()) {
      countFn(CountResult{ZeEXCEPT(Error, "ZdbPQ", ([id = m_id](auto &s, const auto &) {
	s << "count(" << id << ") failed - store unavailable";
      }))});
      return;
    }
    m_store->enqueue(TblQuery{this,
      Query{Count{
	.keyID = keyID,
	.buf = ZuMv(buf),
	.countFn = ZuMv(countFn)
      }}, false, false});
  });
}

void StoreTbl::select(
  bool selectRow, bool selectNext, bool inclusive,
  KeyID keyID, ZmRef<IOBuf> buf,
  unsigned limit, TupleFn tupleFn)
{
  ZmAssert(keyID < m_xKeys.length());

  using namespace Work;

  m_store->run([
    this, selectRow, selectNext, inclusive,
    keyID, buf = ZuMv(buf), limit, tupleFn = ZuMv(tupleFn)
  ]() mutable {
    if (m_store->m_terminal || m_store->stopping()) {
      tupleFn(TupleResult{ZeEXCEPT(Error, "ZdbPQ", ([id = m_id](auto &s, const auto &) {
	s << "select(" << id << ") failed - store unavailable";
      }))});
      return;
    }
    m_store->enqueue(TblQuery{this,
      Query{Select{
	.keyID = keyID,
	.limit = limit,
	.buf = ZuMv(buf),
	.tupleFn = ZuMv(tupleFn),
	.selectRow = selectRow,
	.selectNext = selectNext,
	.inclusive = inclusive
      }}, false, true});
  });
}

// reduce heap allocations with ZmAlloc

#define IDAlloc() \
  auto id_ = ZmLocal(IDString); \
  auto &id = *id_

#define ParamAlloc(nParams) \
  auto params = ZmScratch(Value, unsigned(nParams), Tuple::VHeap)

#define VarAlloc(nParams, xfields, fbo, op) \
  unsigned nVars = 0; \
  for (unsigned i = 0; i < nParams; i++) \
    if (isVar(xFieldAt(m_xFields, xfields, i).type)) nVars++; \
  auto varBufParts = ZmScratch(VarBufPart, nVars, VarBufParts::VHeap); \
  unsigned varBufSize_ = planTuple(varBufParts, nParams, m_xFields, xfields, fbo); \
  if (ZuUnlikely(varBufSize_ == UINT_MAX)) { \
    op##_failed(op, ZeEXCEPT(Error, "ZdbPQ", "parameter buffer exceeds Zdb size limit")); \
    return SendState::Unsent; \
  } \
  auto varBuf = ZmScratch(uint8_t, varBufSize_, VarBuf::VHeap)

int StoreTbl::count_send(Work::Count &count)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  const auto &xKey = m_xKeys[count.keyID];
  auto nParams = xKey.group;
  Zfb::TableView fbo{Zfb::root(count.buf->cspan())};

  IDAlloc();
  ParamAlloc(nParams);
  VarAlloc(nParams, xKey.fields, fbo, count);

  if (nParams > 0)
    loadTuple(
      params, ZuSpan(varBuf.data(), varBuf.size()), varBufParts.cspan(),
      m_store->oids(), nParams, m_xFields, xKey.fields, fbo);
  id << m_stmtID << "_count_" << ZuBoxed(count.keyID);
  return m_store->sendPrepared<SendState::Flush>(id, params);
}
void StoreTbl::count_rcvd(Work::Count &count, PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  // PGgetResult() returns null after the result already delivered above.
  // Unlike select(), count() is a one-shot callback and has no EOR callback.
  if (!res || !count.countFn) return;

  if (PQntuples(res) != 1 ||
      PQnfields(res) != 1 ||
      PQgetlength(res, 0, 0) != sizeof(Int64)) {
    // invalid query result
    count_failed(count, ZeEXCEPT(Fatal, "ZdbPQ", ([id = m_id_](auto &s, const auto &) {
      s << "inconsistent count() result for table " << id;
    })));
    return;
  }

  auto countFn = ZuMv(count.countFn);
  countFn(CountResult{CountData{
    .count = uint64_t(int64_t(reinterpret_cast<const Int64 *>(PQgetvalue(res, 0, 0))->v))
  }});
}
void StoreTbl::count_failed(Work::Count &count, ZeException e)
{
  if (auto countFn = ZuMv(count.countFn)) countFn(CountResult{ZuMv(e)});
}

int StoreTbl::select_send(Work::Select &select)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  const auto &xKey = m_xKeys[select.keyID];
  auto nParams =
    select.selectNext ? xKey.fields.length() : xKey.group;
  Zfb::TableView fbo{Zfb::root(select.buf->cspan())};

  IDAlloc();
  nParams += 1; // +1 for limit
  ParamAlloc(nParams);
  nParams -= 1;
  VarAlloc(nParams, xKey.fields, fbo, select);

  if (nParams > 0)
    loadTuple(
      params, ZuSpan(varBuf.data(), varBuf.size()), varBufParts.cspan(),
      m_store->oids(), nParams, m_xFields, xKey.fields, fbo);
  new (params.push()) Value{Int64{int64_t(select.limit)}};
  id << m_stmtID << "_sel"
    << (select.selectRow ? 'R' : 'K')
    << (select.selectNext ? 'N' : 'I')
    << (select.inclusive ? 'I' : 'X')
    << '_' << ZuBoxed(select.keyID);
  return m_store->sendPrepared<SendState::Flush>(id, params);
}
void StoreTbl::select_rcvd(Work::Select &select, PGresult *res)
{
  // ZiLOG(Debug, "ZdbPQ", ([v = m_openState.v](auto &s) { s << ZuBoxed(v).hex(); }));

  if (!select.tupleFn) return;
  if (!res) {
    auto tupleFn = ZuMv(select.tupleFn);
    tupleFn(TupleResult{});
    return;
  }

  unsigned nr = PQntuples(res);
  if (!nr) return;

  KeyID keyID = select.keyID;
  unsigned nc = select.selectRow ?
    m_xFields.length() : m_xKeys[keyID].fields.length();

  // Value is not strictly POD but does not own referenced data,
  // so its destructor can be elided
  auto tuple_ = ZmScratch(Value, nc, ResultTuple::VHeap);
  auto tuple = ZuSpan<const Value>(tuple_.data(), nc);

  if (PQnfields(res) != nc) goto inconsistent;
  for (unsigned i = 0; i < nr; i++) {
    for (unsigned j = 0; j < nc; j++) {
      const auto &xField = select.selectRow ? m_xFields[j] :
	m_xFields[m_xKeys[keyID].fields[j].field];
      if (!ZuSwitch::dispatch<Value::N>(xField.type,
	  [&tuple_, res, i, j](auto Type) {
	    return tuple_[j].load<Type>(
	      PQgetvalue(res, i, j), PQgetlength(res, i, j));
	  }))
	goto inconsistent;
    }
    auto buf = select.selectRow ?
      select_save(tuple, m_xFields, m_xOffsets, m_rowAlign) :
      select_save(
	tuple, m_xKeys[keyID].fields, m_xKeys[keyID].offsets, m_xKeys[keyID].bufAlign);
    // res can go out of scope now - everything is saved in buf
    select.tupleFn(TupleResult{TupleData{
      .keyID = select.selectRow ? KeyID(ZuStructKeyID::All) : keyID,
      .buf = ZuMv(buf),
      .count = ++select.count // do not be tempted to use i (multiple batches)
    }});
  }
  return;

inconsistent:
  select_failed(select, ZeEXCEPT(Fatal, "ZdbPQ", ([id = m_id_](auto &s, const auto &) {
    s << "inconsistent select() result for table " << id;
  })));
}
template <typename Fields>
ZmRef<IOBuf> StoreTbl::select_save(
  ZuSpan<const Value> tuple, const Fields &fields, unsigned nOffsets, unsigned align)
{
  Builder fbb{m_bufAllocFn(), align};
  fbb.finish(saveTuple(fbb, m_xFields, fields, nOffsets, tuple));
  return fbb.buf();
}
void StoreTbl::select_failed(Work::Select &select, ZeException e)
{
  if (auto tupleFn = ZuMv(select.tupleFn)) tupleFn(TupleResult{ZuMv(e)});
}

void StoreTbl::find(KeyID keyID, ZmRef<IOBuf> buf, RowFn rowFn)
{
  ZmAssert(keyID < m_xKeys.length());

  using namespace Work;

  m_store->run(
    [this, keyID, buf = ZuMv(buf), rowFn = ZuMv(rowFn)]() mutable {
      if (m_store->m_terminal || m_store->stopping()) {
	rowFn(RowResult{ZeEXCEPT(Error, "ZdbPQ", ([id = m_id](auto &s, const auto &) {
	  s << "find(" << id << ") failed - store unavailable";
	}))});
	return;
      }
      m_store->enqueue(TblQuery{this,
	Query{Find{keyID, ZuMv(buf), ZuMv(rowFn)}}, false, true});
    });
}
int StoreTbl::find_send(Work::Find &find)
{
  const auto &xKeyFields = m_xKeys[find.keyID].fields;
  auto nParams = xKeyFields.length();
  Zfb::TableView fbo{Zfb::root(find.buf->cspan())};

  IDAlloc();
  ParamAlloc(nParams);
  VarAlloc(nParams, xKeyFields, fbo, find);

  loadTuple(
    params, ZuSpan(varBuf.data(), varBuf.size()), varBufParts.cspan(),
    m_store->oids(), nParams, m_xFields, xKeyFields, fbo);
  id << m_stmtID << "_find_" << ZuBoxed(find.keyID);
  return m_store->sendPrepared<SendState::Flush>(id, params);
}
void StoreTbl::find_rcvd(Work::Find &find, PGresult *res)
{
  if (!find.rowFn) return; // find failed

  find_rcvd_<false>(find.rowFn, find.found, res);
}
template <bool Recovery>
void StoreTbl::find_rcvd_(RowFn &rowFn, bool &found, PGresult *res)
{
  if (!res) {
    if (!found) {
      auto fn = ZuMv(rowFn);
      fn(RowResult{});
    }
    return;
  }

  unsigned nr = PQntuples(res);
  if (!nr) return;

  unsigned nc = m_xFields.length() + 4;

  // Value is not strictly POD but does not own referenced data,
  // so its destructor can be elided
  auto tuple_ = ZmScratch(Value, nc, ResultTuple::VHeap);
  auto tuple = ZuSpan<const Value>(tuple_.data(), nc);

  if (PQnfields(res) != nc) goto inconsistent;
  for (unsigned i = 0; i < nr; i++) {
    for (unsigned j = 0; j < nc; j++) {
      unsigned type;
      switch (int(j)) {
	case 0: type = Value::Index<UInt8>{}; break;	// shard
	case 1: type = Value::Index<UInt64>{}; break;	// UN
	case 2: type = Value::Index<UInt128>{}; break;	// SN
	case 3: type = Value::Index<Int64>{}; break;	// VN
	default: type = m_xFields[j - 4].type; break;
      }
      if (!ZuSwitch::dispatch<Value::N>(type,
	  [&tuple_, res, i, j](auto Type) {
	    return tuple_[j].load<Type>(
	      PQgetvalue(res, i, j), PQgetlength(res, i, j));
	  }))
	goto inconsistent;
    }

    /* ZiLOG(Debug, "ZdbPQ", ([tuple = Tuple(tuple)](auto &s) {
      s << "row=[";
      bool first = true;
      tuple.all([&s, &first](const auto &value) mutable {
	if (first) first = false; else s << ", ";
	s << value;
      });
      s << ']';
    })); */

    auto buf = find_save<Recovery>(tuple);
    if (found) {
      ZiLOG(Error, "ZdbPQ", ([id = m_id_](auto &s) {
	s << "multiple records found with same key in table " << id;
      }));
      return;
    }
    // res can go out of scope now - everything is saved in buf
    RowResult result{RowData{.buf = ZuMv(buf)}};
    found = true;
    rowFn(ZuMv(result));
  }
  return;

inconsistent:
  if (found) return;
  if constexpr (!Recovery)
    find_failed_(ZuMv(rowFn),
      ZeEXCEPT(Error, "ZdbPQ", ([id = m_id_](auto &s, const auto &) {
	s << "inconsistent find() result for table " << id;
      })));
  else
    find_failed_(ZuMv(rowFn),
      ZeEXCEPT(Error, "ZdbPQ", ([id = m_id_](auto &s, const auto &) {
	s << "inconsistent recover() result for table " << id;
      })));
}
template <bool Recovery>
ZmRef<IOBuf> StoreTbl::find_save(ZuSpan<const Value> tuple)
{
  constexpr unsigned msgAlign = Zfb::BufferAlign<Msg::Root>::N;
  Builder fbb{m_bufAllocFn(), m_rowAlign > msgAlign ? m_rowAlign : msgAlign};
  auto nested = fbb.startNested();
  auto payload = tuple;
  payload.offset(4); // skip shard, un, sn, vn
  auto root = saveTuple(fbb, m_xFields, m_xFields, m_xOffsets, payload);
  auto data = fbb.endNested(nested, root);
  auto shard = Shard(tuple[0].p<UInt8>().v);
  UN un = tuple[1].p<UInt64>().v;
  SN sn = tuple[2].p<UInt128>().v;
  VN vn = tuple[3].p<Int64>().v;
  auto record = saveRecord(fbb, this->id(), un, sn, vn, shard, data);
  fbb.finish(saveMsg(fbb, record, Recovery ? Msg::Tag::Recovery : Msg::Tag::Replication));
  return saveHdr(fbb);
}
void StoreTbl::find_failed(Work::Find &find, ZeException e)
{
  if (!find.found) find_failed_(ZuMv(find.rowFn), ZuMv(e));
}
void StoreTbl::find_failed_(RowFn rowFn, ZeException e)
{
  if (rowFn) rowFn(RowResult{ZuMv(e)});
}

void StoreTbl::recover(Shard shard, UN un, RowFn rowFn)
{
  using namespace Work;

  m_store->run([this, shard, un, rowFn = ZuMv(rowFn)]() mutable {
    if (m_store->m_terminal || m_store->stopping()) {
      rowFn(RowResult{ZeEXCEPT(Error, "ZdbPQ", ([id = m_id](auto &s, const auto &) {
	s << "recover(" << id << ") failed - store unavailable";
      }))});
      return;
    }
    m_store->enqueue(TblQuery{this,
      Query{Recover{shard, un, ZuMv(rowFn)}}, false, true});
  });
}
int StoreTbl::recover_send(Work::Recover &recover)
{
  Tuple params = { Value{UInt8{recover.shard}}, Value{UInt64{recover.un}} };
  IDAlloc();
  id << m_stmtID << "_recover";
  return m_store->sendPrepared<SendState::Flush>(id, params);
}
void StoreTbl::recover_rcvd(Work::Recover &recover, PGresult *res)
{
  if (!recover.rowFn) return; // recover failed

  find_rcvd_<true>(recover.rowFn, recover.found, res);
}
void StoreTbl::recover_failed(Work::Recover &recover, ZeException e)
{
  if (!recover.found) find_failed_(ZuMv(recover.rowFn), ZuMv(e));
}

void StoreTbl::write(ZmRef<IOBuf> buf, CommitFn commitFn)
{
  /* ZiLOG(Debug, "ZdbPQ", ([buf = buf.ptr()](auto &s) {
    s << "buf=" << ZuBoxPtr(buf).hex();
  })); */

  using namespace Work;

  m_store->run([this, buf = ZuMv(buf), commitFn = ZuMv(commitFn)]() mutable {
    if (m_store->m_failed || m_store->stopping() || m_store->m_startFn) {
      if (commitFn)
	commitFn(ZuMv(buf), CommitResult{
	  ZeEXCEPT(Error, "ZdbPQ", ([id = m_id](auto &s, const auto &) {
	    s << "write(" << id << ") failed - store unavailable";
	  }))});
      return;
    }
    m_store->enqueue(TblQuery{this,
      Query{Write{ZuMv(buf), ZuMv(commitFn)}}, true, false});
  });
}
int StoreTbl::write_send(Work::Write &write)
{
  /* ZiLOG(Debug, "ZdbPQ", ([buf = write.buf.ptr()](auto &s) {
    s << "buf=" << ZuBoxPtr(buf).hex();
  })); */

  auto record = record_(msg_(write.buf->hdr()));
  auto shard = record.get<Msg::ZfField(Record, shard)>();
  auto un = record.get<Msg::ZfField(Record, un)>();
  auto sn = record.get<Msg::ZfField(Record, sn)>();

  if (!write.mrd) {
    auto &maxUN = m_maxUN[shard];
    if (maxUN != ZdbNullUN() && un <= maxUN) {
      write.commitFn(ZuMv(write.buf), CommitResult{});
      return SendState::Unsent;
    }
  }

  /* ZiLOG(Debug, "ZdbPQ", ([un, sn, vn = record.get<Msg::ZfField(Record, vn)>()](auto &s) {
    s << "UN=" << un << " SN=" << ZuBoxed(sn) << " VN=" << vn;
  })); */

  if (write.mrd) {
    IDAlloc();
    ParamAlloc(3);
    id << m_stmtID << "_mrd";
    new (params.push()) Value{UInt8{shard}};
    new (params.push()) Value{UInt64{un}};
    new (params.push()) Value{UInt128{sn}};
    return m_store->sendPrepared<SendState::Sync>(id, params);
  }

  Zfb::TableView fbo{Zfb::root(record.get<Msg::ZfField(Record, data)>())};
  if (!record.get<Msg::ZfField(Record, vn)>()) { // insert
    auto nParams = m_xFields.length() + 4; // +4 for shard, un, sn, vn
    IDAlloc();
    ParamAlloc(nParams);
    nParams -= 4;
    VarAlloc(nParams, m_xFields, fbo, write);
    id << m_stmtID << "_ins";
    new (params.push()) Value{UInt8{shard}};
    new (params.push()) Value{UInt64{un}};
    new (params.push()) Value{UInt128{sn}};
    new (params.push()) Value{Int64{record.get<Msg::ZfField(Record, vn)>()}};
    loadTuple(
      params, ZuSpan(varBuf.data(), varBuf.size()), varBufParts.cspan(),
      m_store->oids(), nParams, m_xFields, m_xFields, fbo);
    return m_store->sendPrepared<SendState::Sync>(id, params);
  } else if (record.get<Msg::ZfField(Record, vn)>() > 0) { // update
    auto nParams = m_xUpdFields.length() + 3; // +3 for un, sn, vn
    IDAlloc();
    ParamAlloc(nParams);
    nParams -= 3;
    VarAlloc(nParams, m_xUpdFields, fbo, write);
    id << m_stmtID << "_upd";
    new (params.push()) Value{UInt64{un}};
    new (params.push()) Value{UInt128{sn}};
    new (params.push()) Value{Int64{record.get<Msg::ZfField(Record, vn)>()}};
    loadTuple(
      params, ZuSpan(varBuf.data(), varBuf.size()), varBufParts.cspan(),
      m_store->oids(), nParams, m_xFields, m_xUpdFields, fbo);
    return m_store->sendPrepared<SendState::Sync>(id, params);
  } else { // delete
    auto nParams = m_xKeys[0].fields.length();
    IDAlloc();
    ParamAlloc(nParams);
    VarAlloc(nParams, m_xKeys[0].fields, fbo, write);
    id << m_stmtID << "_del";
    loadTuple(
      params, ZuSpan(varBuf.data(), varBuf.size()), varBufParts.cspan(),
      m_store->oids(), nParams, m_xFields, m_xKeys[0].fields, fbo);
    return m_store->sendPrepared<SendState::Sync>(id, params);
  }
}
void StoreTbl::write_rcvd(Work::Write &write, PGresult *res)
{
  /* ZiLOG(Debug, "ZdbPQ", ([buf = write.buf.ptr(), res](auto &s) {
    s << "buf=" << ZuBoxPtr(buf).hex() << " res=" << ZuBoxPtr(res).hex();
  })); */

  if (!write.buf) return; // write failed

  auto record = record_(msg_(write.buf->hdr()));
  if (res) {
    if (!write.mrd) {
      ZuCSpan tuples{PQcmdTuples(res)};
      if (!record.get<Msg::ZfField(Record, vn)>()) {
	write.skipped = tuples == "0";
      } else if (tuples != "1") {
	write_failed(write, ZeEXCEPT(Error, "ZdbPQ", ([
	  operation = ZeString{record.get<Msg::ZfField(Record, vn)>() > 0 ? "update" : "delete"}
	](auto &s) {
	  s << operation << " failed - primary key missing";
	})));
	return;
      }
    }
    if (write.mrd || (record.get<Msg::ZfField(Record, vn)>() >= 0 && !write.skipped)) {
      auto shard = record.get<Msg::ZfField(Record, shard)>();
      auto un = record.get<Msg::ZfField(Record, un)>();
      auto sn = record.get<Msg::ZfField(Record, sn)>();
      m_maxUN[shard] = un;
      if (m_maxSN == ZdbNullSN() || sn > m_maxSN) m_maxSN = sn;
    }
    return;
  }
  if ((record.get<Msg::ZfField(Record, vn)>() < 0 || write.skipped) && !write.mrd) {
    // Preserve the stream position when no row carries this UN.

    /* ZiLOG(Debug, "ZdbPQ", (
      [vn = record.get<Msg::ZfField(Record, vn)>(), mrd = write.mrd](auto &s) {
	s << "VN=" << vn << " mrd=" << mrd;
      })); */

    if (m_store->m_failed) {
      write_failed(write, ZeEXCEPT(Error, "ZdbPQ", "PostgreSQL store has failed"));
      return;
    }
    using namespace Work;
    m_store->enqueue(TblQuery{this,
      Query{Write{ZuMv(write.buf), ZuMv(write.commitFn), true}}, true, false});
  } else {
    if (!write.mrd) {
      // An inserted or updated tuple may take new space even while
      // PostgreSQL retains the old version for MVCC and reuses pages later.
      auto payload = record.get<Msg::ZfField(Record, data)>().length();
      auto bytes = uint64_t(payload) + sizeof(uint64_t)*(4 + m_xKeys.length());
      m_sizeBytes += bytes;
      m_store->sizeChanged(0, bytes);
    }
    write.commitFn(ZuMv(write.buf), CommitResult{});
  }
}
void StoreTbl::write_failed(Work::Write &write, ZeException e)
{
  // ZiLOG(Debug, "ZdbPQ", ([e = ZuMv(e)](auto &s) { s << e; }));

  m_store->m_failed = true;
  auto buf = ZuMv(write.buf);
  if (auto commitFn = ZuMv(write.commitFn))
    commitFn(ZuMv(buf), CommitResult{ZuMv(e)});
}

} // ZdbPQ

Zdb_::Store *ZdbStore()
{
  return new ZdbPQ::Store{};
}
