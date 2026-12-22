/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * PGM socket.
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

#ifndef ZmqPGMSocket__HH
#define ZmqPGMSocket__HH

namespace Zmq::PGMImpl { struct Socket; }

#include <zof/ZmRandom.hh>
#include <zof/ZiIOContext.hh>

#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMReceiver_.hh>
#include <impl/ZmqPGMTxWindow_.hh>
#include <impl/ZmqPGMSource_.hh>

namespace Zmq::PGMImpl {

#ifndef IP_MAX_MEMBERSHIPS
#	define IP_MAX_MEMBERSHIPS	20
#endif

struct InputDatagram {
	ZmRef<ZiIOBuf>	buf;
	ZiSockAddr	src;
	ZiSockAddr	dst;
};

struct Socket : ZmHeap<Socket> {
	friend ZuStringT<"Zmq.PGM.Socket"> ZmHeapID(Socket*);

	using Ingress = ZmList<InputDatagram, ZmListHeapID<"Zmq.PGM.Ingress">>;
	using Heartbeats = ZtArray<unsigned, ZtArrayHeapID<"Zmq.PGM.Heartbeat">>;
	using Output = ZmFn<ssize_t(const sockaddr*, socklen_t, bool, ZmRef<ZiIOBuf>)>;

	sa_family_t			family;
	  /* communications domain */
	TSI				tsi;
	ZuBigEndian<uint16_t>		dport;
	in_port_t			udp_encap_ucast_port;
	in_port_t			udp_encap_mcast_port;
	uint32_t			rand_node_id;			/* node identifier */

	ZmRWLock			lock;				/* running / destroyed */
	ZmPLock				receiver_mutex;			/* receiver API */
	ZmPLock				source_mutex;			/* source API */
	ZmSpinLock			txw_spinlock;			/* transmit window */
	ZmPLock				timer_mutex;
	  /* next timer expiration */

	bool				is_bound;
	bool				is_connected;
	bool				is_destroyed;
	bool				is_reset;
	bool				is_abort_on_reset;

	bool				can_send_data;			/* and SPMs */
	bool				can_send_nak;			/* muted receiver */
	bool				can_recv_data;			/* send-only */
	bool				is_nonblocking;

	struct group_source_req		send_gsr;			/* multicast */
	struct sockaddr_storage		send_addr;			/* unicast nla */
	struct group_source_req		recv_gsr[IP_MAX_MEMBERSHIPS];
	  /* sa_family = 0 terminated */
	unsigned			recv_gsr_len;
	Ingress				incoming;
	enum { IngressLimit = 1024 };

	size_t				max_apdu;
	uint16_t			max_tpdu;
	uint16_t			max_tsdu;
	  /* excluding optional var_pktlen word */
	uint16_t			max_tsdu_fragment;
	size_t				iphdr_len;
	unsigned			txw_sqns, txw_secs;
	unsigned			rxw_sqns, rxw_secs;
	ssize_t				txw_max_rte, rxw_max_rte;
	ssize_t				odata_max_rte;
	ssize_t				rdata_max_rte;

	TxWindow			* __restrict__ window;
	Rate				rate_control;
	Rate				odata_rate_control;
	Rate				rdata_rate_control;
	Time				adv_ivl;		/* advancing with data */
	unsigned			adv_mode;		/* 0 = time, 1 = data */
	bool				is_controlled_spm;
	bool				is_controlled_odata;
	bool				is_controlled_rdata;

	bool				use_cr;			/* congestion reports */
	bool				use_pgmcc;		/* congestion control */
	bool				is_pending_crqst;
	unsigned			ack_c;			/* constant C */
	unsigned			ack_c_p;		/* constant Cᵨ */
	uint32_t			ssthresh;		/* slow-start threshold */
	uint32_t			tokens;
	uint32_t			cwnd_size;		/* congestion window size */
	uint32_t			ack_rx_max;
	uint32_t			ack_bitmap;
	uint32_t			acks_after_loss;
	uint32_t			suspended_sqn;
	bool				is_congested;
	Time				ack_expiry;
	Time				ack_expiry_ivl;
	Time				next_crqst;
	Time				crqst_ivl;
	Time				ack_bo_ivl;
	struct sockaddr_storage		acker_nla;
	uint64_t			acker_loss;


	Peer				*lastPeer;
	unsigned			last_commit;
	size_t				rxBlockedBytes = 0;
	size_t				txBlockedBytes = 0;
	bool				rxRepairBlocked = false;
	bool				is_apdu_eagain;
	  /* writer-lock on window_lock exists as send would block */

	struct PendingSend {
		size_t				data_bytes_offset;
		uint32_t			first_sqn;
		struct PacketBuf		*skb;		/* references external buffer */
		size_t				tsdu_length;
		uint32_t			unfolded_odata;
		size_t				apdu_length;
		bool				is_rate_limited;
	};
	PendingSend			pkt_dontwait_state;

	uint32_t			spm_sqn;
	unsigned			spm_ambient_interval;	    /* microseconds */
	Heartbeats			heartbeat;
	unsigned			spm_heartbeat_state;
	  /* 1-based scheduled interval, 0 when idle */
	unsigned			peer_expiry;		    /* from absence of SPMs */
	unsigned			spmr_expiry;		    /* waiting for peer SPMRs */

	ZmRandom			rand_;
	  /* for calculating nak_rb_ivl from nak_bo_ivl */
	unsigned			nak_data_retries, nak_ncf_retries;
	Time				nak_bo_ivl, nak_rpt_ivl, nak_rdata_ivl;
	Time				next_heartbeat_spm, next_ambient_spm;

	bool				use_proactive_parity;
	bool				use_ondemand_parity;
	bool				use_var_pktlen;
	uint8_t				rs_n;
	uint8_t				rs_k;
	uint8_t				rs_proactive_h;
	  /* 0 <= proactive-h <= ( n - k ) */
	uint8_t				tg_sqn_shift;
	struct PacketBuf		* __restrict__ rx_buffer;

	ZmRWLock			peers_lock;
	ZmRef<PeerIndex>		peerIndex;
	PeerOrder			peers;
	PendingPeers			pendingPeers;
	PeerAcks			pendingAcks;
	Time				next_poll;
	ZmFn<void()>			wakeRx;
	Zi::IOBufAllocator		*wireAllocator = nullptr;
	Output				output;
	bool				awaitingOriginal = false;

	uint32_t			cumulative_stats[TxCounter::N];
	uint32_t			snap_stats[TxCounter::N];
	Time				snap_time;

	void enqueue(InputDatagram&&);
	ZmRef<ZiIOBuf> wireBuffer(unsigned, bool);
	PacketBuf* allocateOriginal();
	unsigned routerAlertBytes() const;
	bool dequeue(sockaddr_storage&, sockaddr_storage&);
	void timer_lock() { if (can_send_data) timer_mutex.lock(); }
	void timer_unlock() { if (can_send_data) timer_mutex.unlock(); }

	static Socket* create(sa_family_t family);
	~Socket();
	bool configureGroups(const GroupSourceReq &send, const GroupSourceReq &receive);
	Time sendDelay(bool receive);
	bool bind_interfaces(
		const struct SockAddr*const __restrict__ sockaddr,
		const socklen_t sockaddrlen,
		const struct InterfaceReq*const send_req,
		const socklen_t send_req_len,
		const struct InterfaceReq*const recv_req,
		const socklen_t recv_req_len,
		Error** __restrict__ error);
	bool connect_group(Error** __restrict__ error);
	size_t source_max_tsdu(const bool can_fragment) const;
	bool schedule_proactive_nak(uint32_t nak_tg_sqn);
	bool on_deferred_nak();
	bool on_spmr(Peer* const __restrict__ peer, struct PacketBuf* const __restrict__ skb);
	bool on_opt_pgmcc_feedback(
		const struct PacketBuf* const __restrict__ skb,
		const struct OptPgmccFeedback* __restrict__ opt_pgmcc_feedback);
	bool on_nak(struct PacketBuf* const __restrict__ skb);
	bool on_nnak(struct PacketBuf* const __restrict__ skb);
	bool on_ack(struct PacketBuf* const __restrict__ skb);
	bool send_spm(const int flags);
	bool send_ncf(
		const struct sockaddr* const __restrict__ nak_src_nla,
		const struct sockaddr* const __restrict__ nak_grp_nla,
		const uint32_t sequence,
		const bool is_parity);
	bool send_ncf_list(
		const struct sockaddr* const __restrict__ nak_src_nla,
		const struct sockaddr* const __restrict__ nak_grp_nla,
		struct SeqList* const __restrict__ sqn_list,
		const bool is_parity);
	void reset_heartbeat_spm(const Time now);
	int send_odata_copy(
		const void* __restrict__ tsdu,
		const uint16_t tsdu_length,
		size_t* __restrict__ bytes_written);
	int sendSmall(Zi::IOQueue&, unsigned length, size_t*);
	int send(
		const void* __restrict__ apdu,
		const size_t apdu_length,
		size_t* __restrict__ bytes_written);
	int sendPublication(Zi::IOQueue&, unsigned length, size_t*);
	uint32_t copyPublication(Zi::IOQueue&, void* dst, unsigned length);
	bool send_rdata(struct PacketBuf* __restrict__ skb);
	uint32_t ack_rb_ivl();
	uint32_t nak_rb_ivl();
	void cancel_skb(
		Peer* __restrict__ peer,
		const struct PacketBuf* __restrict__ skb,
		const Time now);
	bool is_acker(
		const Peer* __restrict__ peer,
		const struct PacketBuf* __restrict__ skb) const;
	Peer* new_peer(
		const TSI* const __restrict__ tsi,
		const struct sockaddr* const __restrict__ src_addr,
		const socklen_t src_addrlen,
		const struct sockaddr* const __restrict__ dst_addr,
		const socklen_t dst_addrlen,
		const Time now);
	int flush_peers_pending(
		struct MsgVec** __restrict__ pmsg,
		const struct MsgVec* const msg_end,
		size_t* const __restrict__ bytes_read,
		unsigned* const __restrict__ data_read);
	void peer_set_pending(Peer* const __restrict__ peer);
	void unlinkPeer(Peer* peer);
	void addAck(Peer* peer, Time expiry);
	void removeAck(Peer* peer);
	bool on_spm(Peer* const __restrict__ source, struct PacketBuf* const __restrict__ skb);
	bool on_peer_nak(
		Peer* const __restrict__ peer,
		struct PacketBuf* const __restrict__ skb);
	bool on_ncf(Peer* const __restrict__ source, struct PacketBuf* const __restrict__ skb);
	bool send_spmr(Peer* const __restrict__ source);
	bool send_nak(Peer* const __restrict__ source, const uint32_t sequence);
	bool send_parity_nak(
		Peer* const __restrict__ source,
		const uint32_t nak_tg_sqn,
		const uint32_t nak_pkt_cnt);
	bool send_nak_list(
		Peer* const __restrict__ source,
		const struct SeqList* const __restrict__ sqn_list);
	bool send_ack(Peer*const __restrict__ source, const Time now);
	bool ack_rb_state(Peer*__restrict__ peer, const Time now);
	bool nak_rb_state(Peer*__restrict__ peer, const Time now);
	bool check_peer_state(const Time now);
	Time min_receiver_expiry(Time expiration);
	void nak_rpt_state(Peer*__restrict__ peer, const Time now);
	void nak_rdata_state(Peer*__restrict__ peer, const Time now);
	bool on_data(Peer* const __restrict__ source, struct PacketBuf* const __restrict__ skb);
	bool on_poll(Peer* const __restrict__ source, struct PacketBuf* const __restrict__ skb);
	bool on_general_poll(
		Peer* const __restrict__ source,
		struct PacketBuf* const __restrict__ skb);
	bool on_upstream(struct PacketBuf* const __restrict__ skb);
	bool on_peer(struct PacketBuf* const __restrict__ skb, Peer** __restrict__ source);
	bool on_downstream(
		struct PacketBuf* const __restrict__ skb,
		struct sockaddr* const __restrict__ src_addr,
		struct sockaddr* const __restrict__ dst_addr,
		Peer** __restrict__ source);
	bool on_pgm(
		struct PacketBuf* const __restrict__ skb,
		struct sockaddr* const __restrict__ src_addr,
		struct sockaddr* const __restrict__ dst_addr,
		Peer** __restrict__ source);
	int receiveMessage(MsgVec&, size_t&);
	bool timer_check();
	Time timer_expiration();
	bool timer_dispatch();
	ssize_t send_packet(
		bool use_rate_limit,
		Rate* __restrict__ minor_rate_control,
		bool use_router_alert,
		size_t len,
		const sockaddr* __restrict__ to,
		socklen_t tolen,
		ZmRef<ZiIOBuf> backing);
};

size_t pktOffset(bool canFragment, sa_family_t pgmccFamily);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMSocket__HH */
