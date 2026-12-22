/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Portable advanced error reporting.  In addition to a basic error code
 * this module provides a domain code and a textual description of the error.
 * Text is localised per gettext() configuration and hence is generally
 * limited to one language per process and an application restart is required
 * to read updated catalogue translations.
 *
 * Copyright (c) 2010-2011 Miru Limited.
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
#ifndef _WIN32
#	include <netdb.h>
#endif
#include <impl/ZmqPGMI18n_.hh>
#include <new>

#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

//#define ERROR_DEBUG


#define ERROR_OVERWRITTEN_WARNING \
  "pgm_error_t set over the top of a previous pgm_error_t or uninitialized memory.\n" \
	       "This indicates a bug. You must ensure an error is NULL before it's set.\n" \
	       "The overwriting error message was: %s"

static Error* errorNewValist (const int, const int, const char*,
  va_list) __attribute__((format(printf, 3, 0)));


static
Error*
errorNewValist (
	const int		error_domain,
	const int		error_code,
	const char*		format,
	va_list			args
	)
{
	Error *error = new Error{};
	error->domain  = error_domain;
	error->code    = error_code;
	error->message.vsnprintf(format, args);
	return error;
}

void
errorFree (
	Error*	error
	)
{
	delete error;
}

void
setError (
	Error** __restrict__	err,
	const int		error_domain,
	const int		error_code,
	const char*   __restrict__	format,
	...
	)
{
	Error *new_err;
	va_list args;

	if (NULL == err)
		return;

	va_start (args, format);
	new_err = errorNewValist (error_domain, error_code, format, args);
	va_end (args);

	if (NULL == *err)
		*err = new_err;
	else {
		ZmqPGM_WARN (ZmqPGM_TR(ERROR_OVERWRITTEN_WARNING), new_err->message.ndata());
		errorFree(new_err);
	}
}

void
propagateError (
	Error** __restrict__	dest,
	Error*  __restrict__	src
	)
{
	if (!(src != NULL)) return;

	if (NULL == dest) {
		if (src)
			errorFree (src);
		return;
	} else {
		if (NULL != *dest) {
			ZmqPGM_WARN (ZmqPGM_TR(ERROR_OVERWRITTEN_WARNING), src->message.ndata());
			errorFree(src);
		} else {
			*dest = src;
		}
	}
}

void
clearError (
	Error**	err
	)
{
	if (err && *err) {
		errorFree (*err);
		*err = NULL;
	}
}

void
prefixError (
	Error** __restrict__	err,
	const char*   __restrict__	format,
	...
	)
{
	if (err && *err) {
		va_list ap;
		va_start (ap, format);
		Error::Text prefix;
		prefix.vsnprintf(format, ap);
		va_end(ap);
		prefix << (*err)->message;
		(*err)->message = ZuMv(prefix);
	}
}

/* error from libc.
 */

int
errorFromErrno (
	const int	from_errno
	)
{
	switch (from_errno) {
#ifdef EAFNOSUPPORT
	case EAFNOSUPPORT:
		return ZmqPGM_ERROR_AFNOSUPPORT;
		break;
#endif

#ifdef EAGAIN
	case EAGAIN:
		return ZmqPGM_ERROR_AGAIN;
		break;
#endif

#ifdef EBADF
	case EBADF:
		return ZmqPGM_ERROR_BADF;
		break;
#endif

#ifdef ECONNRESET
	case ECONNRESET:
		return ZmqPGM_ERROR_CONNRESET;
		break;
#endif

#ifdef EFAULT
	case EFAULT:
		return ZmqPGM_ERROR_FAULT;
		break;
#endif

#ifdef EINTR
	case EINTR:
		return ZmqPGM_ERROR_INTR;
		break;
#endif

#ifdef EINVAL
	case EINVAL:
		return ZmqPGM_ERROR_INVAL;
		break;
#endif

#ifdef EMFILE
	case EMFILE:
		return ZmqPGM_ERROR_MFILE;
		break;
#endif

#ifdef ENFILE
	case ENFILE:
		return ZmqPGM_ERROR_NFILE;
		break;
#endif

#ifdef ENODEV
	case ENODEV:
		return ZmqPGM_ERROR_NODEV;
		break;
#endif

#ifdef ENOENT
	case ENOENT:
		return ZmqPGM_ERROR_NOENT;
		break;
#endif

#ifdef ENOMEM
	case ENOMEM:
		return ZmqPGM_ERROR_NOMEM;
		break;
#endif

#ifdef ENONET
	case ENONET:
		return ZmqPGM_ERROR_NONET;
		break;
#endif

#ifdef ENOPROTOOPT
	case ENOPROTOOPT:
		return ZmqPGM_ERROR_NOPROTOOPT;
		break;
#endif

#ifdef ENOTUNIQ
	case ENOTUNIQ:
		return ZmqPGM_ERROR_NOTUNIQ;
		break;
#endif

#ifdef ENXIO
	case ENXIO:
		return ZmqPGM_ERROR_NXIO;
		break;
#endif

#ifdef EPERM
	case EPERM:
		return ZmqPGM_ERROR_PERM;
		break;
#endif

#ifdef EPROTO
	case EPROTO:
		return ZmqPGM_ERROR_PROTO;
		break;
#endif

#ifdef ERANGE
	case ERANGE:
		return ZmqPGM_ERROR_RANGE;
		break;
#endif

#ifdef EXDEV
	case EXDEV:
		return ZmqPGM_ERROR_XDEV;
		break;
#endif

	default :
		return ZmqPGM_ERROR_FAILED;
		break;
	}
}

/* h_errno from gethostbyname.
 */

int
errorFromHErrno (
	const int	from_h_errno
	)
{
	switch (from_h_errno) {
#ifdef HOST_NOT_FOUND
	case HOST_NOT_FOUND:
		return ZmqPGM_ERROR_NONAME;
		break;
#endif

#ifdef TRY_AGAIN
	case TRY_AGAIN:
		return ZmqPGM_ERROR_AGAIN;
		break;
#endif

#ifdef NO_RECOVERY
	case NO_RECOVERY:
		return ZmqPGM_ERROR_FAIL;
		break;
#endif

#ifdef NO_DATA
	case NO_DATA:
		return ZmqPGM_ERROR_NODATA;
		break;
#endif

	default:
		return ZmqPGM_ERROR_FAILED;
		break;
	}
}

/* errno must be preserved before calling to catch correct error
 * status with EAI_SYSTEM.
 */

int
errorFromEaiErrno (
	const int	from_eai_errno,
#ifdef EAI_SYSTEM
	const int	from_errno
#else
	 const int from_errno
#endif
	)
{
	switch (from_eai_errno) {
#ifdef EAI_ADDRFAMILY
	case EAI_ADDRFAMILY:
		return ZmqPGM_ERROR_ADDRFAMILY;
		break;
#endif

#ifdef EAI_AGAIN
	case EAI_AGAIN:
		return ZmqPGM_ERROR_AGAIN;
		break;
#endif

#ifdef EAI_BADFLAGS
	case EAI_BADFLAGS:
		return ZmqPGM_ERROR_INVAL;
		break;
#endif

#ifdef EAI_FAIL
	case EAI_FAIL:
		return ZmqPGM_ERROR_FAIL;
		break;
#endif

#ifdef EAI_FAMILY
	case EAI_FAMILY:
		return ZmqPGM_ERROR_AFNOSUPPORT;
		break;
#endif

#ifdef EAI_MEMORY
	case EAI_MEMORY:
		return ZmqPGM_ERROR_NOMEM;
		break;
#endif

#ifdef EAI_NODATA
	case EAI_NODATA:
		return ZmqPGM_ERROR_NODATA;
		break;
#endif

#if defined(EAI_NONAME) && EAI_NONAME != EAI_NODATA
	case EAI_NONAME:
		return ZmqPGM_ERROR_NONAME;
		break;
#endif

#ifdef EAI_SERVICE
	case EAI_SERVICE:
		return ZmqPGM_ERROR_SERVICE;
		break;
#endif

#ifdef EAI_SOCKTYPE
	case EAI_SOCKTYPE:
		return ZmqPGM_ERROR_SOCKTNOSUPPORT;
		break;
#endif

#ifdef EAI_SYSTEM
	case EAI_SYSTEM:
		return errorFromErrno (from_errno);
		break;
#endif

	default :
		return ZmqPGM_ERROR_FAILED;
		break;
	}
}

/* from WSAGetLastError()
 */

int
errorFromWsaErrno (
	const int	from_wsa_errno
	)
{
	switch (from_wsa_errno) {
#ifdef WSAEINVAL
	case WSAEINVAL:
		return ZmqPGM_ERROR_INVAL;
		break;
#endif
#ifdef WSAEMFILE
	case WSAEMFILE:
		return ZmqPGM_ERROR_MFILE;
		break;
#endif
#ifdef WSA_NOT_ENOUGH_MEMORY
	case WSA_NOT_ENOUGH_MEMORY:
		return ZmqPGM_ERROR_NOMEM;
		break;
#endif
#ifdef WSAENOPROTOOPT
	case WSAENOPROTOOPT:
		return ZmqPGM_ERROR_NOPROTOOPT;
		break;
#endif
#ifdef WSAECONNRESET
	case WSAECONNRESET:
		return ZmqPGM_ERROR_CONNRESET;
		break;
#endif

	default :
		return ZmqPGM_ERROR_FAILED;
		break;
	}
}

/* from Last-Error codes, i.e. Windows non-WinSock and non-DOS errors.
 */

int
errorFromWinErrno (
	const int	from_win_errno
	)
{
	switch (from_win_errno) {
#ifdef ERROR_ADDRESS_NOT_ASSOCIATED
	case ERROR_ADDRESS_NOT_ASSOCIATED:
		return ZmqPGM_ERROR_NODATA;
		break;
#endif

#ifdef ERROR_BUFFER_OVERFLOW
	case ERROR_BUFFER_OVERFLOW:
		return ZmqPGM_ERROR_NOBUFS;
		break;
#endif

#ifdef ERROR_INVALID_DATA
	case ERROR_INVALID_DATA:
		return ZmqPGM_ERROR_BADE;
		break;
#endif

#ifdef ERROR_INSUFFICIENT_BUFFER
	case ERROR_INSUFFICIENT_BUFFER:
		return ZmqPGM_ERROR_NOMEM;
		break;
#endif

#ifdef ERROR_INVALID_PARAMETER
	case ERROR_INVALID_PARAMETER:
		return ZmqPGM_ERROR_INVAL;
		break;
#endif

#ifdef ERROR_NOT_ENOUGH_MEMORY
	case ERROR_NOT_ENOUGH_MEMORY:
		return ZmqPGM_ERROR_NOMEM;
		break;
#endif

#ifdef ERROR_NO_DATA
	case ERROR_NO_DATA:
		return ZmqPGM_ERROR_NODATA;
		break;
#endif

#ifdef ERROR_NOT_SUPPORTED
	case ERROR_NOT_SUPPORTED:
		return ZmqPGM_ERROR_NOSYS;
		break;
#endif

	default :
		return ZmqPGM_ERROR_FAILED;
		break;
	}
}

/* eof */

} // namespace Zmq::PGMImpl
