/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * PGM receiver socket.
 *
 * Copyright (c) 2006-2010 Miru Limited.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#ifndef ZmqPGMReceiver__HH
#define ZmqPGMReceiver__HH

namespace Zmq::PGMImpl { struct Peer; }

#ifndef _WIN32
#	include <sys/socket.h>
#endif
#include <zof/ZmHash.hh>
#include <zof/ZmList.hh>
#include <zof/ZmObject.hh>

#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMRxWindow_.hh>

namespace Zmq::PGMImpl {

/* Performance Counters */

ZtEnumNS(, RxCounter, uint8_t,
	DataBytesReceived, DataMsgsReceived, NakFailures,
	BytesReceived, MalformedSpms, MalformedOdata,
	MalformedRdata, MalformedNcfs, PacketsDiscarded,
	Losses, DupSpms, DupDatas,
	ParityNakPacketsSent, SelectiveNakPacketsSent, ParityNaksSent,
	SelectiveNaksSent, ParityNaksRetransmitted, SelectiveNaksRetransmitted,
	ParityNaksFailed, SelectiveNaksFailed, NaksFailedRxwAdvanced,
	NaksFailedNcfRetriesExceeded, NaksFailedDataRetriesExceeded, NakFailuresDelivered,
	SelectiveNaksSuppressed, NakErrors, NakSvcTimeMean,
	NakFailTimeMean, TransmitMean, AcksSent);

struct Peer : ZmObject {

	TSI				tsi;
	struct sockaddr_storage		group_nla;
	struct sockaddr_storage		nla,
	  local_nla;		/* nla = advertised, local_nla = from packet */
	struct sockaddr_storage		poll_nla;
	  /* from parent to direct poll-response */
	struct sockaddr_storage		redirect_nla;		/* from dlr */
	Time				polr_expiry;
	Time				spmr_expiry;
	Time				spmr_tstamp;

	RxWindow			*      __restrict__ window;

	bool				pending;

	unsigned			is_fec_enabled:1;
	unsigned			has_proactive_parity:
	  1;	    /* indicating availability from this source */
	unsigned			has_ondemand_parity:1;

	uint32_t			spm_sqn;
	Time				expiry;

	Time				ack_rb_expiry;			/* 0 = no ACK pending */
	Time				ack_last_tstamp;
	  /* in source time reference */


	uint32_t			last_poll_sqn;
	uint16_t			last_poll_round;
	Time				last_packet;
	Time				last_data_tstamp;
	  /* local timestamp of ack_last_tstamp */
	unsigned			last_commit;
	uint32_t			lost_count;
	uint32_t			last_cumulative_losses;
	ZmAtomic<uint32_t>		cumulative_stats[RxCounter::N];
	uint32_t			snap_stats[RxCounter::N];

	uint32_t			min_fail_time;
	uint32_t			max_fail_time;

	~Peer();
	bool has_pending();
};

inline constexpr auto peerKey = [](const Peer& peer) -> const TSI& { return peer.tsi; };

// The index owns the outer node. The three lists only link into that node.
using PeerIndexPolicy = ZmHashHeapID<"", ZmHashID<"Zmq.PGM.PeerIndex", ZmHashLock<ZmNoLock>>>;
ZmHashDerive(PeerIndex, Peer, (ZmHashNode<Peer, ZmHashKey<peerKey, PeerIndexPolicy>>));
ZmListDerive(PeerOrder, PeerIndex::Node, ZmListNode<PeerIndex::Node, ZmListShadow<>>);
ZmListDerive(PendingPeers, PeerOrder::Node, ZmListNode<PeerOrder::Node, ZmListShadow<>>);
ZmListDerive(PeerAcks, PendingPeers::Node,
	ZmListNode<PendingPeers::Node, ZmListHeapID<"Zmq.PGM.Peer", ZmListShadow<>>>);
using PeerNode = PeerAcks::Node;

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMReceiver__HH */
