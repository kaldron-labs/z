//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

//
// PGM protocol state for a retained Zi packet range
//
// Copyright (c) 2006-2010 Miru Limited.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU Lesser General Public
// License as published by the Free Software Foundation; either
// version 2.1 of the License, or (at your option) any later version.
//
// This library is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public
// License along with this library; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#ifndef ZmqPGMPacketState_HH
#define ZmqPGMPacketState_HH

#ifndef ZmqLib_HH
#include <zof/ZmqLib.hh>
#endif

#include <zof/ZuAssert.hh>
#include <zof/ZuSpan.hh>

#include <zof/ZmList.hh>

#include <zof/ZtEnum.hh>

#include <zof/ZiIOBuf.hh>

#include <zof/ZmqPGMTypes.hh>
#include <zof/ZmqPGMTime.hh>
#include <zof/ZmqPGMPacket.hh>
#include <zof/ZmqPGMSeqList.hh>
#include <zof/ZmqPGMTSI.hh>

namespace Zmq::PGMImpl {

// Compare packet numbers modulo 2^32, including across a window wrap.
inline constexpr uint32_t HalfRange = uint32_t(1) << 31;
constexpr int32_t seqDelta(uint32_t a, uint32_t b) { return int32_t(a - b); }

ZuAssert(seqDelta(0, UINT32_MAX) == 1);
ZuAssert(seqDelta(UINT32_MAX, 0) == -1);
ZuAssert(seqDelta(0, HalfRange) == INT32_MIN);

inline constexpr unsigned windowIndex(unsigned first, unsigned count,
  uint32_t trail, uint32_t seq)
{
  return unsigned((uint64_t(first) + uint32_t(seq - trail)) % count);
}

ZuAssert(windowIndex(4, 7, UINT32_MAX, UINT32_MAX) == 4);
ZuAssert(windowIndex(4, 7, UINT32_MAX, 0) == 5);
ZuAssert(windowIndex(4, 7, UINT32_MAX, 2) == 0);

struct PacketState;
struct RepairLink { PacketState *packet = nullptr; };
ZmListDerive(RepairQueue, RepairLink, ZmListNode<RepairLink, ZmListShadow<>>);

ZtEnumNS(, PktState, uint8_t, Error, BackOff, WaitNCF, WaitData, HaveData, HaveParity, CommitData,
  LostData);

struct RxWindowState {
  Time			timer_expiry;
  PktState::T		pkt_state;

  uint8_t		nak_transmit_count;	// 8-bit for size constraints
  uint8_t		ncf_retry_count;
  uint8_t		data_retry_count;

// only valid on tg_sqn::pkt_sqn = 0
  unsigned		is_contiguous:1;	// transmission group
};

struct TxWindowState {
  uint32_t	unfolded_checksum;	// cached payload checksum

  unsigned	waiting_retransmit:1;	// in retransmit queue
  unsigned	retransmit_count:15;
  unsigned	nak_elimination_count:16;

  uint8_t	pkt_cnt_requested;	// # parity packets to send
  uint8_t	pkt_cnt_sent;		// # parity packets already sent
};

ZtEnumNS(, PacketStatus, uint8_t, Valid, Bounds, Checksum, AddressFamily, Framing);

// Window entries own the backing reference. The range is independent of
// descriptor changes made by a provider or a downstream consumer.
struct PacketState {
  ZmRef<Zi::IOBuf>	backing;
  RepairQueue::Node	repairLink;
  Time			tstamp = 0;
  TSI			tsi{};
  uint32_t		sequence = 0;
  RxWindowState		rxState{};
  TxWindowState		txState{};
  unsigned		start = 0;
  unsigned		offset = 0;
  uint16_t		len = 0;
  bool			zero_padded = false;
  Header		*pgmHeader = nullptr;
  OptFragment		*fragmentOpt = nullptr;
  OptPgmccData		*pgmccDataOpt = nullptr;
  Data			*dataHeader = nullptr;

  void bind(ZmRef<Zi::IOBuf> buf) {
    backing = ZuMv(buf);
    start = backing->skip;
    offset = 0;
    len = uint16_t(backing->length);
  }
  void *head() const { return backing->data_() + start; }
  void *data() const { return backing->data_() + start + offset; }
  void *tail() const { return backing->data_() + start + offset + len; }
  bool is_valid() const {
    return backing && start + offset + len <= backing->size;
  }
  void pull(unsigned bytes) {
    ZmAssert(bytes <= len);
    offset += bytes;
    len -= bytes;
  }

  static PacketState *fromRepair(const RepairQueue::Node* node) {
    return node ? node->packet : nullptr;
  }
  uint32_t of_apdu_first_sqn() const { return fragmentOpt->opt_sqn; }
  uint32_t of_frag_offset() const { return fragmentOpt->opt_frag_off; }
  uint32_t of_apdu_len() const { return fragmentOpt->opt_frag_len; }

  ZuBSpan wire() const { return {backing->data_() + start + offset, len}; }
  ZuBSpan headers() const { return {backing->data_() + start, offset}; }
  ZuSpan<uint8_t> payload() { return {backing->data_() + start + offset, len}; }
  PacketStatus::T parse_raw(ZiSockAddr &dst);
  PacketStatus::T parse_udp_encap();
  bool verify_spm() const;
  bool verify_poll() const;
  bool verify_polr() const;
  bool verify_spmr() const;
  bool verify_ack() const;

  template <typename Fn>
  bool scanOptions(unsigned offset, Fn &&fn, unsigned *bytes = nullptr) const {
    auto options = wire();
    if (offset > options.length()) return false;
    options.offset(offset);
    if (options.length() < sizeof(OptLength)) return false;
    auto length = reinterpret_cast<const OptLength *>(options.data());
    const unsigned size = length->opt_total_length;
    if (length->opt_type != Option::Length ||
	length->opt_length != sizeof(OptLength) ||
	size < sizeof(OptLength) || size > options.length())
      return false;
    options.trunc(size).offset(sizeof(OptLength));
    constexpr unsigned MaxOptions = 16; // Includes OPT_LENGTH.
    for (unsigned i = 1; options && i < MaxOptions; ++i) {
      if (options.length() < sizeof(OptHeader)) return false;
      auto option = reinterpret_cast<const OptHeader *>(options.data());
      const unsigned optionSize = option->opt_length;
      if (optionSize < sizeof(OptHeader) || optionSize > options.length())
	return false;
      ZuBSpan body{options.data() + sizeof(OptHeader),
	optionSize - sizeof(OptHeader)};
      if (!fn(option->opt_type & ZmqPGM_OPT_MASK, body)) return false;
      if (option->opt_type & ZmqPGM_OPT_END) {
	if (optionSize != options.length()) return false;
	if (bytes) *bytes = size;
	return true;
      }
      options.offset(optionSize);
    }
    return false;
  }

  bool parseData();
  bool has_payload_op() const;
  bool is_acker_election() const;

private:
  PacketStatus::T parse();
};

// NAK, N-NAK and NCF have the same body. Each address carries its own AFI.
struct Nak {
  ZiIP		source, group;
  SeqList	sequences;

  bool parse(const PacketState &packet) {
    auto bytes = packet.wire();
    if (bytes.length() < sizeof(uint32_t)) return false;
    sequences.sqn[0] = *reinterpret_cast<const ZuBigEndian<uint32_t> *>(bytes.data());
    sequences.len = 1;
    bytes.offset(sizeof(uint32_t));
    auto read = [&bytes](ZiIP &ip) {
      if (bytes.length() < 4) return false;
      auto afi = reinterpret_cast<const ZuBigEndian<uint16_t> *>(bytes.data());
      if (*afi != AFI_IP && *afi != AFI_IP6) return false;
      unsigned size = nlaSize(*afi == AFI_IP6);
      if (bytes.length() < size) return false;
      ip = readNla(afi);
      bytes.offset(size);
      return true;
    };
    if (!read(source) || !read(group)) return false;
    if (!(packet.pgmHeader->options & PacketFlags::Present())) return !bytes;

    unsigned consumed = 0;
    return packet.scanOptions(packet.len - bytes.length(), [this](unsigned type, ZuBSpan body) {
      if (type != Option::NAKList) return true;
      if (sequences.len != 1 || body.length() <= 1) return false;
      body.offset(1); // reserved
      if (body.length() % sizeof(uint32_t)) return false;
      unsigned count = body.length() / sizeof(uint32_t);
      if (count >= std::size(sequences.sqn)) return false;
      auto list = reinterpret_cast<const ZuBigEndian<uint32_t> *>(body.data());
      for (unsigned i = 0; i < count; ++i)
	sequences.sqn[sequences.len++] = list[i];
      return true;
    }, &consumed) && consumed == bytes.length();
  }

  unsigned length() const {
    return sizeof(Header) + sizeof(uint32_t) + nlaSize(source.v6()) +
      nlaSize(group.v6()) + optionLength();
  }

  void write(Header *header, bool parity) const {
    ZmAssert(sequences.len && sequences.len <= std::size(sequences.sqn));
    header->options = parity ? PacketFlags::Parity() : 0;
    auto sequence = reinterpret_cast<ZuBigEndian<uint32_t> *>(header + 1);
    *sequence = sequences.sqn[0];
    auto data = reinterpret_cast<uint8_t *>(sequence + 1);
    writeNla(source, reinterpret_cast<ZuBigEndian<uint16_t> *>(data));
    data += nlaSize(source.v6());
    writeNla(group, reinterpret_cast<ZuBigEndian<uint16_t> *>(data));
    if (sequences.len == 1) return;

    header->options |= PacketFlags::Present() | PacketFlags::Network();
    auto length = reinterpret_cast<OptLength *>(data + nlaSize(group.v6()));
    length->opt_type = Option::Length;
    length->opt_length = sizeof(OptLength);
    length->opt_total_length = optionLength();
    auto option = reinterpret_cast<OptHeader *>(length + 1);
    option->opt_type = Option::NAKList | ZmqPGM_OPT_END;
    option->opt_length = optionLength() - sizeof(OptLength);
    option->opt_reserved = 0;
    auto body = reinterpret_cast<uint8_t *>(option + 1);
    *body = 0;
    auto list = reinterpret_cast<ZuBigEndian<uint32_t> *>(body + 1);
    for (unsigned i = 1; i < sequences.len; ++i)
      list[i - 1] = sequences.sqn[i];
  }

private:
  static constexpr unsigned nlaSize(bool v6) {
    return 4 + (v6 ? sizeof(in6_addr) : sizeof(in_addr));
  }
  unsigned optionLength() const {
    if (sequences.len <= 1) return 0;
    return sizeof(OptLength) + sizeof(OptHeader) + 1 + (sequences.len - 1) * sizeof(uint32_t);
  }
};

} // Zmq::PGMImpl

#endif /* ZmqPGMPacketState_HH */
