//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// The fixture uses an RSA method to pause within a real EVP async job.
#define OPENSSL_SUPPRESS_DEPRECATED
#include <fcntl.h>
#include <openssl/pem.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmSemaphore.hh>

#include <zof/Ztls.hh>
#include <zof/ZtlsEngineOpenSSL.hh>

#include "ztlspacketcert.hh"

using namespace ZuTestUtil;

namespace ztlsrxpackettest_ {

enum { PayloadSize = (32 << 10) + 37, Timeout = 15 };

struct InputStats {
  ZmAtomic<unsigned>	acquired{0}, released{0}, errors{0};
};
static InputStats *inputStats;

struct Input : ZiRxQueue::Node {
  unsigned	originalSize;
  Input(
    uint8_t *data, uint32_t size, Zi::IOBufAllocator_ *allocator, void *owner = nullptr,
    uint32_t length = 0, bool builtin = false, bool registered = false)
  :
    ZiRxQueue::Node{data, size, allocator, owner, length, builtin, registered}, originalSize{size}
  { ++inputStats->acquired; }
  ~Input()
  {
    if (size != originalSize || registered()) ++inputStats->errors;
    ++inputStats->released;
  }
};

struct State {
  uint8_t		payload[PayloadSize];
  ZmSemaphore		listening, done, pendingReady;
  ZmSemaphore		incumbentReady, incumbentClosed;
  ZmSemaphore		txGate, retryReady;
  ZmSemaphore		handoffEntered, handoffStopQueued, handoffStopped;
  ZmSemaphore		signerPeerGone, successorReady, successorEchoed;
  ZmAtomic<unsigned>	errors{0}, cliBytes{0}, srvBytes{0}, records{0};
  InputStats		input;
  Zi::IOBufAllocator	*cliRx = nullptr, *srvRx = nullptr;
  ZmRef<ZiIOBuf>	retained;
  Ztls::RxStream	cliFrames, srvFrames;
  unsigned		port = 0;
  bool			cancelAsync = false;
  bool			lateBind = false;
  bool			finishFirst = false, policyRefuse = false;
  bool			cancelPending = false, retryProbe = false, foreignLink = false;
  bool			stopKeyHandoff = false, replaceSigner = false;
  ZmAtomic<unsigned>	foreignCallbacks{0};
  unsigned		srvReady = 0, srvLosses = 0, srvOpened = 0, srvClosed = 0;
  unsigned		bindRefused = 0, handoffReady = 0;
  bool			cliMarker = false, fragmented = false, firstReply = false;
  bool			incumbentReply = false;
  ZmAtomic<unsigned>	staleFinishes{0};
  ZmAtomic<unsigned>	asyncStarted{0}, asyncReleased{0}, connected{0};
  State()
  {
    for (unsigned i = 0; i < PayloadSize; ++i) payload[i] = uint8_t(i * 31 + (i >> 8));
  }
  void fail()
  {
    ++errors;
    done.post();
  }
};

static int expectText(Ztls::RxStream &rx, ZuCSpan text)
{
  uint8_t bytes[4];
  if (rx.length() < text.length()) return 0;
  unsigned n = unsigned(text.length());
  if (rx.copy(0, {bytes, n}) != n || memcmp(bytes, text.data(), n)) return -1;
  rx.advance(n);
  return 1;
}

template <typename Cxn> static bool sendPending(Cxn *cxn, Zi::IOBufAllocator *alloc, ZuCSpan text)
{
  auto buf = alloc->allocBuf(cxn, unsigned(text.length()));
  memcpy(buf->data(), text.data(), text.length());
  return cxn->send(ZuMv(buf));
}

template <typename Link> void sendPayload(Link &link)
{
  auto tx = link.txStream(link.app()->txBufAllocator);
  tx << ZuSpan<const uint8_t>{link.app()->state.payload, PayloadSize} << Zi::flush();
  if (tx.failed()) {
    link.app()->state.fail();
    link.disconnect_();
  }
}

template <typename Link> int receivePayload(Link &link, Ztls::RxStream &rx, bool client)
{
  auto &state = link.app()->state;
  auto &bytes = client ? state.cliBytes : state.srvBytes;
  auto	expected = client ? state.cliRx : state.srvRx;
  auto &frames = client ? state.cliFrames : state.srvFrames;
  while (rx.length()) {
    ZmRef<ZiIOBuf> record;
    auto	   n = rx.extract([](ZuBSpan span) -> int64_t {
      return span.length();
    }, []() -> ZmRef<ZiRxQueue::Node> { return nullptr; }, record);
    if (n <= 0 || !record || record->allocator() != expected || record->registered() ||
      record->length > Ztls_RxAppCapacity ||
      record->size - record->skip - record->allocator()->tailRoom < Ztls_::RxRecordCapacity) {
      state.fail();
      return -1;
    }
    if (!client && !state.retained) state.retained = record;
    ++state.records;
    frames.push(ZmRef<ZiRxQueue::Node>{record.template ptr<ZiRxQueue::Node>()});
  }
  // Application framing deliberately spans several authenticated TLS records.
  uint64_t seen = 0;
  int64_t  consumed = frames.consume(
    [&seen](ZuSpan<uint8_t> span) -> int64_t
  {
    seen += span.length();
    return seen < PayloadSize ? 0 : span.length() - (seen - PayloadSize);
  }, [&state, &bytes](ZuSpan<uint8_t> span)
  {
    if (span.length() != PayloadSize || memcmp(span.data(), state.payload, PayloadSize))
      state.fail();
    else
      bytes = PayloadSize;
  });
  return consumed < 0 ? -1 : consumed ? 1 : 0;
}

struct Client : Ztls::Client<Client> {
  Zi::IOBufAllocator	*txBufAllocator = nullptr;
  using TxPktAlloc = Zi::IOBufBuiltinAllocator<Zi::IOBufType::TxTCP, Ztls::TxPacket, 71>;
  struct Link;
  State	&state;
  ZmRef<Link> pendingLink, incumbent;
  Link *signerPeer = nullptr;
  explicit Client(State &s) : state{s} { }
  unsigned reconnFreq() const { return state.retryProbe ? 1 : 0; }
  struct Link : ZmHeap<Link>, Ztls::CliLink<Client, Link> {
  friend inline ZuStringT<"Ztls.RxPair.CliLink"> ZmHeapID(Link *);
    using Base = Ztls::CliLink<Client, Link>;
    using Base::Base;
    void connected(Ztls::Connected)
    {
      auto app = this->app();
      if (app->incumbent.ptr() == this) {
	auto tx = this->txStream(app->txBufAllocator);
	tx << "old" << Zi::flush();
	if (tx.failed()) app->state.fail();
	return;
      }
      ++app->state.connected;
      if (app->state.replaceSigner) {
	app->state.successorReady.post();
	return;
      }
      if (!this->updateKey_0(true)) {
	this->app()->state.fail();
	return;
      }
      sendPayload(*this);
    }
    void disconnected(bool)
    {
      auto app = this->app();
      if (app->incumbent.ptr() == this) app->state.incumbentClosed.post();
      else if (app->signerPeer == this) app->state.signerPeerGone.post();
      else app->state.done.post();
    }
    void connectFailed(bool)
    {
      auto &state = this->app()->state;
      if (state.foreignLink) state.done.post();
      else state.fail();
    }
    void scheduleRetry_() {
      Base::connectFailed(true);
      Base::connectFailed(true);
      Ztc::HubTelemetry sample;
      this->app()->telemetry(sample);
      if (sample.failed != 1) this->app()->state.fail();
    }
    int process(Ztls::RxStream &rx)
    {
      auto app = this->app();
      auto &state = app->state;
      if (app->incumbent.ptr() == this) {
	int n = expectText(rx, "D");
	if (n > 0) {
	  state.incumbentReply = true;
	  this->disconnect_();
	}
	return n;
      }
      if (state.lateBind && !state.cliMarker) {
	int n = expectText(rx, "M");
	if (n <= 0) return n;
	state.cliMarker = true;
      }
      int n = receivePayload(*this, rx, true);
      if (state.cliBytes.load_() == PayloadSize) {
	if (state.replaceSigner) state.successorEchoed.post();
	if (state.retryProbe) state.retryReady.post();
	else this->disconnect_();
      }
      return n;
    }
  };
  void connectedPending(Link::Cxn *cxn)
  {
    Ztc::HubTelemetry counters;
    telemetry(counters);
    if (!counters.nCxns || counters.nPendingCxns != 1) state.fail();
    if (state.cancelPending) {
      state.pendingReady.post();
      return;
    }
    if (!sendPending(cxn, txBufAllocator, "l")) state.fail();
  }
  int processPending(Link::Cxn *cxn, Ztls::RxStream &rx)
  {
    if (!state.firstReply) {
      int n = expectText(rx, "P");
      if (n <= 0) return n;
      state.firstReply = true;
      return sendPending(cxn, txBufAllocator, "nk!") ? 1 : -1;
    }
    int n = expectText(rx, "R");
    if (n <= 0) return n;
    return cxn->bind_(pendingLink) ? 1 : -1;
  }
  void disconnectedPending(Link::Cxn *, bool)
  {
    if (state.finishFirst || state.cancelPending) state.done.post();
  }
};

struct Server : Ztls::Server<Server> {
  using Base = Ztls::Server<Server>;
  Zi::IOBufAllocator	*txBufAllocator = nullptr;
  using TxPktAlloc = Zi::IOBufBuiltinAllocator<Zi::IOBufType::TxTCP, Ztls::TxPacket, 71>;
  State	&state;
  struct Link : ZmHeap<Link>, Ztls::SrvLink<Server, Link> {
  friend inline ZuStringT<"Ztls.RxPair.SrvLink"> ZmHeapID(Link *);
    using Base = Ztls::SrvLink<Server, Link>;
    using Base::Base;
    void connected(Ztls::Connected)
    {
      auto app = this->app();
      if (app->state.foreignLink) {
	++app->state.foreignCallbacks;
	return;
      }
      if (!app->state.lateBind) return;
      if (app->oldCxn == this->cxn()) {
	app->state.incumbentReady.post();
	return;
      }
      if (app->boundCxn != this->cxn()) app->state.fail();
      ++app->state.srvReady;
      if (app->b.ptr() != this) return;
      auto tx = this->txStream(app->txBufAllocator);
      tx << "M" << Zi::flush();
      if (tx.failed() || !this->cxn()->bind_(app->a)) app->state.fail();
    }
    void disconnected(bool)
    {
      auto &state = this->app()->state;
      if (state.foreignLink) ++state.foreignCallbacks;
      else state.done.post();
    }
    void bindingRejected_(Cxn *) { ++this->app()->state.foreignCallbacks; }
    bool bindAllowed_(Cxn *candidate, bool attaching)
    {
      auto app = this->app();
      if (!attaching || !app->state.policyRefuse || app->b.ptr() != this) return true;
      auto alpn = Ztls_::negotiatedProtocol(candidate);
      return alpn && ZuCSpan{alpn} == "admit";
    }
    void bindingLost(Cxn *origin, bool peer, bool replacing)
    {
      auto &state = this->app()->state;
      if (state.lateBind) {
	++state.srvLosses;
	if (origin == this->app()->oldCxn.ptr() || origin->up()) return;
      }
      Base::bindingLost(origin, peer, replacing);
    }
    int process(Ztls::RxStream &rx)
    {
      auto app = this->app();
      if (app->state.foreignLink) {
	++app->state.foreignCallbacks;
	return -1;
      }
      if (app->state.lateBind && app->state.srvReady == 1) {
	int n = expectText(rx, "!");
	if (n <= 0) return n;
	auto cxn = this->cxn();
	auto stale = this->txStream(app->txBufAllocator);
	app->txRun([app] { app->state.txGate.wait(); });
	ZuGuard release{[app] { app->state.txGate.post(); }};
	if (!cxn->bind_(this)) return -1;
	if (app->state.policyRefuse) {
	  bool queued = cxn->bind_(app->b, [app](bool accepted) {
	    if (accepted) app->state.fail();
	    else ++app->state.bindRefused;
	  });
	  if (queued || this->cxn() != cxn || !cxn->up()) return -1;
	  this->disconnect_();
	  return 1;
	}
	if (app->state.finishFirst) {
	  if (!stale.flush(true) || !cxn->bind_(app->b, [app](bool accepted) {
		if (accepted) app->state.fail();
		else ++app->state.bindRefused;
	      })) return -1;
	} else {
	  if (!cxn->bind_(app->b)) return -1;
	  stale.flush(true);
	}
	return 1;
      }
      int n = receivePayload(*this, rx, false);
      if (this->app()->state.srvBytes.load_() == PayloadSize) sendPayload(*this);
      return n;
    }
  };
  ZmRef<Link> a, b, foreignTarget;
  ZmRef<Link::Cxn> boundCxn, oldCxn;
  Link::Cxn *handoffCxn = nullptr;
  bool handoffHeld = false;

  template <typename Fn> void txRun(Fn &&fn)
  {
    if (state.stopKeyHandoff && rxInvoked() && handoffCxn) {
      // Hold the receive owner's first job after preparing the Tx keys.
      if (!handoffHeld && handoffCxn->txHandedOff && !handoffCxn->ready()) {
	handoffHeld = true;
	Base::txRun([this, fn = ZuFwd<Fn>(fn)]() mutable {
	  state.handoffEntered.post();
	  state.txGate.wait();
	  fn();
	});
	return;
      }
      if (handoffHeld && !running()) state.handoffStopQueued.post();
    }
    Base::txRun(ZuFwd<Fn>(fn));
  }
  // Software OpenSSL keys may finish inside ASYNC_start_job. This signer
  // deliberately suspends once on an fd, then delegates the actual signature
  // to the configured key callback, making owner resume/teardown observable.
  struct SignJob : ZmHeap<SignJob> {
  friend inline ZuStringT<"Ztls.RxPair.SignJob"> ZmHeapID(SignJob *);
    State			*state;
    Ztls_::SignCertificate	*original;
    int				fd[2];
    ZuDerive(
      Input,
      (ZtBuiltin<ZtArray<uint8_t, ZtArrayHeapID<"Ztls.RxPair.SignInput">>, Ztls_SignInputSize>));
    Input			input;
    Ztls_::SignatureAlgorithms	algorithms;
    SignJob(
      State *state_, Ztls_::SignCertificate *original_, Ztls_::Bytes bytes,
      ZuSpan<const uint16_t> algs)
    :
      state{state_}, original{original_}, fd{-1, -1}
    {
      input.append(bytes.data(), bytes.length());
      algorithms.append(algs.data(), algs.length());
    }
    ~SignJob()
    {
      if (fd[0] >= 0) ::close(fd[0]);
      if (fd[1] >= 0) ::close(fd[1]);
      ++state->asyncReleased;
    }
  };
  struct Sign : Ztls_::SignCertificate {
    Server			*owner = nullptr;
    Ztls_::SignCertificate	*original = nullptr;
    int call(
      Ztls::Cxn *tls, bool allowAsync, uint16_t *algorithm, Ztls_::Buffer *output,
      Ztls_::Bytes input, ZuSpan<const uint16_t> algorithms) override
    {
      auto self = this;
      if (!allowAsync) return Ztls_ErrorLibrary;
      SignJob *job = nullptr;
      try {
	job = new SignJob{&self->owner->state, self->original, input, algorithms};
      } catch (...) {
	return Ztls_ErrorNoMemory;
      }
      if (pipe(job->fd)) {
	delete job;
	return Ztls_ErrorLibrary;
      }
      tls->signatureFd = job->fd[0];
      tls->signatureRetire = [job]()
      {
	delete job;
	return true;
      };
      tls->signatureResume = [tls, job](Ztls_::Buffer *output, uint16_t *algorithm)
      {
	auto original = job->original;
	int  n = original->call(tls, false, algorithm, output, job->input, job->algorithms);
	tls->retireSignature();
	return n;
      };
      ++self->owner->state.asyncStarted;
      if (self->owner->state.cancelAsync) {
	self->owner->state.cancelAsync = false;
	auto cxn = static_cast<Link::Cxn *>(*Ztls_::dataPtr(tls));
	// Queue close after the suspended operation returns to its owner.
	self->owner->rxRun([cxn = ZmRef(cxn)] { cxn->disconnect_(); });
      }
      uint8_t ready = 1;
      if (::write(job->fd[1], &ready, 1) != 1) return Ztls_ErrorLibrary;
      return Ztls_ErrorAsyncOperation;
    }
  } sign;

  int processPending(Link::Cxn *cxn, Ztls::RxStream &rx)
  {
    Ztc::HubTelemetry counters;
    telemetry(counters);
    if (!counters.nCxns || counters.nPendingCxns != 1) return -1;
    if (rx.span().data()[0] == 'o') {
      int n = expectText(rx, "old");
      if (n <= 0) return n;
      oldCxn = cxn;
      return cxn->bind_(b) ? 1 : -1;
    }
    int n = expectText(rx, "lnk");
    if (!n && !state.fragmented) {
      state.fragmented = true;
      if (!sendPending(cxn, txBufAllocator, "P")) return -1;
    }
    if (n <= 0) return n;
    boundCxn = cxn;
    if (!sendPending(cxn, txBufAllocator, "R")) return -1;
    return cxn->bind_(a) ? 1 : -1;
  }
  int selectALPN(Ztls::Cxn *tls, ZuSpan<const Ztls_::Bytes> offers) const
  {
    if (state.policyRefuse && state.srvOpened == 2) {
      for (auto offer : offers)
	if (ZuCSpan{offer} == "refuse") return Ztls_::negotiatedProtocol(tls, ZuCSpan{offer});
    }
    return Base::selectALPN(tls, offers);
  }
  void physicalConnected(Link::Cxn *cxn)
  {
    ++state.srvOpened;
    if (state.stopKeyHandoff) handoffCxn = cxn;
  }
  void connectedPending(Link::Cxn *)
  {
    if (state.stopKeyHandoff) ++state.handoffReady;
  }
  void physicalDisconnected(Link::Cxn *cxn)
  {
    ++state.srvClosed;
    if (state.foreignLink) state.done.post();
    if (state.stopKeyHandoff) {
      if (cxn != handoffCxn || cxn->rxActive || cxn->txTraffic.aead)
	state.fail();
      handoffCxn = nullptr;
    }
  }
  void disconnectedPending(Link::Cxn *, bool)
  {
    if (state.cancelPending) state.done.post();
  }
  explicit Server(State &s) : state{s} { }
  void signer(Ztls::SignCert *sign) { ctx()->signCertificate = Ztls::signCertHook(sign); }
  void observeAsync()
  {
    sign.owner = this;
    sign.original = this->ctx()->signCertificate;
    this->ctx()->signCertificate = &sign;
  }
  ZiIP localIP() const { return ZiIP{"127.0.0.1"}; }
  unsigned localPort() const { return 0; }
  Link::Cxn *accepted(const ZiCxnInfo &info)
  {
    if (foreignTarget) return new Link::Cxn{this, info, foreignTarget.ptr()};
    if (state.replaceSigner) return new Link::Cxn{this, info, a.ptr()};
    if (state.lateBind) return new Link::Cxn{this, info};
    return new Link::Cxn{this, info, ownLink(ZmRef{new Link{this}})};
  }
  void listening(const ZiListenInfo &info)
  {
    state.port = info.port;
    state.listening.post();
  }
  void listenFailed(bool)
  {
    state.fail();
    state.listening.post();
  }
};

#if ZtlsOpenSSLHaveAsync
// Use a test RSA method to pause inside the EVP_DigestSignFinal invoked by
// the production OpenSSL signer. Each pause publishes a different read fd.
struct NativePauses {
  ZmSemaphore		paused, allowRegistration, rxProgress, stopped, retired;
  ZmAtomic<unsigned>	released{0}, signatures{0};
  bool			pauseFirstOnly = false;
  int		     pipes[2][2]{
    {-1, -1},
    {-1, -1}
  };
  RSA_METHOD		*method = nullptr;
  Ztls::SignCert	*sign = nullptr;

  static int index()
  {
    static int value = RSA_get_ex_new_index(0, nullptr, nullptr, nullptr, nullptr);
    return value;
  }

  static int encrypt(int len, const unsigned char *from, unsigned char *to, RSA *rsa, int padding)
  {
    auto self = static_cast<NativePauses *>(RSA_get_ex_data(rsa, index()));
    auto job = ASYNC_get_current_job();
    if (!job || !self) return -1;
    if (self->pauseFirstOnly && self->signatures.xchAdd(1))
      return RSA_meth_get_priv_enc(RSA_PKCS1_OpenSSL())(len, from, to, rsa, padding);
    auto ctx = ASYNC_get_wait_ctx(job);
    for (unsigned i = 0; i < 2; ++i) {
      auto &pair = self->pipes[i];
      if (!ASYNC_WAIT_CTX_set_wait_fd(
	    ctx, &pair, pair[0], self, [](ASYNC_WAIT_CTX *, const void *, int, void *data)
      {
	auto self = static_cast<NativePauses *>(data);
	++self->released;
	self->retired.post();
      }))
	return -1;
      self->paused.post();
      if (!ASYNC_pause_job()) return -1;
      uint8_t ready;
      if (::read(pair[0], &ready, 1) != 1) return -1;
      if (!i && !ASYNC_WAIT_CTX_clear_fd(ctx, &pair)) return -1;
    }
    return RSA_meth_get_priv_enc(RSA_PKCS1_OpenSSL())(len, from, to, rsa, padding);
  }

  bool init(const char *path, Server &server)
  {
    for (auto &pair : pipes)
      if (::pipe2(pair, O_CLOEXEC | O_NONBLOCK)) return false;
    auto pem = BIO_new_file(path, "r");
    if (!pem) return false;
    auto rsa = PEM_read_bio_RSAPrivateKey(pem, nullptr, nullptr, nullptr);
    BIO_free(pem);
    if (!rsa) return false;
    ZuGuard freeRSA{[rsa]() { RSA_free(rsa); }};
    method = RSA_meth_dup(RSA_PKCS1_OpenSSL());
    if (!method || !RSA_meth_set_priv_enc(method, encrypt) || !RSA_set_method(rsa, method) ||
      !RSA_set_ex_data(rsa, index(), this))
      return false;
    Ztls::PK::Key key;
    key.reset(EVP_PKEY_new());
    if (!key.get() || !EVP_PKEY_set1_RSA(key.get(), rsa)) return false;
    sign = Ztls::signCertNew(key);
    if (!sign || !Ztls::signCertAsync(sign, true)) return false;
    server.signer(sign);
    return true;
  }
  ~NativePauses()
  {
    Ztls::signCertFree(sign);
    RSA_meth_free(method);
    for (auto &pair : pipes)
      for (auto fd : pair)
	if (fd >= 0) ::close(fd);
  }
  void signal(unsigned i)
  {
    uint8_t ready = 1;
    ZuCheckRT(::write(pipes[i][1], &ready, 1) == 1);
  }
};

static void replaceDuringSignature(
  Client &client, Server &server, Client::Link *first, NativePauses &native)
{
  auto &state = server.state;
  ZmRef<Client::Link> successor =
    new Client::Link{&client, Ztls::Host{"127.0.0.1"}, uint16_t(state.port)};
  client.signerPeer = first;
  first->connect("127.0.0.1", state.port);
  ZuCheckRT(!native.paused.timedwait(Zm::now(Timeout)));
  successor->connect("127.0.0.1", state.port);
  ZuCheckRT(!state.signerPeerGone.timedwait(Zm::now(Timeout)));
  bool ready = !state.successorReady.timedwait(Zm::now(Timeout));
  ZuCheckRT(ready && state.connected.load_() == 1 && !native.released.load_());
  native.signal(0);
  ZuCheckRT(!native.paused.timedwait(Zm::now(Timeout)));
  native.signal(1);
  ZuCheckRT(!native.retired.timedwait(Zm::now(Timeout)));
  if (ready) {
    client.rxRun([successor] { sendPayload(*successor); });
    ZuCheckRT(!state.successorEchoed.timedwait(Zm::now(Timeout)));
  }
  successor->disconnect();
  ZuCheckRT(client.stop());
  ZuCheckRT(server.stop());
  ZuCheckRT(state.srvOpened == 2 && state.srvClosed == 2);
  ZuCheckRT(native.signatures.load_() == 2 && native.released.load_() == 1);
  ZuCheckRT(!state.errors.load_() && state.cliBytes.load_() == PayloadSize &&
    state.srvBytes.load_() == PayloadSize);
  client.signerPeer = nullptr;
  server.a = nullptr;
}
#endif

enum {
  Synchronous, NativeAsync, PausedAsync, CancelAsync, RetireNative, LateBind, FinishFirst,
  CancelPending, StopPending, StopKeyHandoff, PolicyRefuse, RetryBind, ForeignLink, ReplaceSigner
};

void workingPair(bool separateOwner, unsigned signing = Synchronous)
{
  bool stopPending = signing == StopPending;
  bool stopKeyHandoff = signing == StopKeyHandoff;
  bool policyRefuse = signing == PolicyRefuse;
  bool retryProbe = signing == RetryBind;
  bool late = signing == LateBind || signing == FinishFirst || signing == CancelPending ||
    stopPending || stopKeyHandoff || policyRefuse || retryProbe;
  bool async = signing != Synchronous && !late && signing != ForeignLink;
  bool mocked = signing == PausedAsync || signing == CancelAsync;
  bool cancel = signing == CancelAsync;
  ZuTestScopeRT(workingPair);
  ZtlsPacketCert cert;
  bool		 ready = cert.init();
  ZuCheckRT(ready);
  if (!ready) return;
  State state;
  inputStats = &state.input;
  state.cancelAsync = cancel;
  state.lateBind = late;
  state.finishFirst = signing == FinishFirst || policyRefuse;
  state.policyRefuse = policyRefuse;
  state.retryProbe = retryProbe;
  state.foreignLink = signing == ForeignLink;
  state.cancelPending = signing == CancelPending || stopPending || stopKeyHandoff;
  state.stopKeyHandoff = stopKeyHandoff;
  state.replaceSigner = signing == ReplaceSigner;
  ZiMultiplex mx{ZiMxParams{}
      .scheduler(
	[](auto &s)
  {
    s.nThreads(5).thread(1, [](auto &t) {
      t.isolated(1);
    }).thread(2, [](auto &t) {
      t.isolated(1);
    }).thread(3, [](auto &t) {
      t.isolated(1);
    }).thread(4, [](auto &t) {
      t.isolated(1);
    }).thread(5, [](auto &t) { t.isolated(1); });
  })
      .rxThread(1)
      .txThread(2)};
  Client      client{state};
  Server      server{state};
  Server      foreign{state};
  if (state.foreignLink) server.foreignTarget = new Server::Link{&foreign};
  state.cliRx = Client::Link::rxAllocator(&mx);
  state.srvRx = Server::Link::rxAllocator(&mx);
  auto cliInput = mx.allocator<
    Zi::IOBufType::Rx, Input, 23, ZiIOBuf_DefltAlign, ZuStringT<"Ztls.RxPair.Cli">>();
  auto srvInput = mx.allocator<
    Zi::IOBufType::Rx, Input, 97, ZiIOBuf_DefltAlign, ZuStringT<"Ztls.RxPair.Srv">>();
  auto		     owner = separateOwner ? "3" : "1";
  client.txBufAllocator = Ztls::allocator<Ztls::TxBufAlloc<>>(&mx);
  server.txBufAllocator = Ztls::allocator<Ztls::TxBufAlloc<>>(&mx);
  Ztls::ClientParams cliParams{&mx, owner, stopKeyHandoff ? "5" : "4"};
  cliParams.rxAllocator(state.cliRx)
    .rxPktAllocator(cliInput)
    .caPath(cert.cert.cspan());
  Ztls::ServerParams srvParams{&mx, owner, "4"};
  srvParams.rxAllocator(state.srvRx)
    .rxPktAllocator(srvInput)
    .certPath(cert.cert.cspan())
    .keyPath(cert.key.cspan());
  if (stopKeyHandoff) srvParams.pendingTimeout(0);
  if (policyRefuse) {
    ZuCSpan protocols[]{"admit", "refuse"};
    cliParams.alpn(protocols);
    srvParams.alpn(protocols);
  }
  if (async) srvParams.asyncThread("5");
  bool cliInit = client.init(ZuMv(cliParams)), srvInit = server.init(ZuMv(srvParams));
  ZuCheckRT(cliInit && srvInit);
  if (!cliInit || !srvInit) return;
  if (mocked) server.observeAsync();
#if ZtlsOpenSSLHaveAsync
  NativePauses native;
  if (signing == RetireNative || state.replaceSigner) {
    native.pauseFirstOnly = state.replaceSigner;
    bool installed = native.init(cert.key.data(), server);
    ZuCheckRT(installed);
    if (!installed) return;
  }
#endif
  bool started = mx.start();
  ZuCheckRT(started);
  if (!started) return;
  if (late && !state.cancelPending) {
    server.a = new Server::Link{&server};
    server.b = new Server::Link{&server};
    client.incumbent = new Client::Link{&client};
    server.a->txErrorFn([&state](ZeException &) { ++state.staleFinishes; return true; });
  }
  if (state.replaceSigner) server.a = new Server::Link{&server};
  for (unsigned pass = 0; pass < (cancel ? 2U : 1U); ++pass) {
    bool cliStarted = client.start(), srvStarted = server.start();
    bool serverStopped = false;
    ZuCheckRT(cliStarted && srvStarted);
    if (cliStarted && srvStarted) {
      state.port = 0;
      server.listen();
      bool listening = !state.listening.timedwait(Zm::now(Timeout));
      ZuCheckRT(listening && state.port);
      if (listening && state.port) {
	// Each of the at most two passes exercises a fresh connection lifetime.
	ZmRef<Client::Link> link = new Client::Link{ // @z{suppress: allocation_in_loop}
	  &client, Ztls::Host{"127.0.0.1"}, uint16_t(state.port)};
#if ZtlsOpenSSLHaveAsync
	if (state.replaceSigner) {
	  replaceDuringSignature(client, server, link, native);
	  client.final();
	  server.final();
	  ZuCheckRT(mx.stop());
	  state.retained = nullptr;
	  ZuCheckRT(state.input.acquired.load_() == state.input.released.load_() &&
	    !state.input.errors.load_());
	  inputStats = nullptr;
	  return;
	}
	if (signing == RetireNative) {
	  mx.run([&native]() { native.allowRegistration.wait(); }, 5);
	  link->connect("127.0.0.1", state.port);
	  ZuCheckRT(!native.paused.timedwait(Zm::now(Timeout)));
	  server.stop([&state, &native](bool ok)
	  {
	    if (!ok) ++state.errors;
	    native.stopped.post();
	  });
	  ZuCheckRT(!state.done.timedwait(Zm::now(Timeout)));
	  native.allowRegistration.post();
	  native.signal(0);
	  ZuCheckRT(!native.paused.timedwait(Zm::now(Timeout)));
	  server.rxRun([&native]() { native.rxProgress.post(); });
	  ZuCheckRT(!native.rxProgress.timedwait(Zm::now(Timeout)));
	  ZuCheckRT(native.stopped.trywait() != 0 && !native.released.load_());
	  native.signal(1);
	  ZuCheckRT(!native.stopped.timedwait(Zm::now(Timeout)));
	  ZuCheckRT(native.released.load_() == 1 && !state.errors.load_());
	  ZuCheckRT(!state.done.timedwait(Zm::now(Timeout)));
	  ZuCheckRT(client.stop());
	  client.final();
	  server.final();
	  ZuCheckRT(mx.stop());
	  inputStats = nullptr;
	  return;
	}
#endif
	if (late) {
	  if (client.incumbent) {
	    client.incumbent->connect("127.0.0.1", state.port);
	    ZuCheckRT(!state.incumbentReady.timedwait(Zm::now(Timeout)));
	  }
	  client.pendingLink = link;
	  if (retryProbe) client.rxRun([link] { link->scheduleRetry_(); });
	  client.connectPending("127.0.0.1", ZiIP{"127.0.0.1"}, state.port);
	  if (stopKeyHandoff) {
	    bool held = !state.handoffEntered.timedwait(Zm::now(Timeout));
	    ZuCheckRT(held);
	    server.stop([&state](bool ok) {
	      if (!ok) state.fail();
	      state.handoffStopped.post();
	    });
	    if (held) {
	      ZuCheckRT(!state.handoffStopQueued.timedwait(Zm::now(Timeout)));
	      ZuCheckRT(state.handoffStopped.trywait() != 0);
	    }
	    state.txGate.post();
	    serverStopped = !state.handoffStopped.timedwait(Zm::now(Timeout));
	    ZuCheckRT(serverStopped && !state.handoffReady);
	  } else if (state.cancelPending) {
	    ZuCheckRT(!state.pendingReady.timedwait(Zm::now(Timeout)));
	    if (stopPending) {
	      serverStopped = server.stop();
	      ZuCheckRT(serverStopped);
	    } else {
	      client.cancelPending();
	    }
	  }
	} else {
	  link->connect("127.0.0.1", state.port);
	}
	if (retryProbe) {
	  ZuCheckRT(!state.retryReady.timedwait(Zm::now(Timeout)));
	  Ztc::HubTelemetry sample;
	  client.telemetry(sample);
	  ZuCheckRT(!sample.failed && sample.up);
	  ZmScheduler::Timer fence;
	  ZmBlock<>{}([&mx, &client, &fence](auto wake) {
	    mx.add(
	      &fence, Zm::now(2), ZmScheduler::Update,
	      [wake = ZuMv(wake)](auto &&arm) mutable { return arm(ZuMv(wake)); },
	      client.rxThread());
	  });
	  link->disconnect();
	}
	ZuCheckRT(!state.done.timedwait(Zm::now(Timeout)));
	ZuCheckRT(!state.done.timedwait(Zm::now(Timeout)));
	if (state.finishFirst) {
	  bool preserved = ZmBlock<bool>{}([&server](auto done) {
	    server.rxRun([&server, done = ZuMv(done)]() mutable {
	      auto cxn = server.b->cxn();
	      if (!cxn || cxn != server.oldCxn.ptr() || !cxn->up()) {
		done(false);
		return;
	      }
	      auto tx = server.b->txStream(server.txBufAllocator);
	      tx << "D" << Zi::flush();
	      done(!tx.failed());
	    });
	  });
	  ZuCheckRT(preserved);
	}
	if (client.incumbent) ZuCheckRT(!state.incumbentClosed.timedwait(Zm::now(Timeout)));
	ZuCheckRT(!state.errors.load_());
	if (cancel && !pass) {
	  ZuCheckRT(state.asyncStarted.load_() && !state.connected.load_());
	  ZuCheckRT(!state.cliBytes.load_() && !state.srvBytes.load_());
	} else if (state.finishFirst || state.cancelPending || state.foreignLink) {
	  ZuCheckRT(!state.cliBytes.load_() && !state.srvBytes.load_());
	} else {
	  ZuCheckRT(
	    state.cliBytes.load_() == PayloadSize && state.srvBytes.load_() == PayloadSize);
	  ZuCheckRT(state.records.load_() >= 6);
	  Ztc::LinkTelemetry sample;
	  link->telemetry(sample);
	  ZuCheckRT(sample.trafficMeasured && sample.txCalls && sample.txBytes == PayloadSize);
	  ZuCheckRT(sample.rxCalls &&
	    sample.rxBytes == PayloadSize + unsigned(state.cliMarker));
	}
      }
      server.stopListening();
    }
    if (cliStarted) ZuCheckRT(client.stop());
    if (srvStarted && !serverStopped) ZuCheckRT(server.stop());
  }
  if (state.replaceSigner) server.a = nullptr;
  if (state.foreignLink) {
    ZuCheckRT(!state.foreignCallbacks.load_() && !server.foreignTarget->cxn());
    ZuCheckRT(state.srvOpened == 1 && state.srvClosed == 1);
    server.foreignTarget = nullptr;
  }
  if (mocked) ZuCheckRT(state.asyncStarted.load_() >= (cancel ? 2U : 1U));
  if (late) {
    Ztc::HubTelemetry cliCounters, srvCounters;
    client.telemetry(cliCounters);
    server.telemetry(srvCounters);
    ZuCheckRT(!cliCounters.nCxns && !cliCounters.nPendingCxns);
    ZuCheckRT(!srvCounters.nCxns && !srvCounters.nPendingCxns);
    if (state.cancelPending) {
      ZuCheckRT(!state.srvReady && !state.srvLosses && !server.boundCxn);
    } else if (state.finishFirst) {
      ZuCheckRT(state.fragmented && server.boundCxn);
      ZuCheckRT(state.bindRefused == 1 && state.srvReady == 1 && state.srvLosses == 2);
      ZuCheckRT(state.incumbentReply);
      ZuCheckRT(!state.staleFinishes.load_());
    } else {
      ZuCheckRT(state.fragmented && server.boundCxn);
      ZuCheckRT(state.cliMarker && state.srvReady == 3 && state.srvLosses == 4);
      ZuCheckRT(state.staleFinishes.load_() == 1);
    }
    auto expected = state.cancelPending ? 1U : 2U;
    ZuCheckRT(state.srvOpened == expected && state.srvClosed == expected);
    server.boundCxn = nullptr;
    server.oldCxn = nullptr;
    server.a = server.b = nullptr;
    client.pendingLink = nullptr;
    client.incumbent = nullptr;
  }
  client.final();
  server.final();
  ZuCheckRT(mx.stop());
  ZuCheckRT(state.asyncStarted.load_() == state.asyncReleased.load_());
  if (!state.finishFirst && !state.cancelPending && !state.foreignLink)
    ZuCheckRT(state.retained && state.retained->allocator() == state.srvRx);
  if (state.retained)
    ZuCheckRT(!memcmp(state.retained->data(), state.payload, state.retained->length));
  state.retained = nullptr;
  if (!state.foreignLink) ZuCheckRT(state.input.acquired.load_() > 6);
  ZuCheckRT(!state.input.errors.load_());
  ZuCheckRT(state.input.acquired.load_() == state.input.released.load_());
  ZuCheckRT(
    cliInput->capacity() < Ztls_RxAppCapacity && srvInput->capacity() < Ztls_RxAppCapacity);
  inputStats = nullptr;
}

} // namespace ztlsrxpackettest_

int main(int argc, char **argv)
{
  ZuTestUtil::parse(argc, argv);
  ZuTestMain();
  ZuTestCall(ztlsrxpackettest_::workingPair, false);
  ZuTestCall(ztlsrxpackettest_::workingPair, true);
  ZuTestCall(ztlsrxpackettest_::workingPair, true, ztlsrxpackettest_::LateBind);
  ZuTestCall(ztlsrxpackettest_::workingPair, true, ztlsrxpackettest_::FinishFirst);
  ZuTestCall(ztlsrxpackettest_::workingPair, true, ztlsrxpackettest_::CancelPending);
  ZuTestCall(ztlsrxpackettest_::workingPair, true, ztlsrxpackettest_::StopPending);
  ZuTestCall(ztlsrxpackettest_::workingPair, true, ztlsrxpackettest_::StopKeyHandoff);
  ZuTestCall(ztlsrxpackettest_::workingPair, true, ztlsrxpackettest_::PolicyRefuse);
  ZuTestCall(ztlsrxpackettest_::workingPair, true, ztlsrxpackettest_::RetryBind);
  ZuTestCall(ztlsrxpackettest_::workingPair, true, ztlsrxpackettest_::ForeignLink);
#if defined(ZtlsOpenSSLHaveAsync) && ZtlsOpenSSLHaveAsync
  using namespace ztlsrxpackettest_;
  ZuTestCall(workingPair, true, NativeAsync);
  ZuTestCall(workingPair, false, PausedAsync);
  ZuTestCall(workingPair, true, PausedAsync);
  ZuTestCall(workingPair, true, CancelAsync);
  ZuTestCall(workingPair, true, RetireNative);
  ZuTestCall(workingPair, true, ReplaceSigner);
#endif
}
