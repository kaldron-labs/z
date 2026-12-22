/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * portable error reporting.
 *
 * Copyright (c) 2010 Miru Limited.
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

#ifndef ZmqPGMError_HH
#define ZmqPGMError_HH

namespace Zmq::PGMImpl { struct Error; }

#include <zof/ZtString.hh>

#include <pgm/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

/* error domains */
enum
{
	ZmqPGM_ERROR_DOMAIN_IF,		/* interface and host */
	ZmqPGM_ERROR_DOMAIN_PACKET,
	ZmqPGM_ERROR_DOMAIN_RECV,
	ZmqPGM_ERROR_DOMAIN_TIME,
	ZmqPGM_ERROR_DOMAIN_SOCKET,
	ZmqPGM_ERROR_DOMAIN_ENGINE,
	ZmqPGM_ERROR_DOMAIN_HTTP,
	ZmqPGM_ERROR_DOMAIN_SNMP
};

/* error codes */
enum
{
	/* Derived from errno, eai_errno, etc */
	ZmqPGM_ERROR_ADDRFAMILY,		/* EAI_ADDRFAMILY */
	ZmqPGM_ERROR_AFNOSUPPORT,		/* EAI_FAMILY */
	ZmqPGM_ERROR_AGAIN,
	ZmqPGM_ERROR_BADE,			/* ERROR_INVALID_DATA */
	ZmqPGM_ERROR_BADF,
	ZmqPGM_ERROR_BOUNDS,		/* sequence out-of-bounds */
	ZmqPGM_ERROR_CKSUM,		/* pkt cksum incorrect */
	ZmqPGM_ERROR_CONNRESET,
	ZmqPGM_ERROR_FAIL,			/* EAI_FAIL */
	ZmqPGM_ERROR_FAULT,
	ZmqPGM_ERROR_INPROGRESS,		/* WSAEINPROGRESS */
	ZmqPGM_ERROR_INTR,
	ZmqPGM_ERROR_INVAL,
	ZmqPGM_ERROR_MFILE,
	ZmqPGM_ERROR_NFILE,
	ZmqPGM_ERROR_NOBUFS,		/* ERROR_BUFFER_OVERFLOW */
	ZmqPGM_ERROR_NODATA,		/* EAI_NODATA */
	ZmqPGM_ERROR_NODEV,
	ZmqPGM_ERROR_NOENT,
	ZmqPGM_ERROR_NOMEM,
	ZmqPGM_ERROR_NONAME,		/* EAI_NONAME */
	ZmqPGM_ERROR_NONET,
	ZmqPGM_ERROR_NOPROTOOPT,
	ZmqPGM_ERROR_NOSYS,		/* ERROR_NOT_SUPPORTED */
	ZmqPGM_ERROR_NOTUNIQ,
	ZmqPGM_ERROR_NXIO,
	ZmqPGM_ERROR_PERM,
	ZmqPGM_ERROR_PROCLIM,		/* WSAEPROCLIM */
	ZmqPGM_ERROR_PROTO,
	ZmqPGM_ERROR_RANGE,
	ZmqPGM_ERROR_SERVICE,		/* EAI_SERVICE */
	ZmqPGM_ERROR_SOCKTNOSUPPORT,	/* EAI_SOCKTYPE */
	ZmqPGM_ERROR_SYSNOTAREADY,		/* WSASYSNOTAREADY */
	ZmqPGM_ERROR_SYSTEM,		/* EAI_SYSTEM */
	ZmqPGM_ERROR_VERNOTSUPPORTED,	/* WSAVERNOTSUPPORTED */
	ZmqPGM_ERROR_XDEV,

	ZmqPGM_ERROR_FAILED		/* generic error */
};

struct Error : ZmHeap<Error> {
	friend ZuStringT<"Zmq.PGM.Error"> ZmHeapID(Error*);
	using Text = ZtString<ZtStringHeapID<"Zmq.PGM.ErrorText">>;
	int		domain;
	int		code;
	Text		message;
};

void errorFree (Error*);
void setError (Error**__restrict__, const int, const int, const char*__restrict__,
  ...) __attribute__((format(printf, 4, 5)));
void propagateError (Error**__restrict__, Error*__restrict__);
void clearError (Error**);
void prefixError (Error**__restrict__, const char*__restrict__, ...) __attribute__((format(printf,
  2, 3)));

int errorFromErrno (const int) ;
int errorFromHErrno (const int) ;
int errorFromEaiErrno (const int, const int) ;
int errorFromWsaErrno (const int) ;
int errorFromWinErrno (const int) ;

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMError_HH */
