/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * struct sockaddr functions independent of in or in6.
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

#ifndef ZmqPGMSockaddr__HH
#define ZmqPGMSockaddr__HH

#if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
#	error "Only <ZmqPGMFramework_.hh> can be included directly."
#endif


#ifndef _WIN32
#	include <sys/types.h>
#	include <sys/socket.h>
#	include <netdb.h>
#endif
#if defined( __APPLE__ ) || defined( __FreeBSD__ ) || defined(_AIX) || defined(__NetBSD__)
/* incomplete RFC 3678 API support */
#	include <pgm/ZmqPGMNetTypes.hh>
#endif
#include <pgm/ZmqPGMTypes.hh>
#include <impl/ZmqPGMSecurity_.hh>
#include <impl/ZmqPGMWsaError_.hh>

namespace Zmq::PGMImpl {

/* fallback values where not directly supported */
#ifndef MSG_DONTWAIT
#	define MSG_DONTWAIT		0
#endif
#ifndef MSG_ERRQUEUE
#	define MSG_ERRQUEUE		0x2000
#endif

#ifndef _WIN32
#	define SOCKET				int
#	define INVALID_SOCKET			(int)-1
#	define SOCKET_ERROR			(int)-1
#	define ZmqPGM_SOCK_EAGAIN			EAGAIN
#	define ZmqPGM_SOCK_ECONNRESET		ECONNRESET
#	define ZmqPGM_SOCK_EHOSTUNREACH		EHOSTUNREACH
#	define ZmqPGM_SOCK_EINTR			EINTR
#	define ZmqPGM_SOCK_EINVAL			EINVAL
#	define ZmqPGM_SOCK_ENETUNREACH		ENETUNREACH
#	define ZmqPGM_SOCK_ENOBUFS			ENOBUFS
#	define closesocket			close
#	define ioctlsocket			ioctl
#	define errorFromSocketErrno	errorFromErrno

static inline
int
ZmqPGM_GET_LAST_SOCK_ERROR (void)
{
	return errno;
}

static inline
void
ZmqPGM_SET_LAST_SOCK_ERROR (int errnum)
{
	errno = errnum;
}

static inline
char*
sockStrerrorS (char *buffer, size_t size, int errnum)
{
	return strerrorS (buffer, size, errnum);
}

static inline
char*
gaiStrerrorS (char* buffer, size_t size, int errnum)
{
	strncpyS (buffer, size, gai_strerror (errnum), _TRUNCATE);
	return buffer;
}

#else
#	define ZmqPGM_SOCK_EAGAIN			WSAEWOULDBLOCK
#	define ZmqPGM_SOCK_ECONNRESET		WSAECONNRESET
#	define ZmqPGM_SOCK_EHOSTUNREACH		WSAEHOSTUNREACH
#	define ZmqPGM_SOCK_EINTR			WSAEINTR
#	define ZmqPGM_SOCK_EINVAL			WSAEINVAL
#	define ZmqPGM_SOCK_ENETUNREACH		WSAENETUNREACH
#	define ZmqPGM_SOCK_ENOBUFS			WSAENOBUFS
#	define ZmqPGM_GET_LAST_SOCK_ERROR()	WSAGetLastError()
#	define ZmqPGM_SET_LAST_SOCK_ERROR(e)	WSASetLastError(e)
#	define errorFromSocketErrno	errorFromWsaErrno

static inline
char*
sockStrerrorS (char *buffer, size_t size, int errnum)
{
	strncpyS (buffer, size, wsastrerror (errnum), _TRUNCATE);
	return buffer;
}

static inline
char*
gaiStrerrorS (char* buffer, size_t size, int errnum)
{
/* Windows maps EAI error codes onto WSA error codes */
	return sockStrerrorS (buffer, size, errnum);
}

#endif

 sa_family_t sockaddrFamily (const struct sockaddr* sa);
 in_port_t sockaddrPort (const struct sockaddr* sa);
 socklen_t sockaddrLen (const struct sockaddr* sa);
 socklen_t sockaddrStorageLen (const struct sockaddr_storage* ss);
 uint8_t sockaddrPrefixlen (const struct sockaddr* sa);
 uint32_t sockaddrScopeId (const struct sockaddr* sa);
 int sockaddrNtop (const struct sockaddr*__restrict__ sa, char*__restrict__ dst, size_t ulen);
 int sockaddrPton (const char*__restrict__ src, struct sockaddr*__restrict__ dst);
 int sockaddrIsAddrMulticast (const struct sockaddr* sa);
 int sockaddrIsAddrUnspecified (const struct sockaddr* sa);
 int sockaddrCmp (const struct sockaddr*__restrict__ sa1, const struct sockaddr*__restrict__ sa2);
 const char* inetNtop (int af, const void*__restrict__ src, char*__restrict__ dst,
   socklen_t size);
 int inetPton (int af, const char*__restrict__ src, void*__restrict__ dst);

 int nlaToSockAddr (const void*__restrict__ nla, struct sockaddr*__restrict__ sa);
 int sockaddrToNla (const struct sockaddr*__restrict__ sa, void*__restrict__ nla);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMSockaddr__HH */
