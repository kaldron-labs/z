//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuDerive.hh>
#include <string.h>
#include <stdlib.h>

#include <zof/ZuDateTime.hh>
#include <zof/ZuPtr.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>
#include <zof/ZtPlatform.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmGuard.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmPLock.hh>
#include <zof/ZmQueue.hh>
#include <zof/ZmTime.hh>
#include <zof/ZmVHeap.hh>


#include <zof/ZiAssert.hh>
#include <zof/ZiDir.hh>
#include <zof/ZiPIDFile.hh>
#include <zof/ZiMultiplex.hh>

#include <zof/ZtcApp.hh>
#include <zof/ZtcAlert.hh>
#include <zof/ZtcFB.hh>
#include <zof/ZtcFilter.hh>
#include <zof/ZtcMsg.hh>
#include <zof/ZtcRing.hh>

namespace Ztc {

namespace App_ {

// These frames travel through shared rings and alert files.
class Frame : public ZmObject, public ZmHeap<Frame> {
friend inline ZuStringT<"Ztc.App.Frame"> ZmHeapID(Frame *);

public:
  static constexpr auto Align = Ztc::Builder::Align;

  explicit Frame(unsigned length) :
    m_bytes(0, uint64_t(length) + Align - 1),
    m_offset{unsigned((-(uintptr_t(m_bytes.data()) + sizeof(Hdr))) & (Align - 1))},
    m_length{length} { }

  Frame(Zfb::Buffer bytes, unsigned offset, unsigned length) :
    m_bytes{ZuMv(bytes)}, m_offset{offset}, m_length{length} { }

  static ZmRef<Frame> copy(const void *data, unsigned length) {
    ZmRef<Frame> frame = new Frame{length};
    memcpy(frame->data(), data, length);
    return frame;
  }

  uint8_t *data() { return m_bytes.data() + m_offset; }
  const uint8_t *data() const { return m_bytes.data() + m_offset; }
  unsigned length() const { return m_length; }
  ZuBSpan bytes() const { return {data(), length()}; }
  const Hdr *hdr() const { return reinterpret_cast<const Hdr *>(data()); }

private:
  Zfb::Buffer m_bytes;
  unsigned m_offset;
  unsigned m_length;
};

class FrameBuilder {
  using Storage = Zfb::ArrayStorage<Frame::Align>;

public:
  auto &builder() {
    m_builder.reset();
    return m_builder;
  }

  ZuBSpan finish(Zfb::Offset root) {
    if (!m_builder.finish(root)) return {};
    unsigned length = m_builder.size();
    if (length > AppCf::DefltMaxFrame - sizeof(Hdr)) return {};
    auto header = m_builder.push(sizeof(Hdr));
    if (!header) return {};
    new (header) Hdr{uint32_t(length)};
    return {header, m_builder.size()};
  }

  ZmRef<Frame> take(Zfb::Offset root) {
    auto bytes = finish(root);
    if (!bytes) return {};
    unsigned offset = bytes.data() - m_bytes.data();
    return new Frame{ZuMv(m_bytes), offset, unsigned(bytes.length())};
  }

private:
  Zfb::Buffer m_bytes;
  Storage m_storage{m_bytes};
  Zfb::Builder<Storage> m_builder{m_storage, Frame::Align};
};

template <typename T, ZuString HeapID>
using Samples = ZtArray<T, ZtArrayHeapID<HeapID>>;

template <typename T>
struct Observation {
  uint64_t	captureNs = Zm::monotonicNS();
  T		value;
};

template <typename T, ZuString HeapID>
using Observations = Samples<Observation<T>, HeapID>;

using HeapSamples = Observations<HeapTelemetry, "Ztc.App.HeapSamples">;
using HashSamples = Observations<HashTelemetry, "Ztc.App.HashSamples">;
using ThreadSamples = Observations<ThreadTelemetry, "Ztc.App.ThreadSamples">;
using MxSamples = Observations<MxTelemetry, "Ztc.App.MxSamples">;
using QueueSamples = Observations<QueueTelemetry, "Ztc.App.QueueSamples">;
using HubSamples = Observations<HubTelemetry, "Ztc.App.HubSamples">;
using LinkSamples = Observations<LinkTelemetry, "Ztc.App.LinkSamples">;
using PoolSamples = Observations<PoolTelemetry, "Ztc.App.PoolSamples">;
using DBSamples = Observations<DBTelemetry, "Ztc.App.DBSamples">;
using DBHostSamples = Observations<DBHostTelemetry, "Ztc.App.DBHostSamples">;
using DBTableSamples = Observations<DBTableTelemetry, "Ztc.App.DBTableSamples">;

using SubKey = uint64_t;
using DueKey = ZuTuple<ZuTime, uint64_t>;

struct PendingAlert {
  ZmRef<Frame>	frame;
  uint64_t		seqNo = 0;
  uint32_t		date = 0;

  explicit operator bool() const { return bool(frame); }
};

using AlertFrames = ZmQueue<PendingAlert,
  ZmQueueHeapID<"Ztc.App.AlertPending">>;

struct Subscription_ {
  Pending_		*snapshot = nullptr;
  Filter_::Filter	filter;
  ZuTime		due;
  uint64_t		seqNo = 0;
  uint64_t		order = 0;
  uint32_t		interval = 0;
  Group::T		group = Group::Heap;
  AlertFrames		pending;
  uint64_t		highSeqNo = 0;
  uint64_t		replaySeqNo = 0;
  uint32_t		highDate = 0;
  uint32_t		replayDate = 0;
  uint32_t		openDate = 0;
  ZiFile		replayData;
  ZiFile		replayIndex;
  bool			running = false;
  bool			dirty = false;
  bool			replaying = false;
  bool			oneShot = false;
  bool			replayFailed = false;
};

struct PendingData {
  Subscription_	*sub = nullptr;
  uint64_t		seqNo = 0;
  uint64_t		captureNs = 0;
  uint32_t		offset = 0;
  uint8_t		stage = 0;
  Group::T		group = Group::Heap;
  HeapSamples		heaps;
  HashSamples		hashes;
  ThreadSamples		threads;
  MxSamples		mxs;
  QueueSamples		queues;
  HubSamples		hubs;
  LinkSamples		links;
  PoolSamples		pools;
  DBSamples		dbs;
  DBHostSamples		hosts;
  DBTableSamples	tables;
  Observation<AppTelemetry> app{0, {}};
  bool			appCaptured = false;
  bool			incomplete = false;
};

static uint64_t pendingKey(const PendingData &data)
{
  return data.seqNo;
}

using PendingNTP = ZmRBTreeKey<pendingKey,
  ZmRBTreeNode<PendingData,
    ZmRBTreeUnique<true, ZmRBTreeLock<ZmNoLock, ZmRBTreeShadow<>>>>>;

class Pending_ : public ZmRBTree_Node<PendingData, PendingNTP, Pending_>,
    public ZmHeap<Pending_> {
friend inline ZuStringT<"Ztc.App.Pending"> ZmHeapID(Pending_ *);
};

using PendingIdx = ZmRBTree<PendingData, PendingNTP, Pending_>;

static SubKey subKey(const Subscription_ &sub)
{
  return sub.seqNo;
}

static DueKey dueKey(const Subscription_ &sub)
{
  return {sub.due, sub.order};
}

using SubDueIdx = ZmRBTree<Subscription_,
  ZmRBTreeKey<dueKey,
    ZmRBTreeNode<Subscription_,
      ZmRBTreeUnique<true,
	ZmRBTreeShadow<>>>>>;

using SubIdx = ZmRBTree<SubDueIdx::Node,
  ZmRBTreeKey<subKey,
    ZmRBTreeNode<SubDueIdx::Node,
      ZmRBTreeUnique<true,
	ZmRBTreeHeapID<"Ztc.App.SubIdx">>>>>;

using Subscription = SubIdx::Node;
using SubDueSets =
  ZtArray<SubDueIdx, ZtArrayHeapID<"Ztc.App.SubDueIdx">>;
// Alert frames are shared with the writer through a separate queue node.
using AlertTail = ZmQueue<ZmRef<Frame>,
  ZmQueueHeapID<"Ztc.App.AlertTail">>;

class AlertStore {
public:
  using LoadResult = Alert_::LoadResult;

  void init(
      Zi::Path prefix, ZuID id, uint32_t maxFrame, unsigned retention) {
    m_prefix = ZuMv(prefix);
    m_id = ZuMv(id);
    m_maxFrame = maxFrame;
    m_retention = retention;
  }

  bool start(ZuTime now) {
    close();
    if (!m_prefix) return true;
    ZuDateTime date{now};
    bool ok = true;
    for (unsigned i = 0; i < m_retention; ++i) {
      unsigned yyyymmdd = unsigned(date.yyyymmdd());
      if (exists(yyyymmdd) && !check(yyyymmdd)) ok = false;
      --date.julian();
    }
    ++date.julian();
    if (!removeBefore(unsigned(date.yyyymmdd()))) ok = false;
    return ok;
  }

  void close() {
    m_data.close();
    m_index.close();
    m_date = 0;
    m_count = 0;
    m_offset = 0;
    m_usable = true;
  }

  static bool validDate(uint32_t date) {
    return Alert_::validDate(date);
  }

  static uint32_t addDays(uint32_t date, int days) {
    return Alert_::addDays(date, days);
  }

  uint32_t earliest(uint32_t date) const {
    return addDays(date, 1 - int(m_retention));
  }

  bool latest(ZuTime now, uint32_t &date, uint64_t &nextSeqNo) const {
    if (!m_prefix) return false;
    ZuDateTime candidate{now};
    for (unsigned i = 0; i < m_retention; ++i) {
      uint32_t date_ = uint32_t(candidate.yyyymmdd());
      ZiFile index;
      if (index.open(indexPath(date_), ZiFile::ReadOnly | ZiFile::GC) == Zi::OK) {
	Zi::Offset size = index.size();
	if (size >= Zi::Offset(sizeof(uint64_t))) {
	  date = date_;
	  nextSeqNo = uint64_t(size) / sizeof(uint64_t);
	  return true;
	}
      }
      --candidate.julian();
    }
    return false;
  }

  bool prepare(uint32_t date, uint64_t &seqNo) {
    if (date == m_date) {
      seqNo = m_count;
      return m_usable;
    }
    m_data.close();
    m_index.close();
    m_date = date;
    m_count = 0;
    m_offset = 0;
    m_usable = true;
    if (!m_prefix) {
      seqNo = 0;
      return true;
    }
    m_usable = open(date, true) && validate(m_data, m_index, date,
      m_count, m_offset, true);
    seqNo = m_count;
    if (!m_usable) diag(date, "partition is unusable");
    bool retentionOK = rotateRetention(date);
    return m_usable && retentionOK;
  }

  bool append(const Frame *frame, uint64_t seqNo) {
    if (!m_prefix) return true;
    if (!m_usable || !m_data || !m_index || seqNo != m_count)
      return false;
    if (frame->length() > m_maxFrame || m_offset < 0 ||
	uint64_t(m_offset) > UINT64_MAX - frame->length()) {
      fail("invalid frame length or file offset");
      return false;
    }
    Zi::Offset offset = m_offset;
    if (m_data.pwrite(offset, frame->data(), frame->length()) != Zi::OK) {
      fail("data write failed");
      return false;
    }
    if (seqNo > uint64_t(INT64_MAX) / sizeof(uint64_t)) {
      fail("index offset overflow");
      return false;
    }
    ZuLittleEndian<uint64_t> index{uint64_t(offset)};
    if (m_index.pwrite(
	  Zi::Offset(seqNo * sizeof(index)), &index, sizeof(index)) != Zi::OK) {
      fail("index write failed");
      return false;
    }
    m_offset += frame->length();
    ++m_count;
    return true;
  }

  LoadResult::T load(
      uint32_t date, uint64_t seqNo, ZmRef<Frame> &frame,
      ZiFile &data, ZiFile &index, uint32_t &openDate) const {
    if (!m_prefix) return LoadResult::Missing;
    if (seqNo > uint64_t(INT64_MAX) / sizeof(uint64_t))
      return LoadResult::Missing;
    if (date != openDate) {
      data.close();
      index.close();
      openDate = 0;
      if (data.open(dataPath(date), ZiFile::ReadOnly | ZiFile::GC) != Zi::OK ||
	  index.open(indexPath(date), ZiFile::ReadOnly | ZiFile::GC) != Zi::OK) {
	data.close();
	index.close();
	return LoadResult::Missing;
      }
      openDate = date;
    }
    Zi::Offset indexSize = index.size();
    Zi::Offset dataSize = data.size();
    if (indexSize < 0 || dataSize < 0) return LoadResult::IOError;
    if (seqNo >= uint64_t(indexSize / sizeof(uint64_t)))
      return LoadResult::Missing;
    ZuLittleEndian<uint64_t> offset;
    if (index.pread(
	  Zi::Offset(seqNo * sizeof(offset)), &offset, sizeof(offset)) !=
	int(sizeof(offset)))
      return LoadResult::IOError;
    return loadFrame(data, dataSize, uint64_t(offset), date, seqNo, frame);
  }

private:
  static void diag(uint32_t date, ZuCSpan message) {
    ZiLOG(Error, "Ztc.App", ([date, message = ZeString{message}](auto &s) {
      s << "alert partition " << date << ": " << message;
    }));
  }

  void fail(ZuCSpan message) {
    m_usable = false;
    diag(m_date, message);
  }

  Zi::Path dataPath(uint32_t date) const {
    Zi::Path path{m_prefix};
    path << '.' << date << ".data";
    return path;
  }
  Zi::Path indexPath(uint32_t date) const {
    Zi::Path path{m_prefix};
    path << '.' << date << ".index";
    return path;
  }

  bool exists(uint32_t date) const {
    return ZiStat{dataPath(date)}.exists() || ZiStat{indexPath(date)}.exists();
  }

  bool remove(uint32_t date) const {
    ZeError e;
    auto remove_ = [&e](const Zi::Path &path) {
      if (!ZiStat{path}.exists()) return true;
      return ZiFile::remove(path, &e) == Zi::OK;
    };
    return remove_(dataPath(date)) && remove_(indexPath(date));
  }

  bool partitionDate(const Zi::Path &name, uint32_t &date) const {
    Zi::Path leaf = ZiFile::leafname(m_prefix);
    unsigned prefix = leaf.length();
    unsigned length = name.length();
    if ((length != prefix + 14 && length != prefix + 15) ||
	!name.match(leaf) || name[prefix] != '.') return false;
    const auto *ptr = name.data() + prefix + 1;
    uint32_t value = 0;
    for (unsigned i = 0; i < 8; ++i) {
      if (ptr[i] < '0' || ptr[i] > '9') return false;
      value = value * 10 + unsigned(ptr[i] - '0');
    }
    ZuSpan suffix{ptr + 8, length - prefix - 9};
#ifdef _WIN32
    if (suffix != L".data" && suffix != L".index") return false;
#else
    if (suffix != ".data" && suffix != ".index") return false;
#endif
    if (!validDate(value)) return false;
    date = value;
    return true;
  }

  bool removeBefore(uint32_t first) const {
    ZiDir dir;
    if (dir.open(ZiFile::dirname(m_prefix)) != Zi::OK) return false;
    bool ok = true;
    Zi::Path name;
    for (;;) {
      int result = dir.read(name);
      if (result == Zi::EndOfFile) break;
      if (result != Zi::OK) return false;
      uint32_t date = 0;
      if (partitionDate(name, date) && date < first && !remove(date))
	ok = false;
    }
    return ok;
  }

  bool rotateRetention(uint32_t date) const {
    ZuDateTime expiry{
      ZuDateTime::YYYYMMDD{date}, ZuDateTime::HHMMSS{0}};
    expiry.julian() -= int(m_retention);
    return remove(unsigned(expiry.yyyymmdd()));
  }

  bool open(uint32_t date, bool create) {
    unsigned flags = ZiFile::GC | (create ? ZiFile::Create : 0);
    if (m_data.open(dataPath(date), flags) != Zi::OK) return false;
    if (m_index.open(indexPath(date), flags) != Zi::OK) {
      m_data.close();
      return false;
    }
    return true;
  }

  bool check(uint32_t date) {
    ZiFile data;
    ZiFile index;
    unsigned flags = ZiFile::GC | ZiFile::Create;
    if (data.open(dataPath(date), flags) != Zi::OK ||
	index.open(indexPath(date), flags) != Zi::OK) {
      diag(date, "open failed");
      return false;
    }
    uint64_t count = 0;
    Zi::Offset offset = 0;
    bool ok = validate(data, index, date, count, offset, true);
    if (!ok) diag(date, "validation failed");
    return ok;
  }

  LoadResult::T loadFrame(
      ZiFile &data, Zi::Offset dataSize, uint64_t offset,
      uint32_t date, uint64_t seqNo, ZmRef<Frame> &frame) const {
    if (offset > uint64_t(dataSize) ||
	uint64_t(dataSize) - offset < sizeof(Hdr))
      return LoadResult::Incomplete;
    Hdr hdr;
    if (data.pread(Zi::Offset(offset), &hdr, sizeof(hdr)) != int(sizeof(hdr)))
      return LoadResult::IOError;
    uint64_t total = sizeof(Hdr) + uint32_t(hdr.length);
    if (total > m_maxFrame || total > unsigned(INT_MAX))
      return LoadResult::Corrupt;
    if (total > uint64_t(dataSize) - offset)
      return LoadResult::Incomplete;
    ZmRef<Frame> loaded = new Frame{unsigned(total)};
    if (data.pread(
	  Zi::Offset(offset), loaded->data(), unsigned(total)) != int(total))
      return LoadResult::IOError;
    auto root = msg(loaded->hdr());
    if (!root || msgBody(root).tag() != Body::Telemetry)
      return LoadResult::Corrupt;
    auto telemetry = msgBody(root).get<Body::Telemetry>();
    auto value = telemetry.get<ZfField(Telemetry, value)>();
    if (value.tag() != TelemetryBody::AlertTelemetry)
      return LoadResult::Corrupt;
    auto alert = value.get<TelemetryBody::AlertTelemetry>();
    if (telemetry.get<ZfField(Telemetry, id)>() != m_id ||
	telemetry.get<ZfField(Telemetry, seqNo)>() ||
	alert.get<ZfField(AlertTelemetry, date)>() != date ||
	alert.get<ZfField(AlertTelemetry, seqNo)>() != seqNo)
      return LoadResult::Corrupt;
    frame = ZuMv(loaded);
    return LoadResult::OK;
  }

  bool validate(
      ZiFile &data, ZiFile &index, uint32_t date,
      uint64_t &count, Zi::Offset &dataEnd, bool recover) const {
    struct IO {
      const AlertStore	*store;
      ZiFile		*dataFile;
      ZiFile		*indexFile;
      uint32_t		date;
      bool		doRecover;
      Zi::Offset	dataSize_;
      Zi::Offset	indexSize_;

      Zi::Offset dataSize() const { return dataSize_; }
      Zi::Offset indexSize() const { return indexSize_; }
      bool index(uint64_t seqNo, uint64_t &value) {
	ZuLittleEndian<uint64_t> offset;
	if (indexFile->pread(Zi::Offset(seqNo * sizeof(offset)),
	      &offset, sizeof(offset)) != int(sizeof(offset))) return false;
	value = uint64_t(offset);
	return true;
      }
      LoadResult::T frame(uint64_t seqNo, uint64_t offset, unsigned &length) {
	ZmRef<Frame> frame;
	auto result = store->loadFrame(
	  *dataFile, dataSize_, offset, date, seqNo, frame);
	if (result == LoadResult::OK) length = frame->length();
	return result;
      }
      bool truncateData(Zi::Offset offset) {
	return !doRecover || dataFile->truncate(offset) == Zi::OK;
      }
      bool truncateIndex(Zi::Offset offset) {
	return !doRecover || indexFile->truncate(offset) == Zi::OK;
      }
    } io{
      this, &data, &index, date, recover, data.size(), index.size()};
    return Alert_::recover(io, count, dataEnd);
  }

  Zi::Path	m_prefix;
  ZuID		m_id;
  ZiFile	m_data;
  ZiFile	m_index;
  uint64_t	m_count = 0;
  Zi::Offset	m_offset = 0;
  uint32_t	m_date = 0;
  uint32_t	m_maxFrame = 0;
  unsigned	m_retention = 0;
  bool		m_usable = true;
};

class IngressData;

class AlertEvent final :
    private ZmVHeap<"Ztc.App.AlertEvent">, public ZmObject {
  using Heap = ZmVHeap<"Ztc.App.AlertEvent">;

public:
  static void *operator new(size_t size, unsigned length) {
    return Heap::valloc(size + length);
  }
  static void operator delete(void *ptr) { Heap::vfree(ptr); }
  static void operator delete(void *ptr, unsigned) { Heap::vfree(ptr); }

  AlertEvent(
      ZuCSpan message_, const ZeEventInfo &info, unsigned length_) :
      time{info.time}, tid{uint64_t(info.tid)}, length{length_},
      severity{info.severity} {
    if (length) memcpy(messageData(), message_.data(), length);
  }

  ZuCSpan message() const { return {messageData(), length}; }

  char *messageData() { return reinterpret_cast<char *>(this + 1); }
  const char *messageData() const {
    return reinterpret_cast<const char *>(this + 1);
  }

  IngressData	*ingress = nullptr;
  ZuTime	time;
  uint64_t	tid = 0;
  unsigned	length = 0;
  int8_t	severity = 0;
};

class IngressData : public ZmObject {
  using Lock = ZmPLock;
  using Guard = ZmGuard<Lock>;

public:
  IngressData(unsigned maxMessage) : m_maxMessage{maxMessage} { }

  void open(App *app) {
    Guard guard(m_lock);
    m_target = app;
  }
  void close(App *app) {
    Guard guard(m_lock);
    if (m_target == app) m_target = nullptr;
  }
  void accept(ZeLogBuf &buf, const ZeEventInfo &info) {
    unsigned length = buf.length();
    if (length > m_maxMessage) length = m_maxMessage;
    ZmRef<AlertEvent> event =
      new (length) AlertEvent{buf, info, length};
    Guard guard(m_lock);
    App *app = m_target;
    if (!app || !app->admit_()) return;
    event->ingress = this;
    ++m_accepted;
    app->scheduler_()->run([app, event = ZuMv(event)]() mutable {
      app->alert_(ZuMv(event));
      app->postedDone();
    }, app->config().workerThread);
  }
  void done() {
    Guard guard(m_lock);
    ZmAssert(m_accepted);
    --m_accepted;
  }
  bool drained() const {
    Guard guard(m_lock);
    return !m_accepted;
  }

private:
  mutable Lock	m_lock;
  App		*m_target = nullptr;
  const unsigned m_maxMessage;
  unsigned	m_accepted = 0;
};

class Ingress : public ZmHeap<Ingress>, public IngressData {
friend inline ZuStringT<"Ztc.App.Ingress"> ZmHeapID(Ingress *);

public:
  using IngressData::IngressData;
};

class AlertSink : public ZmHeap<AlertSink>, public ZiSink {
friend inline ZuStringT<"Ztc.App.AlertSink"> ZmHeapID(AlertSink *);

public:
  AlertSink(ZmRef<Ingress> ingress) :
    ZiSink{ZiSinkType::Lambda}, m_ingress{ZuMv(ingress)} { }

  void pre(ZeLogBuf &, const ZeEventInfo &) { }
  void post(ZeLogBuf &buf, const ZeEventInfo &info) {
    m_ingress->accept(buf, info);
  }
  void age() { }

private:
  ZmRef<Ingress>	m_ingress;
};

struct StateData {
  Zi::Name		telName;
  Zi::Path		pidName;
  ZuUnion<void, ZiPIDFile> pidFile;
  Ring			reqRing;
  ZmAtomic<unsigned>	reqStop = 0;
  Ring			telRing;
  ZuBSpan		appPending;

  FrameBuilder		frame;
  // The startup frame can be published while a reply already borrows frame.
  FrameBuilder		initialFrame;
  PendingIdx		pending;
  // Retain one idle snapshot per group, independent of the pending limit.
  ZuPtr<Pending_>	idle[Group::Alert];
  SubIdx		subs;
  SubDueSets		due;
  Samples<Ztc::Mx *, "Ztc.App.UnnamedMxs"> unnamedMxs;
  AlertTail		tail;
  AlertStore		store;
  ZmRef<Ingress>	ingress;
  ZmScheduler::Timer	timer;
  ZuTime		timerDeadline;
  uint64_t		timerGeneration = 0;
  uint64_t		nextOrder = 0;
  uint64_t		minReqSeqNo = 0;
  uint64_t		alertSeqNo = 0;
  uint32_t		alertDate = 0;
  bool			degraded = false;
  bool			reqExited = true;
  bool			draining = false;
  bool			drainPosted = false;

  StateData() {
    unsigned n = unsigned(Group::Alert);
    due.size(n);
    for (unsigned i = 0; i < n; ++i)
      new (due.push()) SubDueIdx;
  }

  void releaseSnapshot(Pending_ *snapshot) {
    pending.delNode(snapshot);
    auto &slot = idle[unsigned(snapshot->group)];
    if (slot) {
      delete snapshot;
      return;
    }
    snapshot->sub = nullptr;
    snapshot->heaps.clear();
    snapshot->hashes.clear();
    snapshot->threads.clear();
    snapshot->mxs.clear();
    snapshot->queues.clear();
    snapshot->hubs.clear();
    snapshot->links.clear();
    snapshot->pools.clear();
    // Keep the DB rows' thread-vector storage for the next DB snapshot.
    snapshot->hosts.clear();
    snapshot->tables.clear();
    slot = snapshot;
  }
};

class State : public ZmHeap<State>, public StateData {
friend inline ZuStringT<"Ztc.App.State"> ZmHeapID(State *);
};

Subscription *earliest(State *state)
{
  Subscription *earliest_ = nullptr;
  unsigned n = state->due.length();
  for (unsigned i = 0; i < n; ++i) {
    auto candidate = static_cast<Subscription *>(
      state->due[i].minimumPtr());
    if (candidate && (!earliest_ || candidate->due < earliest_->due))
      earliest_ = candidate;
  }
  return earliest_;
}

ZmPLock appLock;
App *activeApp = nullptr;

bool claim(App *app)
{
  ZmGuard<ZmPLock> guard(appLock);
  if (activeApp) return false;
  activeApp = app;
  return true;
}

void release(App *app)
{
  ZmGuard<ZmPLock> guard(appLock);
  if (activeApp == app) activeApp = nullptr;
}

void warmSamples()
{
  HeapSamples{}.size(1);
  HashSamples{}.size(1);
  ThreadSamples{}.size(1);
  MxSamples{}.size(1);
  QueueSamples{}.size(1);
  HubSamples{}.size(1);
  LinkSamples{}.size(1);
  PoolSamples{}.size(1);
  DBSamples{}.size(1);
  DBHostSamples{}.size(1);
  DBTableSamples{}.size(1);
}

ZuTime interval(uint32_t millisecs)
{
  return {
    int64_t(millisecs / 1000),
    int32_t(millisecs % 1000) * 1000000};
}

template <typename Index, typename Key, typename Value>
void indexAdd(Index &index, Key &&key, Value *value)
{
  if (auto prior = index.findVal(key)) {
    ZmAssert(prior == value);
    return;
  }
  auto node = new Index::Node{
    ZuFwdTuple(ZuFwd<Key>(key), value)};
  index.addNode(node);
}

template <typename Index, typename Key, typename Value>
void indexDel(Index &index, const Key &key, Value *value)
{
  if (auto prior = index.delVal(key)) ZmAssert(prior == value);
}

template <typename Index, typename Key>
void indexWarm(Index &index, Key &&key)
{
  index.add(key, nullptr);
  index.del(key);
}

} // App_

namespace App_ {

template <typename T>
ZuBSpan telemetryFrame(
    FrameBuilder &frame, ZuCSpan id, uint64_t seqNo,
    unsigned type, const Observation<T> &sample)
{
  auto &fbb = frame.builder();
  auto nested = fbb.startNested();
  auto id_ = fbb.string(id);
  auto value =
    Zfb::save<ZuFacet::FB, ZfFieldFilter::All>(fbb, sample.value);
  auto telemetry =
    saveTelemetry(fbb, id_, seqNo, type, value, sample.captureNs);
  return frame.finish(saveMsg(fbb, nested, Body::Telemetry, telemetry));
}

ZuBSpan shutdownFrame(FrameBuilder &frame, ZuCSpan id)
{
  auto &fbb = frame.builder();
  auto nested = fbb.startNested();
  auto id_ = fbb.string(id);
  auto value = Zfb::save(fbb, Shutdown{});
  auto telemetry = saveTelemetry(fbb, id_, 0,
    TelemetryBody::Shutdown, value);
  return frame.finish(saveMsg(fbb, nested, Body::Telemetry, telemetry));
}

ZmRef<Frame> alertFrame(uint64_t seqNo, const Frame *canonical)
{
  auto frame = Frame::copy(canonical->data(), canonical->length());
  auto root = msg_(frame->hdr());
  auto telemetry = msgBody(root).get<Body::Telemetry>();
  auto field = telemetry.field<ZfField(Telemetry, seqNo)>();
  if (ZuUnlikely(!field)) return {};
  Zfb::write<uint64_t>(const_cast<uint8_t *>(field), seqNo);
  return frame;
}

template <typename S, typename C>
void copySamples(S &samples, const C &captures, uint64_t captureNs)
{
  using T = ZuDecay<decltype(captures[0])>;
  unsigned n = captures.length();
  samples.ensure(n);
  for (unsigned i = 0; i < n; ++i)
    new (samples.push()) Observation<T>{captureNs, captures[i]};
}

template <unsigned Mode_>
bool matchText(ZuCSpan pattern, ZuCSpan value)
{
  if constexpr (Mode_ == Filter_::Mode::All) return true;
  if constexpr (Mode_ == Filter_::Mode::Exact)
    return value.exact(pattern);
  return value.match(pattern);
}

template <unsigned TypeMode, unsigned OwnerMode, unsigned IDMode,
  typename Key>
bool queueMatch(const Filter_::Filter &filter, const Key &key)
{
  if constexpr (TypeMode == Filter_::Mode::Exact)
    if (key.template p<2>() != QueueType::T(filter.value0()))
      return false;
  return
    matchText<OwnerMode>(filter.text1(), key.template p<0>()) &&
    matchText<IDMode>(filter.text2(), key.template p<1>());
}

template <typename Samples_, typename Owner, typename Key>
void captureQueue(Samples_ &samples, Owner *owner, const Key &selected)
{
  owner->allQueues({[&samples, &selected](Ztc::Queue *queue) {
    auto key = queue->telKey();
    if (key.p<0>() != selected.template p<0>() ||
	key.p<1>() != selected.template p<1>() ||
	key.p<2>() != selected.template p<2>()) return;
    auto data = new (samples.push()) App_::Observation<QueueTelemetry>;
    queue->telemetry(data->value);
    if constexpr (ZuIsSame<Owner, Ztc::Link>{})
      data->value.ownerKind = QueueOwnerKind::Link;
    else
      data->value.ownerKind = QueueOwnerKind::Pool;
    data->value.ownerProtocol = selected.template p<3>();
    data->value.ownerEngineID = selected.template p<4>();
    data->value.ownerObjectID = selected.template p<5>();
  }});
}

template <unsigned TypeMode, unsigned OwnerMode, unsigned IDMode,
  typename Samples_, typename Index>
void captureQueues(
    Samples_ &samples, const Filter_::Filter &filter, const Index &index)
{
  ZuCSpan owner = filter.text1();
  ZuCSpan id = filter.text2();
  if constexpr (OwnerMode == Filter_::Mode::All) {
    auto i = index.citer();
    while (auto node = i())
      if (queueMatch<TypeMode, OwnerMode, IDMode>(filter, node->key()))
	captureQueue(samples, node->val(), node->key());
  } else {
    ZuCSpan firstID =
      OwnerMode == Filter_::Mode::Exact &&
      IDMode != Filter_::Mode::All ? id : ZuCSpan{};
    auto first =
      ZuMvTuple(owner, firstID, QueueType::T{-1}, LinkType::T{-1}, ZuCSpan{}, ZuCSpan{});
    auto i = index.template citer<ZmRBTreeGreaterEqual>(first);
    while (auto node = i()) {
      const auto &key = node->key();
      ZuCSpan keyOwner = key.template p<0>();
      if (!matchText<OwnerMode>(owner, keyOwner)) break;
      if constexpr (
	  OwnerMode == Filter_::Mode::Exact &&
	  IDMode != Filter_::Mode::All) {
	ZuCSpan keyID = key.template p<1>();
	if (!matchText<IDMode>(id, keyID)) break;
      }
      if (queueMatch<TypeMode, OwnerMode, IDMode>(filter, key))
	captureQueue(samples, node->val(), key);
    }
  }
}

} // App_

App::~App()
{
  final();
}

bool App::init(const AppCf &cf)
{
  ZmAssert_(Engine::state() == ZmEngineState::Stopped);
  if (m_state || !cf.id || cf.maxFrame < sizeof(Hdr) + 8 ||
      cf.maxFrame > AppCf::DefltMaxFrame ||
      !cf.reqTimeout || cf.reqTimeout > 3600 || cf.reqSize > (1U<<30) ||
      uint64_t(cf.reqSize) < uint64_t(cf.maxFrame) + Zm::CacheLineSize ||
      !cf.maxFilter || cf.maxFilter > (1U<<20) ||
      uint64_t(cf.maxFilter) + sizeof(Hdr) + 128 > cf.maxFrame ||
      uint64_t(cf.maxAlertMsg) + sizeof(Hdr) + 128 > cf.maxFrame ||
      !cf.minInterval || cf.minInterval > cf.maxInterval ||
      cf.maxInterval > 3600000 ||
      !cf.maxPending || !cf.maxSubs || !cf.maxAlertMsg ||
      !cf.alertTail || !cf.alertReplay ||
      !cf.alertRetention ||
      cf.maxPending > 65536 || cf.maxSubs > 65536 ||
      cf.maxAlertMsg > (1U<<20) || cf.alertTail > (1U<<20) ||
      cf.alertReplay > (1U<<20) || cf.alertRetention > 3660 ||
      !cf.timerThread || !cf.workerThread ||
      !cf.scheduler.nThreads || cf.scheduler.nThreads > 1024 ||
      (cf.scheduler.stackSize &&
	(cf.scheduler.stackSize < 16384 || cf.scheduler.stackSize > (2U<<20))) ||
      (cf.scheduler.queueSize && cf.scheduler.queueSize < 8192) ||
      cf.scheduler.timeout > 3600 ||
      cf.timerThread > cf.scheduler.nThreads ||
      cf.workerThread > cf.scheduler.nThreads ||
      !cf.timer || !cf.worker ||
      cf.timer == cf.worker ||
      cf.timerThread == cf.workerThread)
    return false;
  if (!App_::claim(this)) return false;

  try {
    m_cf = cf;
    m_state = new App_::State;
    m_state->ingress = new App_::Ingress{cf.maxAlertMsg};
    {
      ZmRef<ZiSink> sink = new App_::AlertSink{m_state->ingress};
      ZmRef<App_::AlertEvent> event =
	new (0) App_::AlertEvent{{}, ZeEventInfo{}, 0};
    }
    m_state->tail.init(ZmQueueParams{}.initial(cf.alertTail));
    m_state->store.init(
      cf.alertPrefix, cf.id, cf.maxFrame, cf.alertRetention);
    App_::warmSamples();
    warmIndices();
    return true;
  } catch (...) {
    unwatch_();
    clearIndices();
    delete m_state;
    m_state = nullptr;
    App_::release(this);
    return false;
  }
}

void App::constructScheduler()
{
  ZmSchedParams params;
  [
    id = m_cf.id, scheduler = m_cf.scheduler,
    timer = m_cf.timer,
    worker = m_cf.worker,
    timerThread = m_cf.timerThread,
    workerThread = m_cf.workerThread
  ](auto &sched) {
    sched.id(id).nThreads(scheduler.nThreads + 1).priority(scheduler.priority)
	.partition(scheduler.partition).ll(scheduler.ll).spin(scheduler.spin)
	.timeout(scheduler.timeout)
	.thread(timerThread, [timer](auto &thread) {
	  thread.name(timer);
	  thread.isolated(true);
	})
	.thread(workerThread, [worker](auto &thread) {
	  thread.name(worker);
	  thread.isolated(true);
	})
	.thread(scheduler.nThreads + 1, [](auto &thread) {
	  thread.name("ztcReq");
	  thread.isolated(true);
	});
    if (scheduler.stackSize) sched.stackSize(scheduler.stackSize);
    if (scheduler.quantum > 0) sched.quantum(scheduler.quantum);
    if (scheduler.queueSize) sched.queueSize(scheduler.queueSize);
  }(params);
  new (m_scheduler.new_<ZmScheduler>()) ZmScheduler{ZuMv(params)};
}

void App::start_()
{
  if (!m_state) { Engine::started(false); return; }
  ZmAssert_(!scheduler_() && m_credit.load_() == AppCredit::Closed);
  try {
    constructScheduler();
  } catch (...) {
    // Placement construction did not finish; do not destroy its partial body.
    m_scheduler.new_<void, true>();
    Engine::started(false);
    return;
  }
  scheduler_()->ZmEngine<ZmScheduler>::start([this](bool ok) {
    if (!ok) {
      m_scheduler = {}; // own control thread; destructor detaches its handle
      Engine::started(false);
      return;
    }
    scheduler_()->run([this]() { start_0(); }, m_cf.workerThread);
  });
}

void App::start_0()
{
  m_state->degraded = false;
  ZuTime now = Zm::now();
  if (!m_state->store.start(now)) m_state->degraded = true;
  m_state->alertDate = 0;
  m_state->alertSeqNo = 0;
  m_state->minReqSeqNo = 0;
  uint32_t alertDate = 0;
  uint64_t alertSeqNo = 0;
  if (m_state->store.latest(now, alertDate, alertSeqNo)) {
    uint64_t preparedSeqNo = 0;
    if (!m_state->store.prepare(alertDate, preparedSeqNo)) {
      m_state->degraded = true;
      preparedSeqNo = alertSeqNo;
    }
    m_state->alertDate = alertDate;
    m_state->alertSeqNo = preparedSeqNo;
  }

  if (!m_state->pidName) {
    const char *telName = ::getenv("ZTC_RING");
    auto pidDir = Zt::getpath("ZTC_DIR");
    m_state->telName = telName ? telName : "ztc";
    if (pidDir)
      m_state->pidName << pidDir;
    else
      m_state->pidName << "ztc";
    m_state->pidName << '/' << m_cf.id << ".pid";
    m_state->telRing.init(
      ZiRingParams{m_state->telName, 0}.initial(m_cf.telRingSize));
  }

  auto failed = [this]() { stop_0(true); };

  m_state->reqRing.init(
    ZiRingParams{m_cf.id, m_cf.reqSize}.
      timeout(m_cf.reqTimeout).ll(m_cf.reqLL));
  if (m_state->reqRing.open(Ring::Write) != Zu::OK ||
      m_state->reqRing.reset() != Zu::OK) {
    failed();
    return;
  }
  m_state->reqRing.close();
  if (m_state->reqRing.open(Ring::Read) != Zu::OK ||
      m_state->reqRing.attach() != Zu::OK) {
    failed();
    return;
  }

  m_state->reqStop = 0;
  m_state->reqExited = false;
  scheduler_()->run([this]() {
    // ZiPIDFile's cross-process publication retry can wait. Keep it on the
    // dedicated native-I/O slot, away from subscription/timer work.
    auto pidFile = new (m_state->pidFile.new_<ZiPIDFile>()) ZiPIDFile;
    bool ok = pidFile->init(ZiFile::tmpDir(), m_state->pidName) == ZiPIDFile::OK;
    scheduler_()->run([this, ok]() { start_1(ok); }, m_cf.workerThread);
    if (ok) req_0();
    scheduler_()->run([this, ok]() { req_1(!ok); }, m_cf.workerThread);
  }, m_cf.scheduler.nThreads + 1);
}

void App::start_1(bool ok)
{
  if (!ok) { stop_0(true); return; }
  watch_();
  m_startTime = Zm::now();
  m_credit = 0;
  m_state->ingress->open(this);
  App_::Observation<AppTelemetry> data;
  appTelemetry(data.value);
  m_state->appPending = App_::telemetryFrame(
    m_state->initialFrame, m_cf.id, 0, TelemetryBody::AppTelemetry, data);
  publishApp();
  Engine::started(true);
}

namespace AppWork { enum { Batch = 64 }; }

bool App::admit_() const
{
  uint64_t count;
  do {
    count = m_credit.load_();
    if (count & AppCredit::Closed) return false;
  } while (m_credit.cmpXch(count + 1, count) != count);
  return true;
}

void App::postedDone()
{
  --m_credit;
  stop_2(false);
}

void App::stop_()
{
  m_credit |= AppCredit::Closed;
  m_state->ingress->close(this);
  m_state->reqStop = 1;
  scheduler_()->run([this]() { stop_0(false); }, m_cf.workerThread);
}

void App::stop_0(bool failed)
{
  m_state->reqStop = 1;
  m_state->ingress->close(this);
  ++m_state->timerGeneration;
  scheduler_()->del(&m_state->timer);
  unwatch_();
  if (!failed && !m_state->reqExited) {
    Ring wake{ZiRingParams{m_cf.id, 0}};
    if (wake.open(Ring::Write) == Zu::OK) {
      if (void *ptr = wake.tryPush(sizeof(Hdr))) {
        static_cast<Hdr *>(ptr)->length = 0;
        wake.push2(ptr, sizeof(Hdr));
      }
    }
  }
  stop_1(failed);
}

void App::req_1(bool failed)
{
  m_state->reqExited = true;
  stop_2(failed);
}

void App::stop_1(bool failed)
{
  if (!clearSubscriptions(AppWork::Batch) || !clearIndices(AppWork::Batch)) {
    scheduler_()->run([this, failed]() { stop_1(failed); }, m_cf.workerThread);
    return;
  }
  m_state->draining = true;
  stop_2(failed);
}

void App::stop_2(bool failed)
{
  if (!m_state->draining || m_state->drainPosted || !m_state->reqExited ||
      (m_credit.load_() & AppCredit::Count)) return;
  unsigned budget = AppWork::Batch;
  while (budget && m_state->tail.count_()) {
    m_state->tail.shift();
    --budget;
  }
  if (m_state->tail.count_()) {
    m_state->drainPosted = true;
    scheduler_()->run([this, failed]() {
      m_state->drainPosted = false;
      stop_2(failed);
    }, m_cf.workerThread);
    return;
  }
  m_state->drainPosted = true;
  scheduler_()->run([this, failed]() {
    scheduler_()->run([this, failed]() {
      scheduler_()->run([this, failed]() {
        ZmAssert_(m_state->ingress->drained());
        if (!failed)
          publishRaw(App_::shutdownFrame(m_state->frame, m_cf.id),
	    App_::Delivery::Telemetry);
        scheduler_()->ZmEngine<ZmScheduler>::stop([this, failed](bool ok) {
          stop_3(failed, ok);
        });
      }, m_cf.workerThread);
    }, m_cf.timerThread);
  }, m_cf.workerThread);
}

void App::stop_3(bool failed, bool ok)
{
  // All scheduler threads, including its dedicated request-loop slot, have
  // joined. This callback runs on the existing scheduler control thread.
  if (!m_state->reqRing.closed()) {
    if ((m_state->reqRing.flags() & Ring::Read) && m_state->reqRing.rdrID() >= 0)
      m_state->reqRing.detach();
    m_state->reqRing.close();
  }
  m_state->telRing.close();
  m_state->store.close();
  if (m_state->pidFile.is<ZiPIDFile>()) m_state->pidFile.new_<void>();
  m_state->appPending = {};
  m_state->draining = false;
  m_state->drainPosted = false;
  m_scheduler = {};
  if (failed) Engine::started(false);
  else Engine::stopped(ok);
}

void App::final()
{
  ZmAssert_(Engine::state() == ZmEngineState::Stopped);
  ZmAssert_(!scheduler_() && !m_watching);
  ZmAssert_(!(m_credit.load_() & AppCredit::Count));
  if (!m_state) return;
  ZmAssert_(m_state->reqExited && !m_state->draining && !m_state->drainPosted);
  ZmAssert_(m_state->ingress->drained());
  ZmAssert_(!m_state->pending.count_() && !m_state->subs.count_() && !m_state->tail.count_());
  clearIndices();
  delete m_state;
  m_state = nullptr;
  m_cf = {};
  App_::release(this);
}

void App::rag(RagFn fn) const
{
  if (!fn) return;
  if (!admit_()) { fn(RAG::T(m_rag.load_())); return; }
  auto app = const_cast<App *>(this);
  scheduler_()->run([app, fn = ZuMv(fn)]() mutable {
    auto complete = ZuMv(fn);
    complete(RAG::T(app->m_rag.load_()));
    complete = {};
    app->postedDone();
  }, m_cf.workerThread);
}

ZmRef<ZiSink> App::alertSink() const
{
  if (!m_state || !m_state->ingress) return {};
  return new App_::AlertSink{m_state->ingress};
}

void App::rag(RAG::T rag)
{
  if (!admit_()) { m_rag = rag; return; }
  scheduler_()->run([this, rag]() {
    rag_(rag);
    postedDone();
  }, m_cf.workerThread);
}

void App::rag_(RAG::T rag)
{
  m_rag = rag;
  auto i = m_state->subs.iter();
  while (auto sub = i())
    if (sub->group == Group::App) sub->dirty = true;
}

void App::alert_(ZmRef<App_::AlertEvent> event)
{
  ZuGuard done{[ingress = event->ingress]() { ingress->done(); }};

  try {
    uint32_t date = ZuDateTime{event->time}.yyyymmdd();
    if (date != m_state->alertDate) {
      m_state->alertDate = date;
      uint64_t seqNo = 0;
      if (!m_state->store.prepare(date, seqNo))
	m_state->degraded = true;
      m_state->alertSeqNo = seqNo;
    }
    uint64_t alertSeqNo = m_state->alertSeqNo++;

    App_::FrameBuilder frame;
    auto &fbb = frame.builder();
    auto nested = fbb.startNested();
    auto id = fbb.string(m_cf.id);
    auto message = fbb.string(event->message());
    auto table = fbb.startTable();
    using H = Zfb::As<AlertTelemetry>::template Handler<AlertTelemetry>;
    H::template fieldOffset<ZfField(AlertTelemetry, message)>(fbb, table, message);
    H::template field<ZfField(AlertTelemetry, time)>(fbb, table, event->time);
    H::template field<ZfField(AlertTelemetry, seqNo)>(fbb, table, alertSeqNo);
    H::template field<ZfField(AlertTelemetry, tid)>(fbb, table, event->tid);
    H::template field<ZfField(AlertTelemetry, date)>(fbb, table, date);
    H::template field<ZfField(AlertTelemetry, severity)>(fbb, table, event->severity);
    auto value = fbb.endTable(table);
    // Replay copies this span and updates seqNo in place, including from zero.
    auto telemetry = saveTelemetry<true>(
      fbb, id, 0, TelemetryBody::AlertTelemetry, value);
    auto canonical = frame.take(saveMsg(fbb, nested, Body::Telemetry, telemetry));
    if (ZuUnlikely(!canonical || canonical->length() > m_cf.maxFrame)) {
      m_state->degraded = true;
      return;
    }

    if (!m_state->store.append(canonical.ptr(), alertSeqNo))
      m_state->degraded = true;

    while (m_state->tail.count_() >= m_cf.alertTail)
      m_state->tail.shift();
    m_state->tail.push(canonical);

    auto i = m_state->subs.iter();
    while (App_::Subscription *sub = i()) {
      if (sub->group != Group::Alert) continue;
      if (sub->replaying) {
	if (sub->oneShot) continue;
	if (sub->pending.count_() >= m_cf.alertReplay) {
	  sub->replayFailed = true;
	  continue;
	}
	sub->pending.push(App_::PendingAlert{
	  .frame = canonical, .seqNo = alertSeqNo, .date = date});
	continue;
      }
      if (auto frame = App_::alertFrame(sub->seqNo, canonical.ptr()))
        publish_(frame->bytes());
    }
  } catch (...) {
    m_state->degraded = true;
  }
}

void App::warmIndices()
{
  delete new App_::Pending_;
  App_::indexWarm(m_mxIdx, ZuID{});
  App_::indexWarm(m_hubIdx, HubKey{LinkType::T{}, ZuID{}});
  App_::indexWarm(m_linkIdx, EngineChildKey{});
  App_::indexWarm(m_poolIdx, EngineChildKey{});
  App_::indexWarm(m_linkQueueIdx,
    QueueKey{});
  App_::indexWarm(m_poolQueueIdx,
    QueueKey{});
  App_::indexWarm(m_dbIdx, ZuID{});
  App_::indexWarm(m_dbHostIdx, ChildKey{ZuID{}, ZuID{}});
  App_::indexWarm(m_dbTableIdx, DBTableKey{ZuID{}, Ztc::DBTableID{}});
}

bool App::clearIndices(unsigned budget)
{
  auto clear = [&budget](auto &index) {
    while (budget) {
      auto node = index.minimum();
      if (!node) break;
      index.delNode(node);
      --budget;
    }
    return !index.count_();
  };
  return clear(m_dbTableIdx) &&
    clear(m_dbHostIdx) &&
    clear(m_dbIdx) &&
    clear(m_poolQueueIdx) &&
    clear(m_linkQueueIdx) &&
    clear(m_poolIdx) &&
    clear(m_linkIdx) &&
    clear(m_hubIdx) &&
    clear(m_mxIdx);
}

void App::watch_()
{
  if (m_watching) return;
  m_watching = true;

  MxMgr::watch(
    {[this](Ztc::Mx *mx_) { mxAdded(mx_); }},
    {[this](Ztc::Mx *mx_) { mxDeleted(mx_); }});
  HubMgr::watch(
    {[this](Ztc::Hub *hub) { hubAdded(hub); }},
    {[this](Ztc::Hub *hub) { hubDeleted(hub); }},
    {[this](Ztc::Link *link) { idxLinkAdded(link); }},
    {[this](Ztc::Link *link) { idxLinkDeleted(link); }},
    {[this](Ztc::Pool *pool) { poolAdded_(pool); }},
    {[this](Ztc::Pool *pool) { poolDeleted_(pool); }},
    {}, {});
  DBMgr::watch(
    {[this](DB *db) { dbAdded(db); }},
    {[this](DB *db) { dbDeleted(db); }},
    {[this](DBHost *host) { dbHostAdded(host); }},
    {[this](DBHost *host) { dbHostDeleted(host); }},
    {[this](DBTable *table) { dbTableAdded(table); }},
    {[this](DBTable *table) { dbTableDeleted(table); }});

  MxMgr::all({[this](Ztc::Mx *mx_) { mxAdded(mx_); }});
  HubMgr::all({[this](Ztc::Hub *hub) { hubAdded(hub); }});
  DBMgr::all({[this](DB *db) { dbAdded(db); }});
}

void App::unwatch_()
{
  if (!m_watching) return;
  DBMgr::unwatch();
  HubMgr::unwatch();
  MxMgr::unwatch();
  m_state->unnamedMxs.clear();
  m_watching = false;
}

void App::mxAdded(Ztc::Mx *mx_)
{
  ZuID id{mx_->telKey().p<0>()};
  if (!id) {
    // The telemetry primary key can represent one unnamed multiplexer.
    auto &unnamed = m_state->unnamedMxs;
    if (unnamed.find(ZuSpan{&mx_, 1}) >= 0) return;
    unnamed.push(mx_);
    if (unnamed.length() > 1) return;
  }
  App_::indexAdd(m_mxIdx, ZuMv(id), mx_);
}

void App::mxDeleted(Ztc::Mx *mx_)
{
  ZuID id{mx_->telKey().p<0>()};
  auto &unnamed = m_state->unnamedMxs;
  if (!id) {
    auto pos = unnamed.find(ZuSpan{&mx_, 1});
    if (pos < 0) return;
    unnamed.splice(pos, 1);
    if (pos) return;
  }
  App_::indexDel(m_mxIdx, id, mx_);
  if (!id && unnamed.length()) {
    auto replacement = unnamed[0];
    App_::indexAdd(m_mxIdx, ZuMv(id), replacement);
  }
}

void App::hubAdded(Ztc::Hub *hub)
{
  auto key = hub->telKey();
  App_::indexAdd(m_hubIdx, HubKey{key.p<0>(), key.p<1>()}, hub);
  hub->allLinks({[this](Ztc::Link *link) { idxLinkAdded(link); }});
  hub->allPools({[this](Ztc::Pool *pool) { poolAdded_(pool); }});
}

void App::hubDeleted(Ztc::Hub *hub)
{
  hub->allLinks({[this](Ztc::Link *link) { idxLinkDeleted(link); }});
  hub->allPools({[this](Ztc::Pool *pool) { poolDeleted_(pool); }});
  auto key = hub->telKey();
  App_::indexDel(m_hubIdx, HubKey{key.p<0>(), key.p<1>()}, hub);
}

void App::idxLinkAdded(Ztc::Link *link)
{
  auto key = link->telKey();
  App_::indexAdd(m_linkIdx, EngineChildKey{key.p<0>(), key.p<1>(), key.p<2>()}, link);
  link->allQueues({[this, link, key](Ztc::Queue *queue) {
    auto q = queue->telKey();
    App_::indexAdd(m_linkQueueIdx,
      QueueKey{q.p<0>(), q.p<1>(), q.p<2>(), key.p<2>(), key.p<0>(), key.p<1>()},
      link);
  }});
}

void App::idxLinkDeleted(Ztc::Link *link)
{
  auto key = link->telKey();
  link->allQueues({[this, link, key](Ztc::Queue *queue) {
    auto q = queue->telKey();
    App_::indexDel(m_linkQueueIdx,
      QueueKey{q.p<0>(), q.p<1>(), q.p<2>(), key.p<2>(), key.p<0>(), key.p<1>()},
      link);
  }});
  App_::indexDel(m_linkIdx, EngineChildKey{key.p<0>(), key.p<1>(), key.p<2>()}, link);
}

void App::poolAdded_(Ztc::Pool *pool)
{
  auto key = pool->telKey();
  App_::indexAdd(m_poolIdx, EngineChildKey{key.p<0>(), key.p<1>(), key.p<2>()}, pool);
  pool->allQueues({[this, pool, key](Ztc::Queue *queue) {
    auto q = queue->telKey();
    App_::indexAdd(m_poolQueueIdx,
      QueueKey{q.p<0>(), q.p<1>(), q.p<2>(), key.p<2>(), key.p<0>(), key.p<1>()},
      pool);
  }});
}

void App::poolDeleted_(Ztc::Pool *pool)
{
  auto key = pool->telKey();
  pool->allQueues({[this, pool, key](Ztc::Queue *queue) {
    auto q = queue->telKey();
    App_::indexDel(m_poolQueueIdx,
      QueueKey{q.p<0>(), q.p<1>(), q.p<2>(), key.p<2>(), key.p<0>(), key.p<1>()},
      pool);
  }});
  App_::indexDel(m_poolIdx, EngineChildKey{key.p<0>(), key.p<1>(), key.p<2>()}, pool);
}

void App::dbAdded(DB *db)
{
  App_::indexAdd(m_dbIdx, ZuID{db->telKey().p<0>()}, db);
  db->allDBHosts(
    {[this](DBHost *host) { dbHostAdded(host); }});
  db->allDBTables(
    {[this](DBTable *table) { dbTableAdded(table); }});
}

void App::dbDeleted(DB *db)
{
  App_::indexDel(m_dbIdx, ZuID{db->telKey().p<0>()}, db);
}

void App::dbHostAdded(DBHost *host)
{
  auto key = host->telKey();
  App_::indexAdd(
    m_dbHostIdx, ChildKey{key.p<0>(), key.p<1>()}, host);
}

void App::dbHostDeleted(DBHost *host)
{
  auto key = host->telKey();
  App_::indexDel(
    m_dbHostIdx, ChildKey{key.p<0>(), key.p<1>()}, host);
}

void App::dbTableAdded(DBTable *table)
{
  auto key = table->telKey();
  App_::indexAdd(
    m_dbTableIdx, DBTableKey{key.p<0>(), key.p<1>()}, table);
}

void App::dbTableDeleted(DBTable *table)
{
  auto key = table->telKey();
  App_::indexDel(
    m_dbTableIdx, DBTableKey{key.p<0>(), key.p<1>()}, table);
}

void App::req_0()
{
  try {
    while (!m_state->reqStop.load_()) {
      void *ptr = m_cf.reqLL ?
	m_state->reqRing.tryShift() : m_state->reqRing.shift();
      if (!ptr) {
	if (m_state->reqStop.load_()) return;
	int status = m_state->reqRing.readStatus();
	if (status >= 0 || status == Zu::NotReady) continue;
	ZiLOG(Fatal, "Ztc.App", ([status](auto &s) {
	  s << "request ring failed: " << status;
	}));
	Zm::exit(1);
      }

      unsigned size = ringSize(ptr);
      ZmRef<App_::Frame> buf;
      if (size <= m_cf.maxFrame) buf = App_::Frame::copy(ptr, size);
      m_state->reqRing.shift2(size);

      ZmScheduler *scheduler = scheduler_();
      if (!buf || !msg(buf->hdr())) {
	scheduler->run([this]() {
	  if (active_())
	    sendError(ZuCmp<uint64_t>::null(), 1,
	      "invalid FlatBuffers message");
	}, m_cf.workerThread);
	continue;
      }
      scheduler->run([this, buf = ZuMv(buf)]() mutable {
	if (active_()) request_(ZuMv(buf));
      }, m_cf.workerThread);
    }
  } catch (...) {
    if (m_state->reqStop.load_()) return;
    ZiLOG(Fatal, "Ztc.App", "request thread terminated unexpectedly");
    Zm::exit(1);
  }
}

bool App::publishRaw(ZuBSpan buf, int delivery)
{
  if (!buf) return false;
  if (m_state->telRing.closed() &&
      m_state->telRing.open(Ring::Write) != Zu::OK)
    return false;
  bool evicted = false;
  for (;;) {
    if (void *ptr = m_state->telRing.push(buf.length())) {
      memcpy(ptr, buf.data(), buf.length());
      m_state->telRing.push2(ptr, buf.length());
      return true;
    }
    int status = m_state->telRing.writeStatus();
    if (status >= 0) {
      if (delivery == App_::Delivery::Telemetry && evicted) return false;
      m_state->telRing.kill();
      evicted = true;
      if (!active_() && delivery != App_::Delivery::Telemetry) return false;
      continue;
    }
    switch (status) {
      case Zu::NotReady:
      case Zu::EndOfFile:
      case Zu::IOError:
      default:
	return false;
    }
  }
}

bool App::publish_(ZuBSpan buf)
{
  if (!publishApp()) return false;
  return publishRaw(buf, App_::Delivery::Telemetry);
}

void App::appTelemetry(AppTelemetry &data)
{
  data.version = m_cf.version;
  data.role = m_cf.role;
  data.startTime = m_startTime;
  data.ztcver = ZuSemVer{Z_VERSION};
  data.state = ZmEngineState::Running;
  data.degraded = m_state->degraded;
  data.rag = RAG::T(m_rag.load_());
}

bool App::publishApp()
{
  if (!m_state->appPending) return true;
  if (!publishRaw(m_state->appPending, App_::Delivery::Telemetry)) return false;
  m_state->appPending = {};
  return true;
}

void App::request_(ZmRef<App_::Frame> buf)
{
  auto root = msg_(buf->hdr());
  if (ZuUnlikely(msgBody(root).tag() != Body::Request)) {
    sendError(ZuCmp<uint64_t>::null(), 1, "expected Request message");
    return;
  }
  auto request = msgBody(root).get<Body::Request>();
  if (ZuUnlikely(!request)) return;
  uint64_t seqNo = request.get<ZfField(Request, seqNo)>();
  ZuCSpan id = request.get<ZfField(Request, id)>();
  if (id && id != m_cf.id) return;
  if (seqNo == ZuCmp<uint64_t>::null()) {
    clearSubscriptions();
    m_state->minReqSeqNo = 0;
    return;
  }
  if (request.get<ZfField(Request, subscribe)>()) {
    if (m_state->minReqSeqNo == ZuCmp<uint64_t>::null() ||
	seqNo < m_state->minReqSeqNo)
      return;
    m_state->minReqSeqNo = seqNo + 1;
  }
  ZuCSpan filter = request.get<ZfField(Request, filter)>();
  auto group = request.get<ZfField(Request, group)>();
  if (ZuUnlikely(
	int(group) < int(Group::Heap) ||
	int(group) > int(Group::Alert))) {
    sendAck(seqNo, AckStatus::Invalid);
    return;
  }
  Filter_::Filter compiled;
  if (ZuUnlikely(!compiled.compile(group, filter, m_cf.maxFilter))) {
    sendAck(seqNo, AckStatus::Invalid);
    return;
  }
  uint32_t alertDate = request.get<ZfField(Request, alertDate)>();
  uint64_t alertSeqNo = request.get<ZfField(Request, alertSeqNo)>();
  if (group != Group::Alert) {
    if (alertDate || alertSeqNo) {
      sendAck(seqNo, AckStatus::Invalid);
      return;
    }
  } else if ((alertDate && !App_::AlertStore::validDate(alertDate)) ||
      (!alertDate && alertSeqNo)) {
    sendAck(seqNo, AckStatus::Invalid);
    return;
  } else if (alertDate && m_state->alertDate &&
      (alertDate < m_state->store.earliest(m_state->alertDate) ||
       alertDate > m_state->alertDate ||
       (alertDate == m_state->alertDate && m_state->alertSeqNo &&
	alertSeqNo >= m_state->alertSeqNo))) {
    sendAck(seqNo, AckStatus::Invalid);
    return;
  }
  if (!request.get<ZfField(Request, subscribe)>()) {
    unsubscribe_(seqNo, group, compiled);
    return;
  }
  uint32_t interval = request.get<ZfField(Request, interval)>();
  if (!interval) {
    if (group == Group::Alert) {
      subscribe_(seqNo, group, ZuMv(compiled), 0,
	alertDate, alertSeqNo);
	return;
      }
    if (!snapshot_0(seqNo, group, compiled)) {
      sendAck(seqNo, AckStatus::Failed);
      return;
    }
    sendAck(seqNo, AckStatus::OK);
    return;
  }
  if (ZuUnlikely(interval > m_cf.maxInterval)) {
    sendAck(seqNo, AckStatus::Invalid);
    return;
  }
  if (interval < m_cf.minInterval) interval = m_cf.minInterval;
  subscribe_(seqNo, group, ZuMv(compiled), interval,
    alertDate, alertSeqNo);
}

void App::subscribe_(
    uint64_t seqNo, Group::T group,
    Filter_::Filter filter, uint32_t interval,
    uint32_t alertDate, uint64_t alertSeqNo)
{
  App_::Subscription *sub = m_state->subs.findPtr(seqNo);
  App_::Pending_ *sameSeq = m_state->pending.findPtr(seqNo);
  if (group != Group::Alert &&
      (((!sub || !sub->running) &&
	m_state->pending.count_() >= m_cf.maxPending) ||
       (sameSeq && (!sub || sameSeq != sub->snapshot)))) {
    sendAck(seqNo, AckStatus::Failed);
    return;
  }
  if (sub) {
    if (*sub->due) {
      m_state->due[unsigned(sub->group)].delNode(sub);
      sub->due.null();
    }
    sub->interval = interval;
    sub->dirty = true;
  } else {
    if (ZuUnlikely(m_state->subs.count_() >= m_cf.maxSubs)) {
      sendAck(seqNo, AckStatus::Failed);
      return;
    }
    sub = new App_::Subscription;
    sub->filter = ZuMv(filter);
    sub->seqNo = seqNo;
    sub->order = ++m_state->nextOrder;
    sub->interval = interval;
    sub->group = group;
    if (group == Group::Alert)
      sub->pending.init(ZmQueueParams{}.initial(m_cf.alertReplay));
    m_state->subs.addNode(sub);
  }
  sendAck(seqNo, AckStatus::OK, interval);
  if (group == Group::Alert) {
    sub->oneShot = !interval;
    sub->replayDate = alertDate;
    sub->replaySeqNo = alertSeqNo;
    replay_0(sub);
    return;
  }
  runSubscription(sub);
  armTimer_();
}

void App::unsubscribe_(
    uint64_t seqNo, Group::T group,
    const Filter_::Filter &filter)
{
  if (App_::Subscription *sub = m_state->subs.findPtr(seqNo);
      sub && sub->group == group && sub->filter.key() == filter.key()) {
    if (*sub->due) {
      m_state->due[unsigned(sub->group)].delNode(sub);
      sub->due.null();
    }
    if (auto pending = sub->snapshot) {
      sub->snapshot = nullptr;
      sub->running = false;
      m_state->releaseSnapshot(pending);
    }
    m_state->subs.delNode(sub);
    armTimer_();
  }
  sendAck(seqNo, AckStatus::OK);
}

void App::runSubscription(App_::Subscription_ *sub_)
{
  auto sub = static_cast<App_::Subscription *>(sub_);
  if (sub->running) {
    sub->dirty = true;
    return;
  }
  sub->dirty = false;
  if (!snapshot_0(sub->seqNo, sub->group, sub->filter, sub)) {
    sub->dirty = true;
    sub->due = Zm::now() + App_::interval(sub->interval);
    m_state->due[unsigned(sub->group)].addNode(sub);
    return;
  }
  if (sub->interval) {
    sub->due = Zm::now() + App_::interval(sub->interval);
    m_state->due[unsigned(sub->group)].addNode(sub);
  }
}

void App::replay_0(App_::Subscription_ *sub_)
{
  auto sub = static_cast<App_::Subscription *>(sub_);
  sub->pending.clean();
  sub->replayData.close();
  sub->replayIndex.close();
  sub->openDate = 0;
  sub->replayFailed = false;
  sub->highDate = m_state->alertDate;
  sub->highSeqNo = m_state->alertSeqNo ? m_state->alertSeqNo - 1 : 0;
  if (!sub->highDate || !m_state->alertSeqNo) {
    replay_2(sub);
    return;
  }

  uint32_t earliest = m_state->store.earliest(sub->highDate);
  if (!sub->replayDate) {
    sub->replayDate = earliest;
    sub->replaySeqNo = 0;
  } else {
    if (sub->replayDate < earliest || sub->replayDate > sub->highDate) {
      failReplay(sub, "invalid alert replay lower bound");
      return;
    }
    if (sub->replaySeqNo == UINT64_MAX) {
      sub->replayDate = App_::AlertStore::addDays(sub->replayDate, 1);
      sub->replaySeqNo = 0;
    } else {
      ++sub->replaySeqNo;
    }
  }
  sub->replaying = true;
  replay_1(sub->order);
}

void App::replay_1(uint64_t order)
{
  if (!active_()) return;
  App_::Subscription *sub = nullptr;
  {
    auto i = m_state->subs.iter();
    while (auto candidate = i()) {
      if (candidate->order == order) {
	sub = candidate;
	break;
      }
    }
  }
  if (!sub || !sub->replaying) return;
  if (sub->replayFailed) {
    failReplay(sub, "alert replay handoff overflow");
    return;
  }

  unsigned n = 0;
  while (n < m_cf.maxPending) {
    if (sub->replayDate > sub->highDate ||
	(sub->replayDate == sub->highDate &&
	 sub->replaySeqNo > sub->highSeqNo)) {
      replay_2(sub);
      return;
    }
    ZmRef<App_::Frame> frame;
    auto result = m_state->store.load(
      sub->replayDate, sub->replaySeqNo, frame,
      sub->replayData, sub->replayIndex, sub->openDate);
    if (result == App_::AlertStore::LoadResult::OK) {
      if (auto routed = App_::alertFrame(sub->seqNo, frame.ptr()))
	publish_(routed->bytes());
      ++sub->replaySeqNo;
      ++n;
      continue;
    }
    if (result != App_::AlertStore::LoadResult::Missing ||
	sub->replayDate == sub->highDate) {
      m_state->degraded = true;
      failReplay(sub, "alert replay partition read failed");
      return;
    }
    sub->replayDate = App_::AlertStore::addDays(sub->replayDate, 1);
    sub->replaySeqNo = 0;
  }

  auto scheduler = scheduler_();
  if (!scheduler || !scheduler->running()) return;
  scheduler->run([this, order]() { replay_1(order); }, m_cf.workerThread);
}

void App::replay_2(App_::Subscription_ *sub_)
{
  auto sub = static_cast<App_::Subscription *>(sub_);
  sub->replaying = false;
  sub->replayData.close();
  sub->replayIndex.close();
  sub->openDate = 0;
  sendEOS({m_cf.id, sub->seqNo});
  if (sub->oneShot) {
    m_state->subs.delNode(sub);
    return;
  }
  uint32_t lastDate = sub->highDate;
  uint64_t lastSeqNo = sub->highSeqNo;
  while (auto pending = sub->pending.shift()) {
    if (pending.date < lastDate ||
	(pending.date == lastDate && pending.seqNo <= lastSeqNo))
      continue;
    if (auto frame = App_::alertFrame(sub->seqNo, pending.frame.ptr()))
      publish_(frame->bytes());
    lastDate = pending.date;
    lastSeqNo = pending.seqNo;
  }
}

void App::failReplay(
    App_::Subscription_ *sub_, ZuCSpan message)
{
  auto sub = static_cast<App_::Subscription *>(sub_);
  sub->replaying = false;
  sub->replayData.close();
  sub->replayIndex.close();
  sub->openDate = 0;
  sendError(sub->seqNo, 2, message);
  m_state->subs.delNode(sub);
}

void App::armTimer_()
{
  ZmScheduler *scheduler = scheduler_();
  if (!scheduler || !scheduler->running()) return;
  App_::Subscription *sub = App_::earliest(m_state);
  ZuTime deadline = sub ? sub->due : ZuTime{};
  if (deadline == m_state->timerDeadline) return;
  m_state->timerDeadline = deadline;
  uint64_t generation = ++m_state->timerGeneration;
  scheduler->del(&m_state->timer);
  if (!sub) return;
  scheduler->add(&m_state->timer, deadline, ZmScheduler::Update,
    [this, generation](auto &&arm) {
      return arm([this, generation]() {
	if (!active_()) return;
	auto scheduler = scheduler_();
	if (!scheduler) return;
	scheduler->run([this, generation]() {
	  timerFired(generation);
	}, m_cf.workerThread);
      });
    }, m_cf.timerThread);
}

void App::timerFired(uint64_t generation)
{
  if (!active_() || generation != m_state->timerGeneration)
    return;
  m_state->timerDeadline.null();
  ZuTime now = Zm::now();
  unsigned n = 0;
  while (n < m_cf.maxPending) {
    App_::Subscription *sub = App_::earliest(m_state);
    if (!sub || sub->due > now) break;
    m_state->due[unsigned(sub->group)].delNode(sub);
    sub->due.null();
    if (sub->running)
      sub->dirty = true;
    else
      runSubscription(sub);
    ++n;
  }
  armTimer_();
}

bool App::clearSubscriptions(unsigned budget)
{
  ++m_state->timerGeneration;
  m_state->timerDeadline.null();
  if (auto scheduler = scheduler_()) scheduler->del(&m_state->timer);
  while (budget) {
    auto pending = m_state->pending.minimumPtr();
    if (!pending) break;
    if (pending->sub) {
      pending->sub->snapshot = nullptr;
      pending->sub->running = false;
    }
    m_state->pending.delNode(pending);
    delete pending;
    --budget;
  }
  while (budget) {
    auto sub = m_state->subs.minimumPtr();
    if (!sub) break;
    if (sub->pending.count_()) {
      sub->pending.shift();
      --budget;
      continue;
    }
    if (*sub->due) {
      m_state->due[unsigned(sub->group)].delNode(sub);
      sub->due.null();
    }
    m_state->subs.delNode(sub);
    --budget;
  }
  return !m_state->pending.count_() && !m_state->subs.count_();
}

bool App::snapshot_0(
    uint64_t seqNo, Group::T group,
    const Filter_::Filter &filter, App_::Subscription_ *sub_)
{
  if (unsigned(group) >= unsigned(Group::Alert) ||
      m_state->pending.findPtr(seqNo) ||
      m_state->pending.count_() >= m_cf.maxPending)
    return false;
  auto &slot = m_state->idle[unsigned(group)];
  ZuPtr<App_::Pending_> snapshot = ZuMv(slot);
  if (!snapshot) snapshot = new App_::Pending_;
  auto pending = snapshot.ptr();
  pending->sub = sub_;
  pending->seqNo = seqNo;
  pending->group = group;
  pending->captureNs = 0;
  pending->stage = 0;
  pending->offset = 0;
  pending->appCaptured = false;
  pending->incomplete = false;

  switch (group) {
    case Group::Heap: {
      auto save = [pending](const auto &captures, uint64_t captureNs) {
	pending->captureNs = captureNs;
	App_::copySamples(pending->heaps, captures, captureNs);
      };
      if (filter.all())
	HeapMgr::capture({}, save);
      else if (filter.mode0() == Filter_::Mode::Exact)
	HeapMgr::capture(
	  [&filter](Heap *heap) {
	    return filter.stringExact(heap->telKey().p<0>());
	  }, save);
      else
	HeapMgr::capture(
	  [&filter](Heap *heap) {
	    return filter.stringPrefix(heap->telKey().p<0>());
	  }, save);
    }
      break;
    case Group::Hash: {
      auto save = [pending](const auto &captures, uint64_t captureNs) {
	pending->captureNs = captureNs;
	App_::copySamples(pending->hashes, captures, captureNs);
      };
      if (filter.all())
	HashMgr::capture({}, save);
      else if (filter.mode0() == Filter_::Mode::Exact)
	HashMgr::capture(
	  [&filter](Hash *hash) {
	    return filter.stringExact(hash->telKey().p<0>());
	  }, save);
      else
	HashMgr::capture(
	  [&filter](Hash *hash) {
	    return filter.stringPrefix(hash->telKey().p<0>());
	  }, save);
    }
      break;
    case Group::Thread: {
      auto save = [pending](const auto &captures, uint64_t captureNs) {
	App_::copySamples(pending->threads, captures, captureNs);
      };
      if (filter.all())
	ThreadMgr::capture({}, save);
      else
	ThreadMgr::capture(
	  [&filter](Thread *thread) {
	    return filter.value0() == thread->telKey().p<0>();
	  }, save);
    }
      break;
    case Group::Mx: {
      MxMgr::guard([this, pending, &filter]() {
	pending->mxs.ensure(m_mxIdx.count_());
	auto capture = [pending](Ztc::Mx *mx) {
	  auto data = new (pending->mxs.push()) App_::Observation<MxTelemetry>;
	  mx->telemetry(data->value);
	};
	if (filter.all()) {
	  auto i = m_mxIdx.citer();
	  while (auto node = i()) capture(node->val());
	} else if (filter.mode0() == Filter_::Mode::Exact) {
	  if (auto mx = m_mxIdx.findVal(filter.text0())) capture(mx);
	} else {
	  ZuCSpan prefix = filter.text0();
	  auto i = m_mxIdx.citer<ZmRBTreeGreaterEqual>(prefix);
	  while (auto node = i()) {
	    if (!ZuCSpan{node->key()}.match(prefix)) break;
	    capture(node->val());
	  }
	}
      });
    }
      break;
    case Group::Queue: {
      auto collect = [this, pending, &filter]
	  <unsigned TypeMode, unsigned OwnerMode, unsigned IDMode>() {
	HubMgr::guard([this, pending, &filter]() {
	  pending->queues.ensure(
	    pending->queues.length() +
	    m_linkQueueIdx.count_() + m_poolQueueIdx.count_());
	  App_::captureQueues<TypeMode, OwnerMode, IDMode>(
	    pending->queues, filter, m_linkQueueIdx);
	  App_::captureQueues<TypeMode, OwnerMode, IDMode>(
	    pending->queues, filter, m_poolQueueIdx);
	});
	auto addQueues = [pending, &filter](auto *source, ZuCSpan mxID) {
	  source->allQueues({[pending, &filter, mxID](Ztc::Queue *queue) {
	    if (!App_::queueMatch<TypeMode, OwnerMode, IDMode>(filter, queue->telKey()))
	      return;
	    auto data = new (pending->queues.push()) App_::Observation<QueueTelemetry>;
	    queue->telemetry(data->value);
	    if (mxID && data->value.type == QueueType::Thread) {
	      data->value.ownerKind = QueueOwnerKind::Multiplexer;
	      data->value.ownerObjectID = mxID;
	    }
	  }});
	};
	MxMgr::guard([this, &addQueues] {
	  auto i = m_mxIdx.citer();
	  while (auto node = i()) addQueues(node->val(), node->key());
	});
	if (auto scheduler = scheduler_()) addQueues(scheduler, ZuCSpan{});
      };
      auto dispatchID = [&filter, &collect]
	  <unsigned TypeMode, unsigned OwnerMode>() {
	switch (filter.mode2()) {
	  case Filter_::Mode::All:
	    collect.template operator()<
	      TypeMode, OwnerMode, Filter_::Mode::All>();
	    break;
	  case Filter_::Mode::Exact:
	    collect.template operator()<
	      TypeMode, OwnerMode, Filter_::Mode::Exact>();
	    break;
	  default:
	    collect.template operator()<
	      TypeMode, OwnerMode, Filter_::Mode::Prefix>();
	    break;
	}
      };
      auto dispatchOwner = [&filter, &dispatchID]<unsigned TypeMode>() {
	switch (filter.mode1()) {
	  case Filter_::Mode::All:
	    dispatchID.template operator()<TypeMode, Filter_::Mode::All>();
	    break;
	  case Filter_::Mode::Exact:
	    dispatchID.template operator()<TypeMode, Filter_::Mode::Exact>();
	    break;
	  default:
	    dispatchID.template operator()<TypeMode, Filter_::Mode::Prefix>();
	    break;
	}
      };
      if (filter.mode0() == Filter_::Mode::All)
	dispatchOwner.template operator()<Filter_::Mode::All>();
      else
	dispatchOwner.template operator()<Filter_::Mode::Exact>();
    }
      break;
    case Group::Hub: {
      HubMgr::guard(
	  [this, pending, &filter]() {
	pending->hubs.ensure(m_hubIdx.count_());
	pending->links.ensure(m_linkIdx.count_());
	pending->pools.ensure(m_poolIdx.count_());
	auto capture = [pending](Ztc::Hub *hub) {
	  auto data = new (pending->hubs.push()) App_::Observation<HubTelemetry>;
	  hub->telemetry(data->value);
	  hub->allLinks({[pending](Ztc::Link *link_) {
	    auto data = new (pending->links.push()) App_::Observation<LinkTelemetry>;
	    link_->telemetry(data->value);
	  }});
	  hub->allPools({[pending](Ztc::Pool *pool) {
	    auto data = new (pending->pools.push()) App_::Observation<PoolTelemetry>;
	    pool->telemetry(data->value);
	  }});
	};
	if (filter.all()) {
	  auto i = m_hubIdx.citer();
	  while (auto node = i()) capture(node->val());
	  return;
	}
	auto captureType = [this, &filter, &capture](LinkType::T type) {
	  switch (filter.mode1()) {
	    case Filter_::Mode::All: {
	      ZuCSpan id;
	      auto key = ZuFwdTuple(type, id);
	      auto i = m_hubIdx.citer<ZmRBTreeGreaterEqual>(key);
	      while (auto node = i()) {
		if (node->key().p<0>() != type) break;
		capture(node->val());
	      }
	    } break;
	    case Filter_::Mode::Exact: {
	      ZuCSpan id = filter.text1();
	      auto key = ZuFwdTuple(type, id);
	      if (auto hub = m_hubIdx.findVal(key)) capture(hub);
	    } break;
	    default: {
	      ZuCSpan prefix = filter.text1();
	      auto key = ZuFwdTuple(type, prefix);
	      auto i = m_hubIdx.citer<ZmRBTreeGreaterEqual>(key);
	      while (auto node = i()) {
		const auto &nodeKey = node->key();
		if (nodeKey.p<0>() != type ||
		    !ZuCSpan{nodeKey.p<1>()}.match(prefix)) break;
		capture(node->val());
	      }
	    } break;
	  }
	};
	if (filter.mode0() == Filter_::Mode::Exact) {
	  captureType(LinkType::T(filter.value0()));
	} else {
	  for (int type = 0; type < LinkType::N; ++type)
	    captureType(LinkType::T(type));
	}
      });
    }
      break;
    case Group::DB: {
      DBMgr::guard(
	  [this, pending, &filter]() {
	pending->dbs.ensure(m_dbIdx.count_());
	pending->hosts.ensure(m_dbHostIdx.count_());
	pending->tables.ensure(m_dbTableIdx.count_());
	unsigned count = 0;
	auto capture = [pending, &count](DB *db) {
	  App_::Observation<DBTelemetry> *sample;
	  if (count < pending->dbs.length()) {
	    sample = &pending->dbs[count];
	    auto threads = ZuMv(sample->value.threads);
	    threads.clear();
	    *sample = App_::Observation<DBTelemetry>{};
	    sample->value.threads = ZuMv(threads);
	  } else
	    sample = new (pending->dbs.push()) App_::Observation<DBTelemetry>;
	  ++count;
	  db->telemetry(sample->value);
	  db->allDBHosts({[pending](DBHost *host) {
	    auto data = new (pending->hosts.push()) App_::Observation<DBHostTelemetry>;
	    host->telemetry(data->value);
	  }});
	  db->allDBTables({[pending](DBTable *table) {
	    auto data = new (pending->tables.push()) App_::Observation<DBTableTelemetry>;
	    table->telemetry(data->value);
	  }});
	};
	if (filter.all()) {
	  auto i = m_dbIdx.citer();
	  while (auto node = i()) capture(node->val());
	} else if (filter.mode0() == Filter_::Mode::Exact) {
	  if (auto db = m_dbIdx.findVal(filter.text0())) capture(db);
	} else {
	  ZuCSpan prefix = filter.text0();
	  auto i = m_dbIdx.citer<ZmRBTreeGreaterEqual>(prefix);
	  while (auto node = i()) {
	    if (!ZuCSpan{node->key()}.match(prefix)) break;
	    capture(node->val());
	  }
	}
	pending->dbs.length(count);
      });
    }
      break;
    case Group::App:
      if (!filter.all() &&
	  (filter.mode0() == Filter_::Mode::Exact ?
	    !filter.stringExact(m_cf.id) :
	    !filter.stringPrefix(m_cf.id))) break;
      pending->app.captureNs = Zm::monotonicNS();
      appTelemetry(pending->app.value);
      pending->appCaptured = true;
      break;
    default:
      return false;
  }

  m_state->pending.addNode(ZuMv(snapshot).release());
  if (sub_) {
    sub_->snapshot = pending;
    sub_->running = true;
  }
  scheduler_()->run([this, seqNo]() {
    snapshot_1(seqNo);
  }, m_cf.workerThread);
  return true;
}

void App::snapshot_1(uint64_t seqNo)
{
  if (!active_()) return;
  App_::Pending_ *pending = m_state->pending.findPtr(seqNo);
  if (!pending) return;
  unsigned budget = m_cf.maxPending;
  bool done = false;
  auto sendBatch = [this, pending, seqNo, &budget](
      unsigned type, const auto &samples) {
    unsigned n = samples.length();
    while (pending->offset < n && budget) {
      if (!publish_(App_::telemetryFrame(
	  m_state->frame, m_cf.id, seqNo, type, samples[pending->offset++])))
	pending->incomplete = true;
      --budget;
    }
    return pending->offset == n;
  };

  switch (pending->group) {
    case Group::Heap:
      done = sendBatch(TelemetryBody::HeapTelemetry, pending->heaps);
      break;
    case Group::Hash:
      done = sendBatch(TelemetryBody::HashTelemetry, pending->hashes);
      break;
    case Group::Thread:
      done = sendBatch(TelemetryBody::ThreadTelemetry, pending->threads);
      break;
    case Group::Mx:
      done = sendBatch(TelemetryBody::MxTelemetry, pending->mxs);
      break;
    case Group::Queue:
      done = sendBatch(TelemetryBody::QueueTelemetry, pending->queues);
      break;
    case Group::Hub:
      while (budget && pending->stage < 3) {
	bool stageDone;
	switch (pending->stage) {
	  case 0:
	    stageDone = sendBatch(
	      TelemetryBody::HubTelemetry, pending->hubs);
	    break;
	  case 1:
	    stageDone = sendBatch(
	      TelemetryBody::LinkTelemetry, pending->links);
	    break;
	  default:
	    stageDone = sendBatch(
	      TelemetryBody::PoolTelemetry, pending->pools);
	    break;
	}
	if (!stageDone) break;
	++pending->stage;
	pending->offset = 0;
      }
      done = pending->stage == 3;
      break;
    case Group::DB:
      while (budget && pending->stage < 3) {
	bool stageDone;
	switch (pending->stage) {
	  case 0:
	    stageDone = sendBatch(
	      TelemetryBody::DBTelemetry, pending->dbs);
	    break;
	  case 1:
	    stageDone = sendBatch(
	      TelemetryBody::DBHostTelemetry, pending->hosts);
	    break;
	  default:
	    stageDone = sendBatch(
	      TelemetryBody::DBTableTelemetry, pending->tables);
	    break;
	}
	if (!stageDone) break;
	++pending->stage;
	pending->offset = 0;
      }
      done = pending->stage == 3;
      break;
    case Group::App:
      if (pending->appCaptured && !pending->offset) {
	if (!publish_(App_::telemetryFrame(m_state->frame, m_cf.id, seqNo,
	    TelemetryBody::AppTelemetry, pending->app)))
	  pending->incomplete = true;
	pending->offset = 1;
      }
      done = !pending->appCaptured || pending->offset;
      break;
    case Group::Alert:
    default:
      done = true;
      break;
  }

  if (done) {
    snapshot_2(pending);
    return;
  }
  scheduler_()->run([this, seqNo]() {
    snapshot_1(seqNo);
  }, m_cf.workerThread);
}

void App::snapshot_2(App_::Pending_ *pending)
{
  auto sub = static_cast<App_::Subscription *>(pending->sub);
  if (sub) {
    sub->snapshot = nullptr;
    sub->running = false;
  }
  EOS eos{m_cf.id, pending->seqNo, pending->incomplete, pending->captureNs};
  if (pending->group == Group::Heap) eos.recordCount = pending->heaps.length();
  if (pending->group == Group::Hash) eos.recordCount = pending->hashes.length();
  sendEOS(eos);
  m_state->releaseSnapshot(pending);

  if (sub && sub->dirty) {
    sub->dirty = false;
    if (*sub->due) {
      m_state->due[unsigned(sub->group)].delNode(sub);
      sub->due.null();
    }
    runSubscription(sub);
  }
  armTimer_();
}

void App::sendAck(
    uint64_t seqNo, AckStatus::T status, uint32_t interval)
{
  auto &frame = m_state->frame;
  auto &fbb = frame.builder();
  auto nested = fbb.startNested();
  auto ack = Zfb::save(fbb, Ack{m_cf.id, seqNo, interval, uint8_t(status)});
  publishRaw(frame.finish(saveMsg(fbb, nested, Body::Ack, ack)),
    App_::Delivery::Control);
}

void App::sendError(uint64_t seqNo, int32_t code, ZuCSpan message)
{
  auto &frame = m_state->frame;
  auto &fbb = frame.builder();
  auto nested = fbb.startNested();
  auto error = Zfb::save(fbb, Error{ErrorMessage{message}, m_cf.id, seqNo, code});
  publishRaw(frame.finish(saveMsg(fbb, nested, Body::Error, error)),
    App_::Delivery::Control);
}

void App::sendEOS(const EOS &data)
{
  auto &frame = m_state->frame;
  auto &fbb = frame.builder();
  auto nested = fbb.startNested();
  auto eos = Zfb::save(fbb, data);
  publishRaw(frame.finish(saveMsg(fbb, nested, Body::EOS, eos)),
    App_::Delivery::Control);
}

} // Ztc
