//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>

#include <zof/ZuTestUtil.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmHash.hh>

#include <zof/ZtString.hh>


#include <zof/ZiFile.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZiPIDFile.hh>

#include <zof/ZtcApp.hh>
#include <zof/ZfCf.hh>
#include <zof/ZtcMsg.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"
#include "ZiTestRing.hh"
#include "ZtcTestClient.hh"

using namespace ZuTestUtil;

struct FixtureQueue : Ztc::Queue {
  TelKey telKey() const override { return {"same-hub", "same-child", Ztc::QueueType::Rx}; }
  void telemetry(Ztc::QueueTelemetry &data) const override {
    data.ownerID = "same-hub";
    data.id = "same-child";
    data.type = Ztc::QueueType::Rx;
  }
};

struct FixtureLink : Ztc::Link {
  Ztc::LinkType::T type;
  explicit FixtureLink(Ztc::LinkType::T type_) : type{type_} { }
  TelKey telKey() const override { return {"same-hub", "same-child", type}; }
  void telemetry(Ztc::LinkTelemetry &data) const override {
    data.hubID = "same-hub";
    data.id = "same-child";
    data.type = type;
  }
  unsigned allQueues(Ztc::QueueMgr::AllFn fn) const override {
    FixtureQueue queue;
    fn(&queue);
    return 1;
  }
  void up() override { }
  void down() override { }
};

struct FixturePool : Ztc::Pool {
  Ztc::LinkType::T type;
  explicit FixturePool(Ztc::LinkType::T type_) : type{type_} { }
  TelKey telKey() const override { return {"same-hub", "same-child", type}; }
  void telemetry(Ztc::PoolTelemetry &data) const override {
    data.hubID = "same-hub";
    data.id = "same-child";
    data.type = type;
  }
  unsigned allQueues(Ztc::QueueMgr::AllFn fn) const override {
    FixtureQueue queue;
    fn(&queue);
    return 1;
  }
};

struct FixtureHub : Ztc::Hub {
  mutable FixtureLink	link;
  mutable FixturePool	pool;
  explicit FixtureHub(Ztc::LinkType::T type) : link{type}, pool{type} {
    Ztc::HubMgr::add(this);
  }
  ~FixtureHub() { Ztc::HubMgr::del(this); }
  TelKey telKey() const override { return {link.type, "same-hub"}; }
  void telemetry(Ztc::HubTelemetry &data) const override {
    data.id = "same-hub";
    data.linkType = link.type;
    data.nLinks = 1;
  }
  bool start() override { return true; }
  bool stop() override { return true; }
  unsigned allLinks(AllLinksFn fn) const override { fn(&link); return 1; }
  unsigned allPools(AllPoolsFn fn) const override { fn(&pool); return 1; }
};

struct SnapshotResult {
  Ztc::AckStatus::T	status = Ztc::AckStatus::Invalid;
  uint32_t		interval = 0;
  unsigned		frames = 0;
  unsigned		linkProtocols = 0, poolProtocols = 0;
  unsigned		linkQueueProtocols = 0, poolQueueProtocols = 0;
  unsigned		mxQueues = 0;
  Ztc::RAG::T		rag = Ztc::RAG::Off;
  uint32_t		ztcver = 0;
  uint64_t		captureNs = 0;
  uint64_t		endCaptureNs = 0;
  uint32_t		endCount = ZuCmp<uint32_t>::null();
  bool			sameCapture = true;
  bool			valid = false;
  bool			app = false;
};

static bool sendRequest(
    uint64_t seqNo, Ztc::Group::T group, ZuCSpan filter,
    uint32_t interval, bool subscribe,
    ZuCSpan id = {})
{
  auto frame = ZtcTestClient::request(
    seqNo, group, filter, interval, subscribe, 0, 0, id);
  return frame && ZtcTestClient::writeAll(1, frame->cspan());
}

static SnapshotResult ack(ZuCSpan publisher, uint64_t seqNo)
{
  SnapshotResult result;
  auto frame = ZtcTestClient::readFrame(1);
  auto msg = frame ? Ztc::msg(frame->ptr<Ztc::Hdr>()) : Ztc::MsgView{};
  auto ack_ = msg && Ztc::msgBody(msg).tag() == Ztc::Body::Ack ?
    Ztc::msgBody(msg).get<Ztc::Body::Ack>() : Zfb::View<Ztc::Ack>{};
  if (!ack_ || ack_.get<Ztc::ZfField(Ack, seqNo)>() != seqNo ||
      ack_.get<Ztc::ZfField(Ack, id)>() != publisher)
    return result;
  result.status = ack_.get<Ztc::ZfField(Ack, status)>();
  result.interval = ack_.get<Ztc::ZfField(Ack, interval)>();
  result.valid = true;
  return result;
}

static SnapshotResult receive(ZuCSpan publisher, uint64_t seqNo)
{
  SnapshotResult result;
  for (;;) {
    auto frame = ZtcTestClient::readFrame(1, seqNo != 0);
    auto msg = frame ? Ztc::msg(frame->ptr<Ztc::Hdr>()) : Ztc::MsgView{};
    if (!msg) return result;
    if (Ztc::msgBody(msg).tag() == Ztc::Body::Telemetry) {
      auto tel = Ztc::msgBody(msg).tag() == Ztc::Body::Telemetry ?
      Ztc::msgBody(msg).get<Ztc::Body::Telemetry>() : Zfb::View<Ztc::Telemetry>{};
      if (!tel || tel.get<Ztc::ZfField(Telemetry, seqNo)>() != seqNo ||
	  tel.get<Ztc::ZfField(Telemetry, id)>() != publisher)
	return result;
      auto captureNs = tel.get<Ztc::ZfField(Telemetry, captureNs)>();
      if (!result.frames) result.captureNs = captureNs;
      else if (result.captureNs != captureNs) result.sameCapture = false;
      auto value = tel.get<Ztc::ZfField(Telemetry, value)>();
      if (value.tag() == Ztc::TelemetryBody::AppTelemetry) {
	auto app = value.get<Ztc::TelemetryBody::AppTelemetry>();
	if (!app) return result;
	result.app = true;
	result.rag = app.get<Ztc::ZfField(AppTelemetry, rag)>();
	result.ztcver = app.get<Ztc::ZfField(AppTelemetry, ztcver)>().value();
      } else if (value.tag() == Ztc::TelemetryBody::LinkTelemetry) {
	auto link = value.get<Ztc::TelemetryBody::LinkTelemetry>();
	unsigned protocol = link.get<Ztc::ZfField(LinkTelemetry, type)>();
	if (protocol < 8) result.linkProtocols |= 1U << protocol;
      } else if (value.tag() == Ztc::TelemetryBody::PoolTelemetry) {
	auto pool = value.get<Ztc::TelemetryBody::PoolTelemetry>();
	unsigned protocol = pool.get<Ztc::ZfField(PoolTelemetry, type)>();
	if (protocol < 8) result.poolProtocols |= 1U << protocol;
      } else if (value.tag() == Ztc::TelemetryBody::QueueTelemetry) {
	auto queue = value.get<Ztc::TelemetryBody::QueueTelemetry>();
	auto kind = queue.get<Ztc::ZfField(QueueTelemetry, ownerKind)>();
	auto engineID = queue.get<Ztc::ZfField(QueueTelemetry, ownerEngineID)>();
	auto objectID = queue.get<Ztc::ZfField(QueueTelemetry, ownerObjectID)>();
	unsigned protocol = queue.get<Ztc::ZfField(QueueTelemetry, ownerProtocol)>();
	if (protocol < 8 && engineID == "same-hub" && objectID == "same-child") {
	  if (kind == Ztc::QueueOwnerKind::Link) result.linkQueueProtocols |= 1U << protocol;
	  if (kind == Ztc::QueueOwnerKind::Pool) result.poolQueueProtocols |= 1U << protocol;
	}
	if (kind == Ztc::QueueOwnerKind::Multiplexer && objectID == "ztc-app-test")
	  ++result.mxQueues;
      }
      ++result.frames;
      continue;
    }
    auto eos = Ztc::msgBody(msg).tag() == Ztc::Body::EOS ?
      Ztc::msgBody(msg).get<Ztc::Body::EOS>() : Zfb::View<Ztc::EOS>{};
    if (eos) {
      result.endCaptureNs = eos.get<Ztc::ZfField(EOS, captureNs)>();
      result.endCount = eos.get<Ztc::ZfField(EOS, recordCount)>();
    }
    result.valid = eos && !eos.get<Ztc::ZfField(EOS, incomplete)>() &&
      eos.get<Ztc::ZfField(EOS, seqNo)>() == seqNo &&
      eos.get<Ztc::ZfField(EOS, id)>() == publisher;
    return result;
  }
}

static SnapshotResult snapshot(
    ZuCSpan publisher, uint64_t seqNo, Ztc::Group::T group, ZuCSpan filter)
{
  SnapshotResult result;
  if (!sendRequest(seqNo, group, filter, 0, true)) return result;
  result = ack(publisher, seqNo);
  if (!result.valid || result.status != Ztc::AckStatus::OK)
    return result;
  auto body = receive(publisher, seqNo);
  body.status = result.status;
  body.interval = result.interval;
  return body;
}

static uint64_t heapAllocs(ZuCSpan id)
{
  uint64_t count = 0;
  Ztc::HeapMgr::capture(
    [id](Ztc::Heap *heap) { return heap->telKey().p<0>() == id; },
    [&count](const auto &samples, uint64_t) {
      if (samples.length()) count = samples[0].globalHeapAllocs;
    });
  return count;
}

static void initFinal()
{
  ZuTestScopeRT(initFinal);
  Ztc::App app;
  ZuCheckRT(!app.start());
  ZuCheckRT(app.state() == ZmEngineState::Stopped);
  app.final();
  Ztc::AppCf cf;
  cf.id = "cold-publisher";
  ZuCheckRT(app.init(cf));
  ZuCheckRT(app.state() == ZmEngineState::Stopped);
  auto sink = app.alertSink();
  ZuCheckRT(bool(sink));
  app.final(); // no scheduler/control/request thread was ever created
  sink = nullptr;
  app.rag(Ztc::RAG::Red);
  bool immediate = false;
  app.rag([&immediate](Ztc::RAG::T value) { immediate = value == Ztc::RAG::Red; });
  ZuCheckRT(immediate);
  ZuCheckRT(app.init(cf));
  app.final();
}

static void appTest()
{
  ZuTestScope(appTest);

  Ztc::AppCf cf;
  ZuCheck(cf.id == ZiProgram::name());
  auto parsed = ZfCf::scan("id: test-publisher");
  Ztc::AppCf loadedCf;
  ZfCf::handler<Ztc::AppCf>(parsed.p<1>()).update(loadedCf);
  ZuCheck(loadedCf.id == "test-publisher");
  ZuCheck(loadedCf.version == "10.0.0");
  ZuCheck(loadedCf.role == "server");
  ZuCheck(loadedCf.reqSize == Ztc::AppCf::DefltReqSize);
  {
    Ztc::App invalid;
    Ztc::AppCf invalidCf = cf;
    invalidCf.id = {};
    ZuCheck(!invalid.init(invalidCf));
  }
  {
    Ztc::App invalid;
    Ztc::AppCf invalidCf = cf;
    invalidCf.reqTimeout = 0;
    ZuCheck(!invalid.init(invalidCf));
  }
  {
    Ztc::App invalid;
    Ztc::AppCf invalidCf = cf;
    invalidCf.reqSize = invalidCf.maxFrame;
    ZuCheck(!invalid.init(invalidCf));
  }
  {
    Ztc::App invalid;
    Ztc::AppCf invalidCf = cf;
    invalidCf.scheduler.nThreads = 1;
    ZuCheck(!invalid.init(invalidCf));
  }
  {
    Ztc::App invalid;
    Ztc::AppCf invalidCf = cf;
    invalidCf.workerThread = invalidCf.timerThread;
    ZuCheck(!invalid.init(invalidCf));
  }

  ZiTestDir fixture;
  bool ready = fixture.init("ZtcAppTest-registry") == Zi::OK;
  ZuCheck(ready);
  if (!ready) return;
  ZiTestRing telemetry{"ZtcAppTest-telemetry"}, requestRing{"ZtcAppTest-request"};
  const auto &telName = telemetry.name();
  cf.id = requestRing.name();
  auto pidDir = ZiFile::leafname(fixture.path());
  Zt::setenv("ZTC_RING", telName);
  Zt::setenv("ZTC_DIR", pidDir);

  ZiMxParams params;
  params.scheduler([](auto &scheduler) {
    scheduler.id("ztc-app-test").nThreads(2)
      .thread(1, [](auto &thread) { thread.isolated(true); })
      .thread(2, [](auto &thread) { thread.isolated(true); });
  }).rxThread(1).txThread(2);
  ZiMultiplex mx{ZuMv(params)};
  ZuCheck(mx.start());

  Ztc::App app;
  cf.scheduler.nThreads = 3;
  cf.timerThread = 2;
  cf.workerThread = 3;
  cf.minInterval = 50;
  cf.maxInterval = 1000;
  cf.maxSubs = 2;
  cf.maxPending = 2;
  ZuCheck(app.init(cf));
  Zi::Path pidName;
  pidName << pidDir << '/' << cf.id << ".pid";
  Zi::Path pidPath = ZiFile::append(ZiFile::tmpDir(), pidName);
  {
    ZiPIDFile owner;
    ZuCheck(owner.init(ZiFile::tmpDir(), pidName) == ZiPIDFile::OK);
    ZuCheck(!app.start());
    ZuCheck(app.state() == ZmEngineState::Stopped);
    app.final(); // PID admission failure has retired every runtime child
    ZuCheck(ZiStat{pidPath}.exists()); // failed contender cannot unlink owner
  }
  ZuCheck(!ZiStat{pidPath}.exists());
  ZtcTestClient::Ring startup{ZiRingParams{telName, 0}.initial(cf.telRingSize).timeout(1)};
  ZuCheck(startup.open(ZtcTestClient::Ring::Write) == Zu::OK);
  startup.close();
  ZuCheck(startup.open(ZtcTestClient::Ring::Read) == Zu::OK);
  ZuCheck(startup.attach() == Zu::OK);
  ZuCheck(app.init(cf));
  ZuCheck(app.start());
  ZuCheck(app.start());

  // Startup publishes AppTelemetry on the worker before request traffic.
  ZmBlock<>{}([&app](auto wake) {
    app.rag([wake = ZuMv(wake)](Ztc::RAG::T) mutable { wake(); });
  });
  auto frame = static_cast<const Ztc::Hdr *>(startup.shift());
  auto startupMsg = Ztc::msg(frame);
  auto inventory = startupMsg && Ztc::msgBody(startupMsg).tag() == Ztc::Body::Telemetry ?
    Ztc::msgBody(startupMsg).get<Ztc::Body::Telemetry>() : Ztc::TelemetryView{};
  auto live = inventory &&
    inventory.get<Ztc::ZfField(Telemetry, value)>().tag() == Ztc::TelemetryBody::AppTelemetry ?
      inventory.get<Ztc::ZfField(Telemetry, value)>().get<Ztc::TelemetryBody::AppTelemetry>() :
      Zfb::View<Ztc::AppTelemetry>{};
  ZuCheck(live && live.get<Ztc::ZfField(AppTelemetry, rag)>() == Ztc::RAG::Green &&
    inventory.get<Ztc::ZfField(Telemetry, captureNs)>());
  if (frame) startup.shift2(Ztc::ringSize(frame));
  startup.detach();
  startup.close();

  ZuCheck(ZiStat{pidPath}.exists());
  ZuCheck(ZtcTestClient::client().connect(cf.id));

  auto zero = snapshot(cf.id, 0, Ztc::Group::App, "*");
  ZuCheck(zero.valid && zero.app);
  auto gap = snapshot(cf.id, 2, Ztc::Group::App, "*");
  ZuCheck(gap.valid && gap.app);
  ZuCheck(sendRequest(1, Ztc::Group::App, "*", 0, true));
  ZuCheck(!ZtcTestClient::readFrame(1));
  ZuCheck(sendRequest(2, Ztc::Group::App, "*", 0, true));
  ZuCheck(!ZtcTestClient::readFrame(1));
  ZuCheck(sendRequest(3, Ztc::Group::App, "*", 500, true));
  auto admissionAck = ack(cf.id, 3);
  auto admissionSnapshot = receive(cf.id, 3);
  ZuCheck(admissionAck.valid && admissionAck.interval == 500 &&
    admissionSnapshot.valid);
  ZuCheck(sendRequest(3, Ztc::Group::App, "*", 0, false));
  auto unsubscribeAck = ack(cf.id, 3);
  ZuCheck(unsubscribeAck.valid &&
    unsubscribeAck.status == Ztc::AckStatus::OK);

  auto warm = snapshot(cf.id, 4, Ztc::Group::Thread, "*");
  ZuCheck(warm.valid && warm.frames > 1);
  auto frames = heapAllocs("Ztc.App.Frame");
  auto pending = heapAllocs("Ztc.App.Pending");
  auto samples = heapAllocs("Ztc.App.ThreadSamples");
  auto repeated = snapshot(cf.id, 5, Ztc::Group::Thread, "*");
  ZuCheck(repeated.valid && repeated.frames == warm.frames);
  // Only the incoming request needs an owned frame.
  ZuCheck(heapAllocs("Ztc.App.Frame") == frames + 1);
  ZuCheck(heapAllocs("Ztc.App.Pending") == pending);
  ZuCheck(heapAllocs("Ztc.App.ThreadSamples") == samples);

  ZmHash<int> first{"cap-hash"}, second{"cap-hash"}, third{"cap-hash"};
  ZmHash<int> fourth{"cap-hash-2"}, unrelated{"other-hash"};
  auto exact = snapshot(cf.id, 6, Ztc::Group::Hash, "cap-hash");
  auto prefix = snapshot(cf.id, 7, Ztc::Group::Hash, "cap-hash*");
  auto empty = snapshot(cf.id, 8, Ztc::Group::Hash, "unknown-hash");
  ZuCheck(exact.valid && exact.frames == 3 && exact.captureNs && exact.sameCapture);
  ZuCheck(prefix.valid && prefix.frames == 4 &&
    prefix.captureNs > exact.captureNs && prefix.sameCapture);
  ZuCheck(exact.endCaptureNs == exact.captureNs && prefix.endCaptureNs == prefix.captureNs);
  ZuCheck(exact.endCount == 3 && prefix.endCount == 4);
  ZuCheck(empty.valid && !empty.frames && !empty.endCount &&
    empty.endCaptureNs > prefix.endCaptureNs);

  constexpr uint64_t SeqNo = uint64_t(0x123456789abcdef0);
  {
    FixtureHub tcp{Ztc::LinkType::TCP};
    {
      FixtureHub tls{Ztc::LinkType::TLS};
      constexpr unsigned protocols = (1U << Ztc::LinkType::TCP) | (1U << Ztc::LinkType::TLS);
      auto scopedQueues = snapshot(cf.id, SeqNo - 4, Ztc::Group::Queue, "Rx:same-hub:same-child");
      ZuCheck(scopedQueues.valid && scopedQueues.frames == 4 &&
	scopedQueues.linkQueueProtocols == protocols &&
	scopedQueues.poolQueueProtocols == protocols);
      auto prefixQueues = snapshot(cf.id, SeqNo - 3, Ztc::Group::Queue, "Rx:same-h*:same-ch*");
      ZuCheck(prefixQueues.valid && prefixQueues.frames == 4 &&
	prefixQueues.linkQueueProtocols == protocols &&
	prefixQueues.poolQueueProtocols == protocols);
      auto scopedHubs = snapshot(cf.id, SeqNo - 2, Ztc::Group::Hub, "*:same-hub");
      ZuCheck(scopedHubs.valid && scopedHubs.frames == 6 &&
	scopedHubs.linkProtocols == protocols && scopedHubs.poolProtocols == protocols);
    }
    auto survivor = snapshot(cf.id, SeqNo - 1, Ztc::Group::Queue, "Rx:same-hub:same-child");
    ZuCheck(survivor.valid && survivor.frames == 2 &&
      survivor.linkQueueProtocols == (1U << Ztc::LinkType::TCP) &&
      survivor.poolQueueProtocols == (1U << Ztc::LinkType::TCP));
  }
  auto appResult = snapshot(cf.id, SeqNo, Ztc::Group::App, "*");
  ZuCheck(appResult.valid && appResult.app && appResult.frames == 1 &&
    appResult.ztcver == Z_VERSION);

  auto heaps = snapshot(cf.id, SeqNo + 1, Ztc::Group::Heap, "*");
  ZuCheck(heaps.valid && heaps.frames && heaps.captureNs && heaps.sameCapture &&
    heaps.endCaptureNs == heaps.captureNs && heaps.endCount == heaps.frames);
  auto hashes = snapshot(cf.id, SeqNo + 2, Ztc::Group::Hash, "*");
  ZuCheck(hashes.valid && hashes.frames);
  auto threads = snapshot(cf.id, SeqNo + 3, Ztc::Group::Thread, "*");
  ZuCheck(threads.valid && threads.frames);
  auto mxs = snapshot(cf.id, SeqNo + 4, Ztc::Group::Mx, "ztc-app-test");
  ZuCheck(mxs.valid && mxs.frames == 1);
  auto queues = snapshot(cf.id, SeqNo + 5, Ztc::Group::Queue, "*:ztc-app-test:*");
  ZuCheck(queues.valid && queues.frames == 2 && queues.mxQueues == 2);
  auto hubs = snapshot(cf.id, SeqNo + 6, Ztc::Group::Hub, "*:*");
  ZuCheck(hubs.valid);
  auto dbs = snapshot(cf.id, SeqNo + 7, Ztc::Group::DB, "*");
  ZuCheck(dbs.valid);
  auto none = snapshot(cf.id, SeqNo + 8, Ztc::Group::App, "other");
  ZuCheck(none.valid && !none.frames);

  ZuCheck(sendRequest(
    SeqNo + 9, Ztc::Group::App, "*", 0, true, cf.id));
  auto targetedAck = ack(cf.id, SeqNo + 9);
  auto targeted = receive(cf.id, SeqNo + 9);
  ZuCheck(targetedAck.valid &&
    targetedAck.status == Ztc::AckStatus::OK &&
    targeted.valid && targeted.app && targeted.frames == 1);

  ZuCheck(sendRequest(
    SeqNo + 10, Ztc::Group::App, "*", 0, true, "other"));
  ZuCheck(!ZtcTestClient::readFrame(1));

  ZuCheck(sendRequest(
    SeqNo + 11, Ztc::Group::App, "*", 0, true));
  auto wildcardAck = ack(cf.id, SeqNo + 11);
  auto wildcard = receive(cf.id, SeqNo + 11);
  ZuCheck(wildcardAck.valid &&
    wildcardAck.status == Ztc::AckStatus::OK &&
    wildcard.valid && wildcard.app && wildcard.frames == 1);

  Ztc::Hdr badHdr{uint32_t(4)};
  uint32_t badBody = 0;
  ZmRef<ZiIOBuf> bad = ZtcTestClient::allocFrame();
  unsigned badSize = sizeof(badHdr) + sizeof(badBody);
  ZuCheck(bad->alloc(badSize));
  memcpy(bad->data(), &badHdr, sizeof(badHdr));
  memcpy(bad->data() + sizeof(badHdr), &badBody, sizeof(badBody));
  bad->length = badSize;
  ZuCheck(ZtcTestClient::writeAll(1, bad->cspan()));
  auto errorFrame = ZtcTestClient::readFrame(1);
  auto errorMsg = errorFrame ?
    Ztc::msg(errorFrame->ptr<Ztc::Hdr>()) : Ztc::MsgView{};
  auto error = errorMsg && Ztc::msgBody(errorMsg).tag() == Ztc::Body::Error ?
    Ztc::msgBody(errorMsg).get<Ztc::Body::Error>() : Zfb::View<Ztc::Error>{};
  ZuCheck(error);
  ZuCheck(!error || error.get<Ztc::ZfField(Error, seqNo)>() == ZuCmp<uint64_t>::null(),
    ZuTestUtil::log("unexpected error sequence ",
      error ? error.get<Ztc::ZfField(Error, seqNo)>() : uint64_t{}));
  ZuCheck(!error || error.get<Ztc::ZfField(Error, id)>() == cf.id);

  ZuCheck(sendRequest(SeqNo + 12, Ztc::Group::App, "*", 500, true));
  auto subAck = ack(cf.id, SeqNo + 12);
  auto subSnapshot = receive(cf.id, SeqNo + 12);
  ZuCheck(subAck.valid && subAck.interval == 500 && subSnapshot.valid);
  // Distinct consumers of the same group/filter own distinct subscriptions.
  ZuCheck(sendRequest(SeqNo + 13, Ztc::Group::App, "*", 500, true));
  auto secondAck = ack(cf.id, SeqNo + 13);
  auto secondSnapshot = receive(cf.id, SeqNo + 13);
  ZuCheck(secondAck.valid && secondAck.status == Ztc::AckStatus::OK &&
    secondSnapshot.valid);
  app.rag(Ztc::RAG::Red);
  // Ring waits are milliseconds; allow several 500 ms sampling intervals.
  unsigned liveAttempts = cf.maxInterval * 4;
  bool firstUpdated = false, secondUpdated = false;
  for (unsigned n = 0; n < 12 && !(firstUpdated && secondUpdated); ++n) {
    auto frame = ZtcTestClient::readFrame(1, true, liveAttempts);
    auto msg = frame ? Ztc::msg(frame->ptr<Ztc::Hdr>()) : Ztc::MsgView{};
    if (!msg) break;
    if (Ztc::msgBody(msg).tag() != Ztc::Body::Telemetry) continue;
    auto tel = Ztc::msgBody(msg).tag() == Ztc::Body::Telemetry ?
      Ztc::msgBody(msg).get<Ztc::Body::Telemetry>() : Zfb::View<Ztc::Telemetry>{};
    auto data = tel.get<Ztc::ZfField(Telemetry, value)>().tag() ==
	    Ztc::TelemetryBody::AppTelemetry ?
	  tel.get<Ztc::ZfField(Telemetry, value)>().get<Ztc::TelemetryBody::AppTelemetry>() :
	  Zfb::View<Ztc::AppTelemetry>{};
    if (!data || data.get<Ztc::ZfField(AppTelemetry, rag)>() != Ztc::RAG::Red) continue;
    if (tel.get<Ztc::ZfField(Telemetry, seqNo)>() == SeqNo + 12) firstUpdated = true;
    if (tel.get<Ztc::ZfField(Telemetry, seqNo)>() == SeqNo + 13) secondUpdated = true;
  }
  ZuCheck(firstUpdated && secondUpdated);
  // Cancel only the second consumer, then check another update on the first.
  ZuCheck(sendRequest(SeqNo + 13, Ztc::Group::App, "*", 0, false));
  bool cancelled = false;
  for (unsigned n = 0; n < 8 && !cancelled; ++n) {
    auto frame = ZtcTestClient::readFrame(1);
    auto msg = frame ? Ztc::msg(frame->ptr<Ztc::Hdr>()) : Ztc::MsgView{};
    if (!msg) break;
    auto value = Ztc::msgBody(msg).tag() == Ztc::Body::Ack ?
      Ztc::msgBody(msg).get<Ztc::Body::Ack>() : Zfb::View<Ztc::Ack>{};
    cancelled = value && value.get<Ztc::ZfField(Ack, seqNo)>() == SeqNo + 13 &&
	value.get<Ztc::ZfField(Ack, status)>() == Ztc::AckStatus::OK;
  }
  ZuCheck(cancelled);
  app.rag(Ztc::RAG::Green);
  bool survivorUpdated = false;
  for (unsigned n = 0; n < 8 && !survivorUpdated; ++n) {
    auto frame = ZtcTestClient::readFrame(1, true, liveAttempts);
    auto msg = frame ? Ztc::msg(frame->ptr<Ztc::Hdr>()) : Ztc::MsgView{};
    if (!msg) break;
    auto tel = Ztc::msgBody(msg).tag() == Ztc::Body::Telemetry ?
      Ztc::msgBody(msg).get<Ztc::Body::Telemetry>() : Zfb::View<Ztc::Telemetry>{};
    auto value = tel && tel.get<Ztc::ZfField(Telemetry, value)>().tag() ==
	Ztc::TelemetryBody::AppTelemetry ?
      tel.get<Ztc::ZfField(Telemetry, value)>().get<Ztc::TelemetryBody::AppTelemetry>() :
      Zfb::View<Ztc::AppTelemetry>{};
    survivorUpdated = value && tel.get<Ztc::ZfField(Telemetry, seqNo)>() == SeqNo + 12 &&
	value.get<Ztc::ZfField(AppTelemetry, rag)>() == Ztc::RAG::Green;
  }
  ZuCheck(survivorUpdated);
  bool survivorEOS = false;
  for (unsigned n = 0; n < 8 && !survivorEOS; ++n) {
    auto frame = ZtcTestClient::readFrame(1, true, liveAttempts);
    auto msg = frame ? Ztc::msg(frame->ptr<Ztc::Hdr>()) : Ztc::MsgView{};
    if (!msg) break;
    auto value = Ztc::msgBody(msg).tag() == Ztc::Body::EOS ?
      Ztc::msgBody(msg).get<Ztc::Body::EOS>() : Zfb::View<Ztc::EOS>{};
    survivorEOS = value && value.get<Ztc::ZfField(EOS, seqNo)>() == SeqNo + 12;
  }
  ZuCheck(survivorEOS);
  auto reset = ZtcTestClient::request(
    ZuCmp<uint64_t>::null(), Ztc::Group::App, {}, 0, false);
  ZuCheck(reset && ZtcTestClient::writeAll(1, reset->cspan()));
  ZuCheck(sendRequest(
    SeqNo + 14, Ztc::Group::App, "other", 500, true));
  auto resetAck = ack(cf.id, SeqNo + 14);
  ZuCheck(resetAck.valid && resetAck.status == Ztc::AckStatus::OK);
  auto resetSnapshot = receive(cf.id, SeqNo + 14);
  ZuCheck(resetSnapshot.valid && !resetSnapshot.frames);
  reset = ZtcTestClient::request(
    ZuCmp<uint64_t>::null(), Ztc::Group::App, {}, 0, false);
  ZuCheck(reset && ZtcTestClient::writeAll(1, reset->cspan()));

  ZuCheck(app.stop());
  ZuCheck(app.state() == ZmEngineState::Stopped);
  ZuCheck(app.stop());
  auto shutdownFrame = ZtcTestClient::readFrame(1, false);
  auto shutdownMsg = shutdownFrame ?
    Ztc::msg(shutdownFrame->ptr<Ztc::Hdr>()) : Ztc::MsgView{};
  auto shutdown = shutdownMsg &&
    Ztc::msgBody(shutdownMsg).tag() == Ztc::Body::Telemetry ?
    Ztc::msgBody(shutdownMsg).get<Ztc::Body::Telemetry>() : Zfb::View<Ztc::Telemetry>{};
  ZuCheck(shutdown && !shutdown.get<Ztc::ZfField(Telemetry, seqNo)>() &&
    shutdown.get<Ztc::ZfField(Telemetry, value)>().tag() == Ztc::TelemetryBody::Shutdown &&
    shutdown.get<Ztc::ZfField(Telemetry, value)>().get<Ztc::TelemetryBody::Shutdown>());
  ZuCheck(!ZiStat{pidPath}.exists());
  Zt::setenv("ZTC_RING", "ignored");
  Zt::setenv("ZTC_DIR", "ignored");
  app.rag(Ztc::RAG::Amber);
  ZuCheck(app.start());
  ZuCheck(app.start());
  ZuCheck(app.state() == ZmEngineState::Running);
  ZuCheck(ZiStat{pidPath}.exists());
  auto restartFrame = ZtcTestClient::readFrame(1, false);
  auto restartMsg = restartFrame ? Ztc::msg(restartFrame->ptr<Ztc::Hdr>()) : Ztc::MsgView{};
  auto restartInventory = restartMsg && Ztc::msgBody(restartMsg).tag() == Ztc::Body::Telemetry ?
    Ztc::msgBody(restartMsg).get<Ztc::Body::Telemetry>() : Ztc::TelemetryView{};
  auto restartApp = restartInventory &&
    restartInventory.get<Ztc::ZfField(Telemetry, value)>().tag() ==
      Ztc::TelemetryBody::AppTelemetry ?
    restartInventory.get<Ztc::ZfField(Telemetry, value)>()
      .get<Ztc::TelemetryBody::AppTelemetry>() :
    Zfb::View<Ztc::AppTelemetry>{};
  ZuCheck(restartApp && restartApp.get<Ztc::ZfField(AppTelemetry, rag)>() == Ztc::RAG::Amber);
  ZuCheck(ZtcTestClient::client().connect(cf.id));
  auto restarted = snapshot(cf.id, SeqNo + 15, Ztc::Group::App, "*");
  ZuCheck(restarted.valid && restarted.app);
  bool stopped = ZmBlock<bool>{}([&app](auto wake) mutable {
    app.stop([&app, wake = ZuMv(wake)](bool ok) mutable {
      if (ok) app.final(); // scheduler has retired before this callback
      wake(ok);
    });
  });
  ZuCheck(stopped && app.state() == ZmEngineState::Stopped);
  ZuCheck(stopped || app.stop());
  if (!stopped) app.final();
  ZuCheck(mx.stop());
  ZuCheck(!ZiStat{pidPath}.exists());
  ZtcTestClient::final();
#ifndef _WIN32
  // Closing a borrowing client leaves both publisher-owned files attachable.
  ZtcTestClient::Ring remaining{ZiRingParams{telName, 0}};
  ZuCheck(remaining.open(ZtcTestClient::Ring::Write) == Zi::OK);
  remaining.close();
  remaining.init(ZiRingParams{cf.id, 0});
  ZuCheck(remaining.open(ZtcTestClient::Ring::Write) == Zi::OK);
  remaining.close();
#endif
  ZuCheck(fixture.close() == Zi::OK);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZiTest::init("ZtcAppTest");

  ZiLog::start();
  ZuTestMain();
  ZuTestCall(initFinal);
  ZuTestCall(appTest);
  ZtcTestClient::final();
  ZiLog::stop();
  return 0;
}
