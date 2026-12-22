/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * PGM socket: manage incoming & outgoing sockets with ambient SPMs,
 * transmit & receive windows.
 *
 * Copyright (c) 2006-2011 Miru Limited.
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

#ifdef ZmqPGM_HAVE_CONFIG
#	include <ZmqPGMConfig.hh>
#endif
#include <errno.h>
#include <stdio.h>
#include <impl/ZmqPGMI18n_.hh>
#include <new>

#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMSocket_.hh>
#include <impl/ZmqPGMReceiver_.hh>
#include <impl/ZmqPGMSource_.hh>

namespace Zmq::PGMImpl {

#define SOCK_DEBUG
//#define SOCK_SPM_DEBUG


/* global locals */




size_t
pktOffset (
	bool		can_fragment,
	sa_family_t	pgmcc_family		/* 0 = disable */
	)
{
	const size_t data_size = sizeof(struct Header) + sizeof(struct Data);
	size_t pkt_size = data_size;
	if (can_fragment || (0 != pgmcc_family))
		pkt_size += sizeof(struct OptLength) + sizeof(struct OptHeader);
	if (can_fragment)
		pkt_size += sizeof(struct OptFragment);
	if (AF_INET == pgmcc_family)
		pkt_size += sizeof(struct OptPgmccData);
	else if (AF_INET6 == pgmcc_family)
		pkt_size += sizeof(struct Opt6PgmccData);
	return pkt_size;
}



Socket::~Socket()
{
	while (auto* peer = peers.headPtr()) unlinkPeer(peer);
	peerIndex = nullptr;

	if (window) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_TX_WINDOW,ZmqPGM_TR("Destroying transmit window."));
		window->shutdown();
		window = NULL;
	}
	ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RATE_CONTROL,ZmqPGM_TR("Destroying rate control."));
	if (is_controlled_spm) rate_control.destroy();
	if (is_controlled_odata) odata_rate_control.destroy();
	if (is_controlled_rdata) rdata_rate_control.destroy();
	if (rx_buffer) {
		ZmqPGM_LOG_DEBUG ("freeing receive buffer.");
		rx_buffer->release();
		rx_buffer = NULL;
	}
	ZmqPGM_LOG_DEBUG ("freeing sock locks.");







}

Socket* Socket::create(sa_family_t family)
{
	auto socket = new Socket{};
	socket->family = socket->acker_nla.ss_family = family;
	socket->can_send_data = socket->can_send_nak = socket->can_recv_data = true;
	socket->is_nonblocking = true;
	return socket;
}

bool
Socket::configureGroups(const GroupSourceReq &send, const GroupSourceReq &receive)
{
	if (send.gsr_group.ss_family != family || receive.gsr_group.ss_family != family)
		return false;
	send_gsr.gsr_interface = send.gsr_interface;
	send_gsr.gsr_group = send.gsr_group;
	recv_gsr_len = 1;
	recv_gsr[0].gsr_interface = receive.gsr_interface;
	recv_gsr[0].gsr_group = recv_gsr[0].gsr_source = receive.gsr_group;
	if (udp_encap_mcast_port) {
		auto port = htons(udp_encap_mcast_port);
		for (auto group : {&send_gsr.gsr_group, &recv_gsr[0].gsr_group}) {
			if (family == AF_INET)
				reinterpret_cast<sockaddr_in*>(group)->sin_port = port;
			else
				reinterpret_cast<sockaddr_in6*>(group)->sin6_port = port;
		}
	}
	return true;
}

Time
Socket::sendDelay(bool receive)
{
	if (!receive)
		return std::max(rate_control.remaining(txBlockedBytes),
			odata_rate_control.remaining(txBlockedBytes));
	auto delay = rate_control.remaining(rxBlockedBytes);
	if (rxRepairBlocked)
		delay = std::max(delay, rdata_rate_control.remaining(rxBlockedBytes));
	return delay;
}

bool
Socket::bind_interfaces(
	const struct SockAddr*const __restrict__ sockaddr,
	const socklen_t			       sockaddrlen,
	const struct InterfaceReq*const send_req,
	  /* only use gr_interface and gr_group::sin6_scope */
	const socklen_t			       send_req_len,
	const struct InterfaceReq*const recv_req,
	const socklen_t			       recv_req_len,
	Error**		      __restrict__ error			/* maybe NULL */
	)
{
	if (!(NULL != sockaddr)) return false;
	if (!(0 != sockaddrlen)) return false;
	if (sockaddr->sa_addr.sport && sockaddr->sa_addr.sport == sockaddr->sa_port) return false;
	if (!(NULL != send_req)) return false;
	if (!(sizeof(struct InterfaceReq) == send_req_len)) return false;
	if (!(NULL != recv_req)) return false;
	if (!(sizeof(struct InterfaceReq) == recv_req_len)) return false;

	if (lock.trylock())
		return false;
	if (is_bound ||
	    is_destroyed)
	{
		lock.unlock();
		return false;
	}

/* sanity checks on state */
	if (max_tpdu < (sizeof(struct Ip) + sizeof(struct Header))) {
		setError (error,
			       ZmqPGM_ERROR_DOMAIN_SOCKET,
			       ZmqPGM_ERROR_FAILED,
			       ZmqPGM_TR("Invalid maximum TPDU size."));
		lock.unlock();
		return false;
	}
	if (can_send_data) {
		if (ZuUnlikely(0 == spm_ambient_interval)) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("SPM ambient interval not configured."));
			lock.unlock();
			return false;
		}
		if (ZuUnlikely(0 == heartbeat.length())) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("SPM heartbeat interval not configured."));
			lock.unlock();
			return false;
		}
		if (ZuUnlikely(0 == txw_sqns && 0 == txw_secs)) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("TXW_SQNS not configured."));
			lock.unlock();
			return false;
		}
		if (ZuUnlikely(0 == txw_sqns && 0 == txw_max_rte)) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("TXW_MAX_RTE not configured."));
			lock.unlock();
			return false;
		}
	}
	if (can_recv_data) {
		if (ZuUnlikely(0 == rxw_sqns && 0 == rxw_secs)) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("RXW_SQNS not configured."));
			lock.unlock();
			return false;
		}
		if (ZuUnlikely(0 == rxw_sqns && 0 == rxw_max_rte)) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("RXW_MAX_RTE not configured."));
			lock.unlock();
			return false;
		}
		if (ZuUnlikely(0 == peer_expiry)) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("Peer timeout not configured."));
			lock.unlock();
			return false;
		}
		if (ZuUnlikely(0 == spmr_expiry)) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("SPM-Request timeout not configured."));
			lock.unlock();
			return false;
		}
		if (ZuUnlikely(0 == nak_bo_ivl)) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("NAK_BO_IVL not configured."));
			lock.unlock();
			return false;
		}
		if (ZuUnlikely(0 == nak_rpt_ivl)) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("NAK_RPT_IVL not configured."));
			lock.unlock();
			return false;
		}
		if (ZuUnlikely(0 == nak_rdata_ivl)) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("NAK_RDATA_IVL not configured."));
			lock.unlock();
			return false;
		}
		if (ZuUnlikely(0 == nak_data_retries)) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("NAK_DATA_RETRIES not configured."));
			lock.unlock();
			return false;
		}
		if (ZuUnlikely(0 == nak_ncf_retries)) {
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       ZmqPGM_ERROR_FAILED,
				       ZmqPGM_TR("NAK_NCF_RETRIES not configured."));
			lock.unlock();
			return false;
		}
	}

	ZmqPGM_LOG_DEBUG
	  ("bind3 (sock:%p sockaddr:%p sockaddrlen:%u send-req:%p send-req-len:%u recv-req:%p "
	  "recv-req-len:%u error:%p)",
		 (const void*)this, (const void*)sockaddr, (unsigned)sockaddrlen,
		   (const void*)send_req, (unsigned)send_req_len, (const void*)recv_req,
		   (unsigned)recv_req_len, (const void*)error);

	tsi = sockaddr->sa_addr;
	dport = sockaddr->sa_port;
	if (!tsi.sport) {
		do {
			tsi.sport = rand_.randInt(UINT16_MAX - 1);
		} while (tsi.sport == dport);
	}

/* pseudo-random number generator for back-off intervals */

/* PGM Children support of POLLs requires 32-bit random node identifier RAND_NODE_ID */
	if (can_recv_data) {
		rand_node_id = rand_.randInt();
	}

/* determine IP header size for rate regulation engine & stats */
	iphdr_len = (AF_INET == family) ? sizeof(struct Ip) : sizeof(struct Ip6Hdr);
	ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,"Assuming IP header size of %zu bytes", iphdr_len);

	if (udp_encap_ucast_port) {
		const size_t udphdr_len = sizeof(struct Udphdr);
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,"Assuming UDP header size of %zu bytes",
		  udphdr_len);
		iphdr_len += udphdr_len;
	}

	const sa_family_t pgmcc_family = use_pgmcc ? family : 0;
	max_tsdu = (uint16_t)(max_tpdu - iphdr_len - routerAlertBytes() - pktOffset (false,
	  pgmcc_family));
	max_tsdu_fragment = (uint16_t)(max_tpdu - iphdr_len - routerAlertBytes() -
	  pktOffset (true, pgmcc_family));
	const unsigned max_fragments = txw_sqns ? std::min<unsigned>(ZmqPGM_MAX_FRAGMENTS,
	  txw_sqns) : ZmqPGM_MAX_FRAGMENTS;
	max_apdu = std::min<unsigned>(ZmqPGM_MAX_APDU, max_fragments * max_tsdu_fragment);

	if (can_send_data)
	{
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_TX_WINDOW,ZmqPGM_TR("Create transmit window."));
		window = txw_sqns ?
					TxWindow::create(&tsi,
							0,			/* MAX_TPDU */
							txw_sqns,		/* TXW_SQNS */
							0,			/* TXW_SECS */
							0,			/* TXW_MAX_RTE */
							use_ondemand_parity ||
							  use_proactive_parity,
							rs_n,
							rs_k) :
					TxWindow::create(&tsi,
							max_tpdu,		/* MAX_TPDU */
							0,			/* TXW_SQNS */
							txw_secs,		/* TXW_SECS */
							txw_max_rte,	/* TXW_MAX_RTE */
							use_ondemand_parity ||
							  use_proactive_parity,
							rs_n,
							rs_k);
		ZmAssert(NULL != window);
	}

/* create peer list */
	if (can_recv_data) peerIndex = new PeerIndex{};

/* The source address is carried in SPMs. Binding and membership belong to Zi. */
	if (send_req->ir_address.ss_family == family)
		send_addr = send_req->ir_address;
	else if (!ifIndextoaddr(send_req->ir_interface, family, send_req->ir_scope_id,
			reinterpret_cast<struct sockaddr*>(&send_addr), error)) {
		lock.unlock();
		return false;
	}
	auto addr = reinterpret_cast<struct sockaddr*>(&send_addr);
	bool wildcard = family == AF_INET ?
		!reinterpret_cast<sockaddr_in*>(addr)->sin_addr.s_addr :
		!memcmp(&reinterpret_cast<sockaddr_in6*>(addr)->sin6_addr, &in6addr_any,
			sizeof(in6addr_any));
	if (wildcard && !getMulticastEnabledNodeAddr(family, addr, sizeof(send_addr), error)) {
		lock.unlock();
		return false;
	}

/* rx to nak processor notify channel */
	if (can_send_data)
	{
/* setup rate control */
		if (txw_max_rte > 0) {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RATE_CONTROL,
			  ZmqPGM_TR("Setting rate regulation to %zd bytes per second."),
					txw_max_rte);
			rate_control.create(txw_max_rte, iphdr_len, max_tpdu);
			is_controlled_spm   = true;	/* must always be set */
		} else
			is_controlled_spm   = false;

		if (odata_max_rte > 0) {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RATE_CONTROL,
			  ZmqPGM_TR("Setting ODATA rate regulation to %zd bytes per second."),
					odata_max_rte);
			odata_rate_control.create(odata_max_rte, iphdr_len, max_tpdu);
			is_controlled_odata = true;
		}
		if (rdata_max_rte > 0) {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RATE_CONTROL,
			  ZmqPGM_TR("Setting RDATA rate regulation to %zd bytes per second."),
					rdata_max_rte);
			rdata_rate_control.create(rdata_max_rte, iphdr_len, max_tpdu);
			is_controlled_rdata = true;
		}
	}

/* allocate first incoming packet buffer */
	rx_buffer = PacketBuf::alloc(0);

/* bind complete */
	is_bound = true;

/* cleanup */
	lock.unlock();
	ZmqPGM_LOG_DEBUG ("PGM socket successfully bound.");
	return true;
}

bool
Socket::connect_group(
	Error** __restrict__ error	/* maybe NULL */
	)
{
	if (!(recv_gsr_len > 0)) return false;
	for (unsigned i = 0; i < recv_gsr_len; i++)
	{
		if (!(recv_gsr[i].gsr_group.ss_family == recv_gsr[0].gsr_group.ss_family)) return
		  false;
		if (!(recv_gsr[i].gsr_group.ss_family == recv_gsr[i].gsr_source.ss_family)) return
		  false;
	}
	if (!(send_gsr.gsr_group.ss_family == recv_gsr[0].gsr_group.ss_family)) return false;
/* shutdown */
	if (ZuUnlikely(lock.trylock()))
		return false;
/* state */
	if (ZuUnlikely(is_connected || !is_bound || is_destroyed)) {
		lock.unlock();
		return false;
	}

	ZmqPGM_LOG_DEBUG ("connect (sock:%p error:%p)",
		 (const void*)this, (const void*)error);

/* rx to nak processor notify channel */
	if (can_send_data)
	{
/* announce new sock by sending out SPMs */
		if (!send_spm(Option::SYN) ||
		    !send_spm(Option::SYN) ||
		    !send_spm(Option::SYN))
		{
			const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
			char errbuf[1024];
			setError (error,
				       ZmqPGM_ERROR_DOMAIN_SOCKET,
				       errorFromSocketErrno (save_errno),
				       ZmqPGM_TR("Sending SPM broadcast: %s"),
				       sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
			lock.unlock();
			return false;
		}

		next_poll = next_ambient_spm = monotonicUS() + spm_ambient_interval;

/* start PGMCC with one token */
		tokens = cwnd_size = fp8 (1);

/* slow start threshold */
		ssthresh = fp8 (4);

/* ACK timeout, should be greater than first SPM heartbeat interval in order to be scheduled
 * correctly */
		ack_expiry_ivl = ZmqPGM_SECS (3);

/* start full history */
		ack_bitmap = 0xffffffff;
	}
	else
	{
		ZmAssert(can_recv_data);
		next_poll = monotonicUS() + ZmqPGM_SECS( 30 );
	}

	is_connected = true;

/* cleanup */
	lock.unlock();
	ZmqPGM_LOG_DEBUG ("PGM socket successfully connected.");
	return true;
}

ZtEnumImplNS(IOStatus);

} // namespace Zmq::PGMImpl
