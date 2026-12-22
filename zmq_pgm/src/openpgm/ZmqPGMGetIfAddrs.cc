/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * A portable getifaddrs implementation, an API to enumerate all system
 * network interfaces.
 *
 * Note that Windows 7 introduces a feature to hide interfaces from
 * enumeration which may cause confusion, see MSDN(getaddrinfo Function)
 * for further details.
 *
 * No support is provided for dynamic interfaces, however interfaces are
 * not cached and so closing a socket and creating anew would use any
 * updated addressing.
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
#ifdef HAVE_GETIFADDRS
#	include <sys/types.h>
#	include <ifaddrs.h>
#endif
#if defined( __CYGWIN__ )
#	include <sys/ioctl.h>
#endif
#if defined( __sun )
#	include <sys/sockio.h>
#endif
#if defined( _AIX )
#	include <sys/ioctl.h>
#endif
#if defined( _WIN32 )
#	include <ws2tcpip.h>
#	include <iphlpapi.h>		/* must be after Winsock2.h on early SDKs */
#endif
#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

//#define GETIFADDRS_DEBUG

/* locals */
struct IfAddrsStorage
{
	struct IfAddrs			_ifa;
	char				_name[IF_NAMESIZE];
	struct sockaddr_storage		_addr;
	struct sockaddr_storage		_netmask;
};

/* Number of attempts to try enumerating the interface list */
#define MAX_TRIES		3
#ifdef _WIN32
/* MSDN(GetAdaptersAddresses Function) recommends pre-allocating a 15KB
 * working buffer to reduce chances of a buffer overflow.
 * NB: The article actually recommends 15,000 and not 15,360 bytes.
 */
#	define DEFAULT_BUFFER_SIZE	15000
#else
#	define DEFAULT_BUFFER_SIZE	4096
#endif

#ifdef SIOCGLIFCONF
/* returns TRUE on success setting ifap to a linked list of system interfaces,
 * returns FALSE on failure and sets error appropriately.
 *
 * Long form of SIOCGIFCONF, Solaris solution to add IPv6 support.
 */

static
bool
getlifaddrs (
	struct IfAddrs** __restrict__	ifap,
	Error**	       __restrict__	error
	)
{
	const SOCKET sock = socket (AF_INET, SOCK_DGRAM, 0);
	if (SOCKET_ERROR == sock) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromSocketErrno (save_errno),
				ZmqPGM_TR("Opening IPv4 datagram socket: %s"),
				sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
		return false;
	}

/* process IPv6 interfaces */
	const SOCKET sock6 = socket (AF_INET6, SOCK_DGRAM, 0);
	if (SOCKET_ERROR == sock6) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromSocketErrno (save_errno),
				ZmqPGM_TR("Opening IPv6 datagram socket: %s"),
				sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
		closesocket (sock);
		return false;
	}

	struct lifnum lifn;
again:
	lifn.lifn_family = AF_INET;
	lifn.lifn_flags  = 0;
	if (SOCKET_ERROR == ioctlsocket (sock, SIOCGLIFNUM, &lifn)) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromSocketErrno (save_errno),
				ZmqPGM_TR("SIOCGLIFNUM failed on IPv4 socket: %s"),
				sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
		closesocket (sock);
		closesocket (sock6);
		return false;
	}
	unsigned if_count = lifn.lifn_count;
	ZmqPGM_LOG_DEBUG ("ioctl(AF_INET, SIOCGLIFNUM) = %d", lifn.lifn_count);

/* nb: Sun and Apple code likes to pad the interface count here in case interfaces
 * are coming up between calls,
 */
	lifn.lifn_count += 4;

/* process all interfaces with family-agnostic ioctl, unfortunately it still
 * must be called on each family socket despite what if_tcp(7P) says.
 */
	struct lifconf lifc, lifc6;
	lifc.lifc_family = AF_INET;
	lifc.lifc_flags  = 0;
	lifc.lifc_len    = lifn.lifn_count * sizeof(struct lifreq);
	lifc.lifc_buf    = alloca (lifc.lifc_len);
	if (SOCKET_ERROR == ioctlsocket (sock, SIOCGLIFCONF, &lifc)) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromSocketErrno (save_errno),
				ZmqPGM_TR("SIOCGLIFCONF failed on IPv4 socket: %s"),
				sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
		closesocket (sock);
		closesocket (sock6);
		return false;
	}
	ZmqPGM_LOG_DEBUG ("ioctl(AF_INET, SIOCGLIFCONF) = %d (%d)", lifc.lifc_len,
	  (int)(lifc.lifc_len / sizeof(struct lifreq)));

/* repeat everything for IPv6 */
	lifn.lifn_family = AF_INET6;
	lifn.lifn_flags  = 0;
	if (SOCKET_ERROR == ioctlsocket (sock6, SIOCGLIFNUM, &lifn)) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromSocketErrno (save_errno),
				ZmqPGM_TR("SIOCGLIFNUM failed on IPv6 socket: %s"),
				sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
		closesocket (sock);
		closesocket (sock6);
		return false;
	}
	if_count += lifn.lifn_count;
	ZmqPGM_LOG_DEBUG ("ioctl(AF_INET6, SIOCGLIFNUM) = %d", lifn.lifn_count);

	lifn.lifn_count += 4;

	lifc6.lifc_family = AF_INET6;
	lifc6.lifc_flags  = 0;
	lifc6.lifc_len     = lifn.lifn_count * sizeof(struct lifreq);
	lifc6.lifc_buf     = alloca (lifc6.lifc_len);
	if (SOCKET_ERROR == ioctlsocket (sock6, SIOCGLIFCONF, &lifc6)) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromSocketErrno (save_errno),
				ZmqPGM_TR("SIOCGLIFCONF failed on IPv6 socket: %s"),
				sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
		closesocket (sock);
		closesocket (sock6);
		return false;
	}
	ZmqPGM_LOG_DEBUG ("ioctl(AF_INET6, SIOCGLIFCONF) = %d (%d)", lifc6.lifc_len,
	  (int)(lifc6.lifc_len / sizeof(struct lifreq)));

	unsigned nlifr = (lifc.lifc_len + lifc6.lifc_len) / sizeof(struct lifreq);
	if (nlifr > if_count)
		goto again;

/* alloc a contiguous block for entire list */
	struct IfAddrsStorage* ifa = calloc (nlifr, sizeof (struct IfAddrsStorage));
	ZmAssert(NULL != ifa);

	struct IfAddrsStorage* ift = ifa;
	struct lifreq* lifr      = lifc.lifc_req;
	struct lifreq* lifr_end  = (struct lifreq *)&lifc.lifc_buf[lifc.lifc_len];

	ZmAssert(uint64_t(IF_NAMESIZE) >= uint64_t(LIFNAMSIZ));

	while (lifr < lifr_end)
	{
/* name */
		ZmqPGM_LOG_DEBUG ("AF_INET/name: %s", lifr->lifr_name ? lifr->lifr_name :
		  "(null)");
		ift->_ifa.ifa_name = ift->_name;
		strncpyS (ift->_ifa.ifa_name, IF_NAMESIZE, lifr->lifr_name, _TRUNCATE);

/* flags */
		if (SOCKET_ERROR != ioctlsocket (sock, SIOCGLIFFLAGS, lifr)) {
			ift->_ifa.ifa_flags = lifr->lifr_flags;
		} else {
			ZmqPGM_WARN (ZmqPGM_TR("SIOCGLIFFLAGS failed on interface %s%s%s"),
				lifr->lifr_name ? "\"" : "", lifr->lifr_name ? lifr->lifr_name :
				  "(null)", lifr->lifr_name ? "\"" : "");
		}

/* address */
		if (SOCKET_ERROR != ioctlsocket (sock, SIOCGLIFADDR, lifr)) {
			ift->_ifa.ifa_addr = reinterpret_cast<struct sockaddr*>(&ift->_addr);
			memcpy (ift->_ifa.ifa_addr, &lifr->lifr_addr,
			  sockaddrLen((struct sockaddr*)&lifr->lifr_addr));
		} else {
			ZmqPGM_WARN (ZmqPGM_TR("SIOCGLIFADDR failed on interface %s%s%s"),
				lifr->lifr_name ? "\"" : "", lifr->lifr_name ? lifr->lifr_name :
				  "(null)", lifr->lifr_name ? "\"" : "");
		}

/* netmask */
		if (SOCKET_ERROR != ioctlsocket (sock, SIOCGLIFNETMASK, lifr)) {
			ift->_ifa.ifa_netmask =
				reinterpret_cast<struct sockaddr*>(&ift->_netmask);
#		ifdef HAVE_STRUCT_IFADDRS_IFR_NETMASK
			memcpy (ift->_ifa.ifa_netmask, &lifr->lifr_netmask,
			  sockaddrLen((struct sockaddr*)&lifr->lifr_netmask));
#		else
			memcpy (ift->_ifa.ifa_netmask, &lifr->lifr_addr,
			  sockaddrLen((struct sockaddr*)&lifr->lifr_addr));
#		endif
		} else {
			ZmqPGM_WARN (ZmqPGM_TR("SIOCGLIFNETMASK failed on interface %s%s%s"),
				lifr->lifr_name ? "\"" : "", lifr->lifr_name ? lifr->lifr_name :
				  "(null)", lifr->lifr_name ? "\"" : "");
		}

		++lifr;
		if (lifr < lifr_end) {
			ift->_ifa.ifa_next = (struct IfAddrs*)(ift + 1);
			ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
		}
	}

/* repeat everything for IPv6 */
	lifr  = lifc6.lifc_req;
	lifr_end = (struct lifreq *)&lifc6.lifc_buf[lifc6.lifc_len];

	while (lifr < lifr_end)
	{
		if (ift != ifa) {
			ift->_ifa.ifa_next = (struct IfAddrs*)(ift + 1);
			ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
		}

/* name */
		ZmqPGM_LOG_DEBUG ("AF_INET6/name: %s", lifr->lifr_name ? lifr->lifr_name :
		  "(null)");
		ift->_ifa.ifa_name = ift->_name;
		strncpyS (ift->_ifa.ifa_name, IF_NAMESIZE, lifr->lifr_name, _TRUNCATE);

/* flags */
		if (SOCKET_ERROR != ioctlsocket (sock6, SIOCGLIFFLAGS, lifr)) {
			ift->_ifa.ifa_flags = lifr->lifr_flags;
		} else {
			ZmqPGM_WARN (ZmqPGM_TR("SIOCGLIFFLAGS failed on interface %s%s%s"),
				lifr->lifr_name ? "\"" : "", lifr->lifr_name ? lifr->lifr_name :
				  "(null)", lifr->lifr_name ? "\"" : "");
		}

/* address */
		if (SOCKET_ERROR != ioctlsocket (sock6, SIOCGLIFADDR, lifr)) {
			ift->_ifa.ifa_addr = reinterpret_cast<struct sockaddr*>(&ift->_addr);
			memcpy (ift->_ifa.ifa_addr, &lifr->lifr_addr,
			  sockaddrLen((struct sockaddr*)&lifr->lifr_addr));
		} else {
			ZmqPGM_WARN (ZmqPGM_TR("SIOCGLIFADDR failed on interface %s%s%s"),
				lifr->lifr_name ? "\"" : "", lifr->lifr_name ? lifr->lifr_name :
				  "(null)", lifr->lifr_name ? "\"" : "");
		}

/* netmask */
		if (SOCKET_ERROR != ioctlsocket (sock6, SIOCGLIFNETMASK, lifr)) {
			ift->_ifa.ifa_netmask =
				reinterpret_cast<struct sockaddr*>(&ift->_netmask);
#		ifdef HAVE_STRUCT_IFADDRS_IFR_NETMASK
			memcpy (ift->_ifa.ifa_netmask, &lifr->lifr_netmask,
			  sockaddrLen((struct sockaddr*)&lifr->lifr_netmask));
#		else
			memcpy (ift->_ifa.ifa_netmask, &lifr->lifr_addr,
			  sockaddrLen((struct sockaddr*)&lifr->lifr_addr));
#		endif
		} else {
			ZmqPGM_WARN (ZmqPGM_TR("SIOCGLIFNETMASK failed on interface %s%s%s"),
				lifr->lifr_name ? "\"" : "", lifr->lifr_name ? lifr->lifr_name :
				  "(null)", lifr->lifr_name ? "\"" : "");
		}

		++lifr;
	}

	if (SOCKET_ERROR == closesocket (sock6)) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		ZmqPGM_WARN (ZmqPGM_TR("Closing IPv6 socket failed: %s"),
			sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
	}
	if (SOCKET_ERROR == closesocket (sock)) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		ZmqPGM_WARN (ZmqPGM_TR("Closing IPv4 socket failed: %s"),
			sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
	}

	*ifap = (struct IfAddrs*)ifa;
	return true;
}
#endif /* SIOCGLIFCONF */

#ifdef SIOCGIFCONF
/* Popular socket option for enumerating interfaces.  However returned
 * structure is often harded coded for IPv4 addressing and so either
 * an alternative or additional API is required for IPv6 support.
 *
 * Windows does not provide a support method for returning IPv6 addresses
 * via a socket forcing use of iphlpapi.dll APIs.
 */

static
bool
getIfAddrsNative (
	struct IfAddrs** __restrict__	ifap,
	Error**	       __restrict__	error
	)
{
	const SOCKET sock = socket (AF_INET, SOCK_DGRAM, 0);
	if (SOCKET_ERROR == sock) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromSocketErrno (save_errno),
				ZmqPGM_TR("Opening IPv4 datagram socket: %s"),
				sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
		return false;
	}

	char buf[ DEFAULT_BUFFER_SIZE ];
	struct ifconf ifc;
	ifc.ifc_buf = buf;
	ifc.ifc_len = sizeof(buf);
	if (SOCKET_ERROR == ioctlsocket (sock, SIOCGIFCONF, &ifc)) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromSocketErrno (save_errno),
				ZmqPGM_TR("SIOCGIFCONF failed on IPv4 socket: %s"),
				sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
		closesocket (sock);
		return false;
	}
	int if_count = ifc.ifc_len / sizeof(struct ifreq);

#	ifdef HAVE_IPV6_SIOCGIFADDR
/* process IPv6 interfaces */
	const SOCKET sock6 = socket (AF_INET6, SOCK_DGRAM, 0);
	if (SOCKET_ERROR == sock6) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromSocketErrno (save_errno),
				ZmqPGM_TR("Opening IPv6 datagram socket: %s"),
				sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
		closesocket (sock);
		return false;
	}

	char buf6[1024];
	struct ifconf ifc6;
	ifc6.ifc_buf = buf6;
	ifc6.ifc_len = sizeof(buf6);
	if (SOCKET_ERROR == ioctlsocket (sock6, SIOCGIFCONF, &ifc6)) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromSocketErrno (save_errno),
				ZmqPGM_TR("SIOCGIFCONF failed on IPv6 socket: %s"),
				sockStrerrorS (errbuf, sizeof (errbuf), save_errno));
		closesocket (sock);
		closesocket (sock6);
		return false;
	}
	if_count += ifc6.ifc_len / sizeof(struct ifreq);
#	endif /* HAVE_IPV6_SIOCGIFADDR */

/* alloc a contiguous block for entire list */
	struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, if_count);
	struct IfAddrsStorage* ift = ifa;
	struct IfAddrsStorage* ift_prev = NULL;
	struct ifreq *ifr  = ifc.ifc_req;
	struct ifreq *ifr_end = (struct ifreq *)&ifc.ifc_buf[ifc.ifc_len];

	ZmAssert(uint64_t(IF_NAMESIZE) >= uint64_t(sizeof(ifr->ifr_name)));

	while (ifr < ifr_end)
	{
#ifdef HAVE_SOCKADDR_SA_LEN
		size_t inc = sizeof(struct ifreq);
		if ( ifr->ifr_addr.sa_len > sizeof(ifr->ifr_addr) )
			inc += ifr->ifr_addr.sa_len - sizeof(ifr->ifr_addr);
#endif

		if ( ifr->ifr_addr.sa_family == AF_INET ||
		     ifr->ifr_addr.sa_family == AF_INET6 ) {
#	ifdef HAVE_IPV6_SIOCGIFADDR
			SOCKET s = (ifr->ifr_addr.sa_family == AF_INET) ? sock : sock6;
#else
			SOCKET s = sock;
#endif

/* name */
			ZmqPGM_LOG_DEBUG ("AF_INET%s/name:%s",
				   ifr->ifr_addr.sa_family == AF_INET6 ? "6" : "",
				   ifr->ifr_name ? ifr->ifr_name : "(null)");
			ift->_ifa.ifa_name = ift->_name;
			strncpyS (ift->_ifa.ifa_name, IF_NAMESIZE, ifr->ifr_name, _TRUNCATE);

/* address */
			ift->_ifa.ifa_addr = reinterpret_cast<struct sockaddr*>(&ift->_addr);
			memcpy (ift->_ifa.ifa_addr, &ifr->ifr_addr, sockaddrLen(&ifr->ifr_addr));

/* flags */
			if (SOCKET_ERROR != ioctlsocket (s, SIOCGIFFLAGS, ifr)) {
				ift->_ifa.ifa_flags = ifr->ifr_flags;
			} else {
				ZmqPGM_WARN (ZmqPGM_TR("SIOCGIFFLAGS failed on interface %s%s%s"),
					  ifr->ifr_name ? "\"" : "", ifr->ifr_name ? ifr->ifr_name
					    : "(null)", ifr->ifr_name ? "\"" : "");
			}

/* netmask */
			if (SOCKET_ERROR != ioctlsocket (s, SIOCGIFNETMASK, ifr)) {
				ift->_ifa.ifa_netmask =
					reinterpret_cast<struct sockaddr*>(&ift->_netmask);
#	ifdef HAVE_STRUCT_IFADDRS_IFR_NETMASK
				memcpy (ift->_ifa.ifa_netmask, &ifr->ifr_netmask,
				  sockaddrLen(&ifr->ifr_netmask));
#	else
				memcpy (ift->_ifa.ifa_netmask, &ifr->ifr_addr,
				  sockaddrLen(&ifr->ifr_addr));
#	endif
			} else {
				ZmqPGM_WARN (ZmqPGM_TR(
				  "SIOCGIFNETMASK failed on interface %s%s%s"),
					  ifr->ifr_name ? "\"" : "", ifr->ifr_name ? ifr->ifr_name
					    : "(null)", ifr->ifr_name ? "\"" : "");
			}

			ift_prev = ift;
			ift->_ifa.ifa_next = (struct IfAddrs*)(ift + 1);
			ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
		}

#ifdef HAVE_SOCKADDR_SA_LEN
		ifr = (struct ifreq *)((char *)ifr + inc);
#else
		++ifr;
#endif
	}

	if ( ift_prev )
		ift_prev->_ifa.ifa_next = NULL;

#	ifdef HAVE_IPV6_SIOCGIFADDR
	if (SOCKET_ERROR == closesocket (sock6)) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		ZmqPGM_WARN (ZmqPGM_TR("Closing IPv6 socket failed: %s"),
			sockStrerrorS (errbuf, sizeof(errbuf), save_errno));
	}
#	endif /* HAVE_IPV6_SIOCGIFADDR */

	if (SOCKET_ERROR == closesocket (sock)) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		ZmqPGM_WARN (ZmqPGM_TR("Closing IPv4 socket failed: %s"),
			sockStrerrorS (errbuf, sizeof(errbuf), save_errno));
	}

	*ifap = (struct IfAddrs*)ifa;
	return true;
}
#endif /* SIOCLIFCONF */

#if defined(_WIN32)
static inline
void*
heapAlloc (
	const size_t	n_bytes
	)
{
#	ifdef USE_HEAPALLOC
/* Does not appear very safe with re-entrant calls on XP */
	return HeapAlloc (GetProcessHeap(), HEAP_GENERATE_EXCEPTIONS, n_bytes);
#	else
	return memAlloc (n_bytes);
#	endif
}

static inline
void
heapFree (
	void*		mem
	)
{
#	ifdef USE_HEAPALLOC
	HeapFree (GetProcessHeap(), 0, mem);
#	else
	memFree (mem);
#	endif
}

/* NB: IP_ADAPTER_INFO size varies size due to sizeof (time_t), the API assumes
 * 4-byte datatype whilst compiler uses an 8-byte datatype.  Size can be forced
 * with -D_USE_32BIT_TIME_T with side effects to everything else.
 *
 * Only supports IPv4 addressing similar to SIOCGIFCONF socket option.
 *
 * Interfaces that are not "operationally up" will return the address 0.0.0.0,
 * this includes adapters with static IP addresses but with disconnected cable.
 * This is documented under the GetIpAddrTable API.  Interface status can only
 * be determined by the address, a separate flag is introduced with the
 * GetAdapterAddresses API.
 *
 * The IPv4 loopback interface is not included.
 *
 * Available in Windows 2000 and Wine 1.0.
 */

static
bool
getadaptersinfo (
	struct IfAddrs** __restrict__	ifap,
	Error**	       __restrict__	error
	)
{
	DWORD dwRet;
	ULONG ulOutBufLen = DEFAULT_BUFFER_SIZE;
	PIP_ADAPTER_INFO pAdapterInfo = NULL;
	PIP_ADAPTER_INFO pAdapter = NULL;

/* loop to handle interfaces coming online causing a buffer overflow
 * between first call to list buffer length and second call to enumerate.
 */
	for (unsigned i = MAX_TRIES; i; i--)
	{
		ZmqPGM_LOG_DEBUG ("IP_ADAPTER_INFO buffer length %lu bytes.", ulOutBufLen);
		pAdapterInfo = (IP_ADAPTER_INFO*)heapAlloc (ulOutBufLen);
		dwRet = GetAdaptersInfo (pAdapterInfo, &ulOutBufLen);
		if (ERROR_BUFFER_OVERFLOW == dwRet) {
			heapFree (pAdapterInfo);
			pAdapterInfo = NULL;
		} else {
			break;
		}
	}

	switch (dwRet) {
	case ERROR_SUCCESS:	/* NO_ERROR */
		break;
	case ERROR_BUFFER_OVERFLOW:
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				ZmqPGM_ERROR_NOBUFS,
				ZmqPGM_TR("GetAdaptersInfo repeatedly failed with "
				  "ERROR_BUFFER_OVERFLOW."));
		if (pAdapterInfo)
			heapFree (pAdapterInfo);
		return false;
	default:
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromWinErrno (dwRet),
				ZmqPGM_TR("GetAdaptersInfo failed: %s"),
				adapterStrerror (dwRet));
		if (pAdapterInfo)
			heapFree (pAdapterInfo);
		return false;
	}

/* count valid adapters */
	int n = 0, k = 0;
	for (pAdapter = pAdapterInfo;
		 pAdapter;
		 pAdapter = pAdapter->Next)
	{
		for (IP_ADDR_STRING *pIPAddr = &pAdapter->IpAddressList;
			 pIPAddr;
			 pIPAddr = pIPAddr->Next)
		{
/* skip null adapters */
			if (strlen (pIPAddr->IpAddress.String) == 0)
				continue;
			++n;
		}
	}

	ZmqPGM_LOG_DEBUG ("GetAdaptersInfo() discovered %d interfaces.", n);

/* contiguous block for adapter list */
	struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
	struct IfAddrsStorage* ift = ifa;

/* now populate list */
	for (pAdapter = pAdapterInfo;
		 pAdapter;
		 pAdapter = pAdapter->Next)
	{
		for (IP_ADDR_STRING *pIPAddr = &pAdapter->IpAddressList;
			 pIPAddr;
			 pIPAddr = pIPAddr->Next)
		{
/* skip null adapters */
			if (strlen (pIPAddr->IpAddress.String) == 0)
				continue;

/* address */
			ift->_ifa.ifa_addr = reinterpret_cast<struct sockaddr*>(&ift->_addr);
			ZmAssert(1 == sockaddrPton (pIPAddr->IpAddress.String,
			  ift->_ifa.ifa_addr));

/* name */
			ZmqPGM_LOG_DEBUG ("name:%s IPv4 index:%lu",
				pAdapter->AdapterName, pAdapter->Index);
			ift->_ifa.ifa_name = ift->_name;
			strncpyS (ift->_ifa.ifa_name, IF_NAMESIZE, pAdapter->AdapterName,
			  _TRUNCATE);

/* flags: assume up, broadcast and multicast */
			ift->_ifa.ifa_flags = IFF_UP | IFF_BROADCAST | IFF_MULTICAST;
			if (pAdapter->Type == MIB_IF_TYPE_LOOPBACK)
				ift->_ifa.ifa_flags |= IFF_LOOPBACK;

/* netmask */
			ift->_ifa.ifa_netmask =
				reinterpret_cast<struct sockaddr*>(&ift->_netmask);
			ZmAssert(1 == sockaddrPton (pIPAddr->IpMask.String,
			  ift->_ifa.ifa_netmask));

/* next */
			if (k++ < (n - 1)) {
				ift->_ifa.ifa_next = (struct IfAddrs*)(ift + 1);
				ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
			}
		}
	}

	if (pAdapterInfo)
		heapFree (pAdapterInfo);
	*ifap = (struct IfAddrs*)ifa;
	return true;
}

/* Supports both IPv4 and IPv6 addressing.  The size of IP_ADAPTER_ADDRESSES
 * changes between Windows XP, XP SP1, and Vista with additional members.
 *
 * Interfaces that are not "operationally up" will typically return a host
 * IP address with the defined IPv4 link-local prefix 169.254.0.0/16.
 * Adapters with a static configured IP address but down will return both
 * the IPv4 link-local prefix and the static address.
 *
 * It is easier to say "not up" rather than "down" as this API returns six
 * effective down status values: down, testing, unknown, dormant, not present,
 * and lower layer down.
 *
 * Available in Windows XP and Wine 1.3.
 */

static
bool
getadaptersaddresses (
	struct IfAddrs** __restrict__	ifap,
	Error**	       __restrict__	error
	)
{
	DWORD dwSize = DEFAULT_BUFFER_SIZE, dwRet;
	IP_ADAPTER_ADDRESSES *pAdapterAddresses = NULL, *adapter;

/* loop to handle interfaces coming online causing a buffer overflow
 * between first call to list buffer length and second call to enumerate.
 */
	for (unsigned i = MAX_TRIES; i; i--)
	{
		ZmqPGM_LOG_DEBUG ("IP_ADAPTER_ADDRESSES buffer length %lu bytes.", dwSize);
		pAdapterAddresses = (IP_ADAPTER_ADDRESSES*)heapAlloc (dwSize);
		dwRet = GetAdaptersAddresses (AF_UNSPEC,
/* requires Windows XP SP1 */
						GAA_FLAG_INCLUDE_PREFIX |
						GAA_FLAG_SKIP_ANYCAST |
						GAA_FLAG_SKIP_DNS_SERVER |
						GAA_FLAG_SKIP_FRIENDLY_NAME |
						GAA_FLAG_SKIP_MULTICAST,
						NULL,
						pAdapterAddresses,
						&dwSize);
		if (ERROR_BUFFER_OVERFLOW == dwRet) {
			heapFree (pAdapterAddresses);
			pAdapterAddresses = NULL;
		} else {
			break;
		}
	}

	switch (dwRet) {
	case ERROR_SUCCESS:
		break;
	case ERROR_BUFFER_OVERFLOW:
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				ZmqPGM_ERROR_NOBUFS,
				ZmqPGM_TR("GetAdaptersAddresses repeatedly failed with "
				  "ERROR_BUFFER_OVERFLOW."));
		if (pAdapterAddresses)
			heapFree (pAdapterAddresses);
		return false;
	default:
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromWinErrno (dwRet),
				ZmqPGM_TR("GetAdaptersAddresses failed: %s"),
				adapterStrerror (dwRet));
		if (pAdapterAddresses)
			heapFree (pAdapterAddresses);
		return false;
	}

/* count valid adapters */
	int n = 0, k = 0;
	for (adapter = pAdapterAddresses;
		 adapter;
		 adapter = adapter->Next)
	{
		for (IP_ADAPTER_UNICAST_ADDRESS *unicast = adapter->FirstUnicastAddress;
			 unicast;
			 unicast = unicast->Next)
		{
/* ensure IP adapter */
			if (AF_INET != unicast->Address.lpSockaddr->sa_family &&
			    AF_INET6 != unicast->Address.lpSockaddr->sa_family)
			{
				continue;
			}

			++n;
		}
	}

/* contiguous block for adapter list */
	struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
	struct IfAddrsStorage* ift = ifa;

/* now populate list */
	for (adapter = pAdapterAddresses;
		 adapter;
		 adapter = adapter->Next)
	{
		int unicastIndex = 0;
		for (IP_ADAPTER_UNICAST_ADDRESS *unicast = adapter->FirstUnicastAddress;
			 unicast;
			 unicast = unicast->Next, ++unicastIndex)
		{
/* ensure IP adapter */
			if (AF_INET != unicast->Address.lpSockaddr->sa_family &&
			    AF_INET6 != unicast->Address.lpSockaddr->sa_family)
			{
				continue;
			}

/* address */
			ift->_ifa.ifa_addr = reinterpret_cast<struct sockaddr*>(&ift->_addr);
			memcpy (ift->_ifa.ifa_addr, unicast->Address.lpSockaddr,
			  unicast->Address.iSockaddrLength);

/* name */
			ZmqPGM_LOG_DEBUG ("name:%s IPv4 index:%lu IPv6 index:%lu",
				adapter->AdapterName, adapter->IfIndex, adapter->Ipv6IfIndex);
			ift->_ifa.ifa_name = ift->_name;
			strncpyS (ift->_ifa.ifa_name, IF_NAMESIZE, adapter->AdapterName,
			  _TRUNCATE);

/* flags */
			ift->_ifa.ifa_flags = 0;
			if (IfOperStatusUp == adapter->OperStatus)
				ift->_ifa.ifa_flags |= IFF_UP;
			if (IF_TYPE_SOFTWARE_LOOPBACK == adapter->IfType)
				ift->_ifa.ifa_flags |= IFF_LOOPBACK;
			if (!(adapter->Flags & IP_ADAPTER_NO_MULTICAST))
				ift->_ifa.ifa_flags |= IFF_MULTICAST;

/* netmask */
			ift->_ifa.ifa_netmask =
				reinterpret_cast<struct sockaddr*>(&ift->_netmask);

/* pre-Vista must hunt for matching prefix in linked list, otherwise use
 * OnLinkPrefixLength from IP_ADAPTER_UNICAST_ADDRESS structure.
 * FirstPrefix requires Windows XP SP1, from SP1 to pre-Vista provides a
 * single adapter prefix for each IP address.  Vista and later provides
 * host IP address prefix, subnet IP address, and subnet broadcast IP
 * address.  In addition there is a multicast and broadcast address prefix.
 */
			ULONG prefixLength = 0;

#if defined( _WIN32 ) && ( _WIN32_WINNT >= 0x0600 )
/* For a unicast IPv4 address, any value greater than 32 is an illegal
 * value. For a unicast IPv6 address, any value greater than 128 is an
 * illegal value. A value of 255 is commonly used to represent an illegal
 * value.
 *
 * Windows 7 SP1 returns 64 for Teredo links which is incorrect.
 */

#define IN6_IS_ADDR_TEREDO(addr) \
	(((const uint32_t *)(addr))[0] == ZuBE<uint32_t> (0x20010000))

			if (AF_INET6 == unicast->Address.lpSockaddr->sa_family &&
/* TunnelType only applies to one interface on the adapter and no
 * convenient method is provided to determine which.
 */
				TUNNEL_TYPE_TEREDO == adapter->TunnelType &&
/* Test the interface with the known Teredo network prefix.
 */
				IN6_IS_ADDR_TEREDO( &((struct sockaddr_in6*)(
				  unicast->Address.lpSockaddr))->sin6_addr) &&
/* Test that this version is actually wrong, subsequent releases from Microsoft
 * may resolve the issue.
 */
				32 != unicast->OnLinkPrefixLength)
			{
				ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,
				  ZmqPGM_TR("IPv6 Teredo tunneling adapter %s prefix length is "
				  "an illegal value %lu, overriding to 32."),
					adapter->AdapterName,
					unicast->OnLinkPrefixLength);
				prefixLength = 32;
			}
			else
				prefixLength = unicast->OnLinkPrefixLength;
#else
/* The order of linked IP_ADAPTER_UNICAST_ADDRESS structures pointed to by
 * the FirstUnicastAddress member does not have any relationship with the
 * order of linked IP_ADAPTER_PREFIX structures pointed to by the FirstPrefix
 * member.
 *
 * Example enumeration:
 *    [ no subnet ]
 *   ::1/128            - address
 *   ff00::%1/8         - multicast (no IPv6 broadcast)
 *   127.0.0.0/8        - subnet
 *   127.0.0.1/32       - address
 *   127.255.255.255/32 - subnet broadcast
 *   224.0.0.0/4        - multicast
 *   255.255.255.255/32 - broadcast
 *
 * Which differs from most adapters listing three IPv6:
 *   fe80::%10/64       - subnet
 *   fe80::51e9:5fe5:4202:325a%10/128 - address
 *   ff00::%10/8        - multicast
 *
 * !IfOperStatusUp IPv4 addresses are skipped:
 *   fe80::%13/64       - subnet
 *   fe80::d530:946d:e8df:8c91%13/128 - address
 *   ff00::%13/8        - multicast
 *    [ no subnet  ]
 *    [ no address ]
 *   224.0.0.0/4        - multicast
 *   255.255.255.255/32 - broadcast
 *
 * On PTP links no multicast or broadcast addresses are returned:
 *    [ no subnet ]
 *   fe80::5efe:10.203.9.30/128 - address
 *    [ no multicast ]
 *    [ no multicast ]
 *    [ no broadcast ]
 *
 * Active primary IPv6 interfaces are a bit overloaded:
 *   ::/0               - default route
 *   2001::/32          - global subnet
 *   2001:0:4137:9e76:2443:d6:ba87:1a2a/128 - global address
 *   fe80::/64          - link-local subnet
 *   fe80::2443:d6:ba87:1a2a/128 - link-local address
 *   ff00::/8           - multicast
 */

#define IN_LINKLOCAL(a)	((((uint32_t) (a)) & 0xaffff0000) == 0xa9fe0000)

			for (IP_ADAPTER_PREFIX *prefix = adapter->FirstPrefix;
				prefix;
				prefix = prefix->Next)
			{
				LPSOCKADDR lpSockaddr = prefix->Address.lpSockaddr;
				if (lpSockaddr->sa_family !=
				  unicast->Address.lpSockaddr->sa_family)
					continue;
/* special cases */
/* RFC2863: IPv4 interface not up */
				if (AF_INET == lpSockaddr->sa_family &&
					adapter->OperStatus != IfOperStatusUp)
				{
/* RFC3927: link-local IPv4 always has 16-bit CIDR */
					if (IN_LINKLOCAL( ZuBE<uint32_t> (((struct sockaddr_in*)(
					  unicast->Address.lpSockaddr))->sin_addr.s_addr)))
					{
						ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,
						  ZmqPGM_TR("Assuming 16-bit prefix length for "
						  "link-local IPv4 adapter %s."),
							adapter->AdapterName);
						prefixLength = 16;
					}
					else
					{
						ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,
						  ZmqPGM_TR("Prefix length unavailable for IPv4 "
						  "adapter %s."),
							adapter->AdapterName);
					}
					break;
				}
/* default IPv6 route */
				if (AF_INET6 == lpSockaddr->sa_family &&
					0 == prefix->PrefixLength &&
					IN6_IS_ADDR_UNSPECIFIED( &((struct sockaddr_in6*)(
					  lpSockaddr))->sin6_addr))
				{
					ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,
					  ZmqPGM_TR("Ingoring unspecified address prefix on IPv6 "
					  "adapter %s."),
						adapter->AdapterName);
					continue;
				}
/* Assume unicast address for first prefix of operational adapter */
				if (AF_INET == lpSockaddr->sa_family)
					ZmAssert(!IN_MULTICAST( ZuBE<uint32_t> (((struct
					  sockaddr_in*)(lpSockaddr))->sin_addr.s_addr)));
				if (AF_INET6 == lpSockaddr->sa_family)
					ZmAssert(!IN6_IS_ADDR_MULTICAST( &((struct sockaddr_in6*)(
					  lpSockaddr))->sin6_addr));
/* Assume subnet or host IP address for XP backward compatibility */

				prefixLength = prefix->PrefixLength;
				break;
			}
#endif /* defined( _WIN32 ) && ( _WIN32_WINNT >= 0x0600 ) */

/* map prefix to netmask */
			ift->_ifa.ifa_netmask->sa_family = unicast->Address.lpSockaddr->sa_family;
			switch (unicast->Address.lpSockaddr->sa_family) {
			case AF_INET:
				if (0 == prefixLength || prefixLength > 32) {
					ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,
					  ZmqPGM_TR("IPv4 adapter %s prefix length is an illegal "
					  "value %lu, overriding to 32."),
						adapter->AdapterName,
						prefixLength);
					prefixLength = 32;
				}
#if defined( _WIN32) && ( _WIN32_WINNT >= 0x0600 )
/* Added in Vista, but no IPv6 equivalent. */
				{
				ULONG Mask;
				ConvertLengthToIpv4Mask (prefixLength, &Mask);
				((struct sockaddr_in*)ift->_ifa.ifa_netmask)->sin_addr.s_addr =
				  Mask;	/* network order */
				}
#else
/* NB: left-shift of full bit-width is undefined in C standard. */
				((struct sockaddr_in*)ift->_ifa.ifa_netmask)->sin_addr.s_addr =
				  ZuBE<uint32_t>( 0xffffffffU << ( 32 - prefixLength ) );
#endif
				break;

			case AF_INET6:
				if (0 == prefixLength || prefixLength > 128) {
					ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,
					  ZmqPGM_TR("IPv6 adapter %s prefix length is an illegal "
					  "value %lu, overriding to 128."),
						adapter->AdapterName,
						prefixLength);
					prefixLength = 128;
				}
				for (LONG i = prefixLength, j = 0; i > 0; i -= 8, ++j)
				{
					auto mask = (struct sockaddr_in6*)ift->_ifa.ifa_netmask;
					mask->sin6_addr.s6_addr[j] = i >= 8 ?
					  0xff : (ULONG)((0xffU << (8 - i)) & 0xffU);
				}
				break;
			}

/* next */
			if (k++ < (n - 1)) {
				ift->_ifa.ifa_next = (struct IfAddrs*)(ift + 1);
				ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
			}
		}
	}

	if (pAdapterAddresses)
		heapFree (pAdapterAddresses);
	*ifap = (struct IfAddrs*)ifa;
	return true;
}
#endif /* _WIN32 */
#if defined( HAVE_GETIFADDRS )
static
bool
getIfAddrsNative (
	struct IfAddrs** __restrict__	ifap,
	Error**	       __restrict__	error
	)
{
	struct ifaddrs *_ifap, *_ifa;
	const int e = getifaddrs (&_ifap);
	if (-1 == e) {
		char errbuf[1024];
		setError (error,
				ZmqPGM_ERROR_DOMAIN_IF,
				errorFromErrno (errno),
				ZmqPGM_TR("getifaddrs failed: %s"),
				strerrorS (errbuf, sizeof (errbuf), errno));
		return false;
	}

	int n = 0, k = 0;
	for (_ifa = _ifap; _ifa; _ifa = _ifa->ifa_next)
		++n;

	struct IfAddrsStorage* ifa = ZmqPGM_NEW0 (struct IfAddrsStorage, n);
	struct IfAddrsStorage* ift = ifa;
	for (_ifa = _ifap; _ifa; _ifa = _ifa->ifa_next)
	{
/* ensure IP adapter */
		if (NULL == _ifa->ifa_addr ||
		      (_ifa->ifa_addr->sa_family != AF_INET &&
		       _ifa->ifa_addr->sa_family != AF_INET6) )
		{
			continue;
		}

/* address */
		ift->_ifa.ifa_addr = reinterpret_cast<struct sockaddr*>(&ift->_addr);
		memcpy (ift->_ifa.ifa_addr, _ifa->ifa_addr, sockaddrLen (_ifa->ifa_addr));

/* name */
		ift->_ifa.ifa_name = ift->_name;
		strncpyS (ift->_ifa.ifa_name, IF_NAMESIZE, _ifa->ifa_name, _TRUNCATE);

/* flags */
		ift->_ifa.ifa_flags = _ifa->ifa_flags;

/* netmask */
		ift->_ifa.ifa_netmask =
			reinterpret_cast<struct sockaddr*>(&ift->_netmask);
		memcpy (ift->_ifa.ifa_netmask, _ifa->ifa_netmask,
		  sockaddrLen (_ifa->ifa_netmask));

/* next */
		if (k++ < (n - 1)) {
			ift->_ifa.ifa_next = (struct IfAddrs*)(ift + 1);
			ift = (struct IfAddrsStorage*)(ift->_ifa.ifa_next);
		}
	}
	freeifaddrs (_ifap);
	*ifap = (struct IfAddrs*)ifa;
	return true;
}
#endif /* HAVE_GETIFADDRS */

/* returns TRUE on success setting ifap to a linked list of system interfaces,
 * returns FALSE on failure and sets error appropriately.
 */

bool
getIfAddrs (
	struct IfAddrs** __restrict__ ifap,
	Error**	       __restrict__ error
	)
{
	ZmAssert(NULL != ifap);

	ZmqPGM_LOG_DEBUG ("pgm_getifaddrs (ifap:%p error:%p)",
		(void*)ifap, (void*)error);

#if defined( HAVE_GETIFADDRS )
	return getIfAddrsNative (ifap, error);
#elif defined( _WIN32 )
	return getadaptersaddresses (ifap, error);
#elif defined( SIOCGLIFCONF )
	return getlifaddrs (ifap, error);
#elif defined( SIOCGIFCONF )
	return getIfAddrsNative (ifap, error);
#else
#	error "Unsupported interface enumeration on this platform."
#endif /* !HAVE_GETIFADDRS */
}

void
freeifaddrs (
	struct IfAddrs*	ifa
	)
{
	if (!(NULL != ifa)) return;

	memFree (ifa);
}

/* eof */

} // namespace Zmq::PGMImpl
