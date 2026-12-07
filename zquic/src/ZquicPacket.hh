//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z QUIC packet codec

#ifndef ZquicPacket_HH
#define ZquicPacket_HH

#ifndef Zquic_HH
#error "include zof/Zquic.hh before this header"
#endif

#include <string.h>

#include <limits.h>

#include <zof/ZuArray.hh>
#include <zof/ZuDerive.hh>
#include <zof/ZuHash.hh>
#include <zof/ZuSpan.hh>

#include <zof/ZtEnum.hh>
#include <zof/ZtlsEngine.hh>

namespace Zquic {

namespace VarInt {
  ZquicAPI unsigned length(uint64_t);
  ZquicAPI int encode(uint8_t *, unsigned, uint64_t);
  ZquicAPI int put(uint8_t *, unsigned, uint64_t, unsigned &);
  ZquicAPI int decode(ZuBSpan, uint64_t &, unsigned &);
}

class PktWriter {
public:
  PktWriter(uint8_t *data, unsigned length) : m_data{data}, m_length{length} { }

  unsigned offset() const { return m_offset; }
  unsigned avail() const {
    return m_offset <= m_length ? m_length - m_offset : 0;
  }
  uint8_t *data() const { return m_data; }
  uint8_t *ptr() const { return m_data + m_offset; }
  bool ok() const { return m_ok; }
  int finish() const { return m_ok ? int(m_offset) : -1; }

  bool put(uint8_t v) {
    if (!m_ok || !avail()) return fail_();
    m_data[m_offset++] = v;
    return true;
  }
  bool put(ZuBSpan data) {
    if (!m_ok || data.length() > avail()) return fail_();
    unsigned n = data.length();
    if (n) memcpy(m_data + m_offset, data.data(), n);
    m_offset += n;
    return true;
  }
  bool put16(uint16_t v) {
    return put(uint8_t(v >> 8)) && put(uint8_t(v));
  }
  bool put32(uint32_t v) {
    return put(uint8_t(v >> 24)) && put(uint8_t(v >> 16)) &&
      put(uint8_t(v >> 8)) && put(uint8_t(v));
  }
  bool putVar(uint64_t v) {
    if (!m_ok) return false;
    int n = VarInt::encode(m_data + m_offset, avail(), v);
    if (n < 0) return fail_();
    m_offset += unsigned(n);
    return true;
  }
  uint8_t *reserve(unsigned n) {
    if (!m_ok || n > avail()) {
      fail_();
      return nullptr;
    }
    auto ptr = m_data + m_offset;
    m_offset += n;
    return ptr;
  }

private:
  bool fail_() {
    m_ok = false;
    return false;
  }

  uint8_t	*m_data = nullptr;
  unsigned	m_length = 0;
  unsigned	m_offset = 0;
  bool		m_ok = true;
};

enum { CxnIDMax = 20 };
using CxnID = ZuBArray<CxnIDMax>;

struct Vantage {
  ZtEnum(ZquicAPI, Vantage, int8_t, Unknown, Client, Server);
  ZtEnumMap(ZquicAPI, Vantage, JSON, "unknown", "client", "server");
};

struct LinkInfo {
  Vantage::T	vantage = Vantage::Unknown;
  CxnID		origDCID;
  CxnID		groupID;
  CxnID		dcid;
  CxnID		scid;

  bool operator !() const {
    return !origDCID && !groupID &&
      !dcid && !scid;
  }
  ZuOpBool
};

struct ZquicAPI PktNumber {
  static unsigned encodedLength(uint64_t pn, uint64_t largestAckd);
  static int encode(uint8_t *, unsigned, uint64_t pn, unsigned length);
  static uint64_t decode(uint64_t largestPN, uint64_t truncated, unsigned bits);
};

struct LongHdr {
  PktType::T	type = PktType::Initial;
  uint32_t	version = Version1;
  CxnID		dcid;
  CxnID		scid;
  uint64_t	tokenLength = 0;
  uint64_t	length = 0;
  unsigned	tokenOffset = 0;
  unsigned	pnLength = 0;
  unsigned	pnOffset = 0;
  unsigned	payloadOffset = 0;
};

struct RetryPkt {
  LongHdr	header;
  ZuBSpan	token;
  ZuBSpan	integrityTag;
};

struct ShortHdr {
  CxnID	dcid;
  unsigned	pnLength = 0;
  unsigned	pnOffset = 0;
  bool		keyPhase = false;
};

struct ZquicAPI Pkt {
  static bool isLong(ZuBSpan);
  static bool isVerNeg(ZuBSpan);
  static int parseLong(ZuBSpan, LongHdr &);
  static int parseRetry(ZuBSpan, RetryPkt &);
  static int retryIntegrityTag(
    uint8_t *, unsigned, ZuBSpan retryWithoutTag,
    const CxnID &origDCID);
  static bool validateRetryIntegrity(ZuBSpan, const CxnID &origDCID);
  static int parseShort(ZuBSpan, unsigned cidLen, ShortHdr &);
  static int parseVerNeg(
    ZuBSpan, uint32_t *, unsigned capacity, unsigned &nVersions);
  static int longHdrLen(
    PktType::T, const CxnID &, const CxnID &,
    uint64_t payloadLength, unsigned pnLength, ZuBSpan token = {});
  static int initialHdrLen(
    const CxnID &, const CxnID &, uint64_t payloadLength,
    unsigned pnLength);
  static int initialHdrLen(
    const CxnID &, const CxnID &, ZuBSpan token,
    uint64_t payloadLength, unsigned pnLength);
  static int handshakeHdrLen(
    const CxnID &, const CxnID &, uint64_t payloadLength,
    unsigned pnLength);
  static int shortHdrLen(const CxnID &, unsigned pnLength);
  static int writeLong(
    uint8_t *, unsigned, PktType::T,
    const CxnID &, const CxnID &,
    uint64_t payloadLength, unsigned pnLength, ZuBSpan token = {});
  static int writeInitial(
    uint8_t *, unsigned, const CxnID &, const CxnID &,
    uint64_t payloadLength, unsigned pnLength);
  static int writeInitial(
    uint8_t *, unsigned, const CxnID &, const CxnID &,
    ZuBSpan token, uint64_t payloadLength, unsigned pnLength);
  static int writeHandshake(
    uint8_t *, unsigned, const CxnID &, const CxnID &,
    uint64_t payloadLength, unsigned pnLength);
  static int writeRetry(
    uint8_t *, unsigned, const CxnID &, const CxnID &,
    ZuBSpan token, ZuBSpan retryIntegrityTag = {});
  static int writeRetryAuth(
    uint8_t *, unsigned, const CxnID &, const CxnID &,
    ZuBSpan token, const CxnID &origDCID);
  static int writeShort(
    uint8_t *, unsigned, const CxnID &, uint64_t pn, unsigned pnLength,
    bool keyPhase = false);
  static int writeVerNeg(
    uint8_t *, unsigned, const CxnID &, const CxnID &,
    const uint32_t *, unsigned);
};

// Vectored packet protection retains this source until the final ciphertext is
// written, so padding needs stable process-lifetime backing storage.
inline const ZuBArray<BufSize> PktBuildZeroPad =
  fixedArray<uint8_t, BufSize>();
// Scratch holds locally encoded ACK/control and frame prefixes only. It is
// sized for the current ACK_ECN encoder cap of 64 ranges plus one STREAM prefix.
enum { PktBuildMaxAckRanges = 64 };
enum { PktBuildScratchSize = 1 + (7 * 8) + ((PktBuildMaxAckRanges - 1) * 2 * 8) +
  1 + (3 * 8) };

inline ZuBSpan pktBuildSpan(const uint8_t *data, unsigned len)
{
  return ZuBSpan{data, len};
}

class PlainVec {
public:
  // Current packet assembly uses at most: generated control, frame prefix,
  // frame payload, and padding for up to SentPkt::MaxFrames runtime frames.
  enum { Max = 18 };

  const Ztls_::Bytes *data() const { return m_vec.data(); }
  unsigned count() const { return m_vec.length(); }
  unsigned bytes() const { return m_bytes; }

  void reset() {
    m_vec.length(0);
    m_bytes = 0;
  }

  bool add(ZuBSpan span) {
    if (!span) return true;
    if (m_vec.length() >= Max || span.length() > UINT_MAX - m_bytes)
      return false;
    m_vec.push(Ztls_::wireBytes(span.data(), span.length()));
    m_bytes += span.length();
    return true;
  }

private:
  ZuArray<Ztls_::Bytes, Max> m_vec;
  unsigned	m_bytes = 0;
};

class PktBuild {
public:
  PktBuild() = default;

  PktBuild(const PktBuild &) = delete;
  PktBuild &operator =(const PktBuild &) = delete;

  const Ztls_::Bytes *data() const { return m_plain.data(); }
  unsigned count() const { return m_plain.count(); }
  unsigned bytes() const { return m_plain.bytes(); }
  uint8_t *scratch() { return m_scratch.data() + m_scratchLen; }
  unsigned scratchAvail() const {
    return m_scratch.length() - m_scratchLen;
  }
  bool ack(unsigned level) const {
    return m_ackLevel == level && m_ackLevel < PktNumSpace::N;
  }
  void markAck(unsigned level, uint64_t gen, uint64_t largest, uint64_t prefix) {
    m_ackLevel = level;
    m_ackGen = gen;
    m_ackLargest = largest;
    m_ackPrefix = prefix;
  }
  uint64_t ackGen() const { return m_ackGen; }
  uint64_t ackPrefix() const { return m_ackPrefix; }
  uint64_t ackLargest() const { return m_ackLargest; }
  bool pathValidation() const { return m_pathValidation; }
  void markPathValidation() { m_pathValidation = true; }

  void reset() {
    m_plain.reset();
    m_scratchLen = 0;
    m_ackLevel = PktNumSpace::N;
    m_pathValidation = false;
  }

  bool commitScratch(unsigned len) {
    if (len > scratchAvail()) return false;
    unsigned off = m_scratchLen;
    m_scratchLen += len;
    return m_plain.add(pktBuildSpan(m_scratch.data() + off, len));
  }

  bool add(ZuBSpan span) { return m_plain.add(span); }
  bool add(const TxRange &range) {
    if (!range.length) return true;
    if (!range.buf || range.offset + range.length > range.buf->size)
      return false;
    return m_plain.add(
      pktBuildSpan(range.buf->data_() + range.offset, range.length));
  }

  bool pad(unsigned len) {
    if (!len) return true;
    if (len > BufSize) return false;
    return m_plain.add(pktBuildSpan(PktBuildZeroPad.data(), len));
  }

  bool padTo(unsigned bytes) {
    unsigned n = m_plain.bytes();
    return bytes <= n || pad(bytes - n);
  }

  bool padForProtSample(unsigned pnLength, unsigned tagLen) {
    unsigned minPayloadLen = 4 + 16 > pnLength + tagLen ?
      4 + 16 - pnLength - tagLen : 0;
    return padTo(minPayloadLen);
  }

private:
  PlainVec		m_plain;
  ZuBArray<PktBuildScratchSize>
			m_scratch =
			  ZuBArray<PktBuildScratchSize>(
			    PktBuildScratchSize, false);
  unsigned		m_scratchLen = 0;
  unsigned		m_ackLevel = PktNumSpace::N;
  uint64_t		m_ackGen = 0;
  uint64_t		m_ackLargest = 0;
  uint64_t		m_ackPrefix = 0;
  bool			m_pathValidation = false;
};

} // namespace Zquic

#endif
