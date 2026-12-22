/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * global session ID helper functions.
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
#ifndef _WIN32
#	include <netdb.h>
#endif
#include <zof/ZmLocal.hh>
#include <zof/ZmRandom.hh>

#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

//#define GSI_DEBUG


/* create a GSI based on md5 of a user provided data block.
 *
 * returns TRUE on success, returns FALSE on error and sets error appropriately,
 */

bool
GSI::create_from_data(
	const uint8_t* __restrict__	data,
	const size_t		length
	)
{
	if (!(NULL != data)) return false;
	if (!(length > 0)) return false;

	struct MD5 ctx;
	char resblock[16];
	ctx.init_ctx();
	ctx.process_bytes(data, length);
	ctx.finish_ctx(resblock);
	memcpy (this, resblock + 10, 6);
	return true;
}

bool
GSI::create_from_string(
	const char* __restrict__ str,
	ssize_t	     	     length		/* -1 for NULL terminated */
	)
{
	if (!(NULL != str)) return false;

	if (length < 0)
		length = strlen (str);

	return create_from_data((const uint8_t*)str, length);
}

/* create a global session ID as recommended by the PGM draft specification using
 * low order 48 bits of md5 of the hostname.
 *
 * returns TRUE on success, returns FALSE on error and sets error appropriately,
 */

bool
GSI::create_from_hostname(
	Error** __restrict__ error
	)
{

/* POSIX gethostname silently fails if the buffer is too short.  We use NI_MAXHOST
 * as the highest common denominator, at 1025 bytes including terminating null byte.
 *
 * WinSock namespace providers have a 256 byte limit (MSDN), DNS names are limited to
 * 63 bytes per component, and 15 bytes for NetBIOS names (MAX_COMPUTERNAME_LENGTH).
 *   http://msdn.microsoft.com/en-us/library/ms738527(v=VS.85).aspx
 *   http://msdn.microsoft.com/en-us/library/ms724220(VS.85).aspx
 * SUSv2 guarantees 255 bytes (excluding terminating null byte).
 * POSIX.1-2001 guarantees HOST_NAME_MAX, on Linux is defined to 64.
 */
	char hostname[NI_MAXHOST];
	int retval = gethostname (hostname, sizeof (hostname));
	if (0 != retval) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
			     ZmqPGM_ERROR_DOMAIN_IF,
			     errorFromSocketErrno (save_errno),
			     ZmqPGM_TR("Resolving hostname: %s"),
			     sockStrerrorS (errbuf, sizeof (errbuf), save_errno)
				);
		return false;
	}

/* force a trailing null byte */
	hostname[NI_MAXHOST - 1] = '\0';

	return create_from_string(hostname, -1);
}

/* create a global session ID based on the IP address.
 *
 * returns TRUE on succcess, returns FALSE on error and sets error.
 */

bool
GSI::create_from_addr(
	Error** __restrict__ error
	)
{
	char hostname[NI_MAXHOST];
	struct addrinfo hints, *res = NULL;


	int retval = gethostname (hostname, sizeof(hostname));
	if (0 != retval) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
			     ZmqPGM_ERROR_DOMAIN_IF,
			     errorFromSocketErrno (save_errno),
			     ZmqPGM_TR("Resolving hostname: %s"),
			     sockStrerrorS (errbuf, sizeof (errbuf), save_errno)
				);
		return false;
	}
	memset (&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_flags = AI_ADDRCONFIG;
	retval = getaddrinfo (hostname, NULL, &hints, &res);
	if (0 != retval) {
		char errbuf[1024];
		setError (error,
			     ZmqPGM_ERROR_DOMAIN_IF,
			     errorFromEaiErrno (retval, errno),
			     ZmqPGM_TR("Resolving hostname address: %s"),
			     gaiStrerrorS (errbuf, sizeof (errbuf), retval));
		return false;
	}
/* NB: getaddrinfo may return multiple addresses, one per interface & family, only the first
 * return result is used.  The sorting order of the list defined by RFC 3484 and /etc/gai.conf
 */
	memcpy (this, &((struct sockaddr_in*)(res->ai_addr))->sin_addr, sizeof(struct in_addr));
	freeaddrinfo (res);
	auto random = ZmLocal(ZmRandom);
	const uint16_t random_val = random->randInt(UINT16_MAX - 1);
	memcpy ((uint8_t*)this + sizeof(struct in_addr), &random_val, sizeof(random_val));
	return true;
}

bool
GSI::equals(const GSI& other) const
{
	return ZuCmp<ZuBSpan>::equals(ZuBSpan{identifier}, ZuBSpan{other.identifier});
}

} // namespace Zmq::PGMImpl
