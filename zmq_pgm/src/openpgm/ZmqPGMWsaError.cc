/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Winsock Error strings.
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
#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>
#ifdef _WIN32
#include <ws2tcpip.h>
#endif

namespace Zmq::PGMImpl {

#ifndef _WIN32

/* compatibility stubs */

const char*
wsastrerror (
	const int	wsa_errnum
	)
{
	(void)wsa_errnum;
	return ZmqPGM_TR("Unknown.");
}

const char*
adapterStrerror (
	const int	adapter_errnum
	)
{
	(void)adapter_errnum;
	return ZmqPGM_TR("Unknown.");
}

char*
winStrerror (
	char*		buf,
	size_t		buflen,
	const int	win_errnum
	)
{
	(void)win_errnum;
	strncpyS (buf, buflen, ZmqPGM_TR("Unknown."), _TRUNCATE);
	return buf;
}

#else

const char*
wsastrerror (
	const int	wsa_errnum
	)
{
	switch (wsa_errnum) {
#ifdef WSA_INVALID_HANDLE
	case WSA_INVALID_HANDLE: return ZmqPGM_TR("Specified event object handle is invalid.");
#endif
#ifdef WSA_NOT_ENOUGH_MEMORY
	case WSA_NOT_ENOUGH_MEMORY: return ZmqPGM_TR("Insufficient memory available.");
#endif
#ifdef WSA_INVALID_PARAMETER
	case WSA_INVALID_PARAMETER: return ZmqPGM_TR("One or more parameters are invalid.");
#endif
#ifdef WSA_OPERATION_ABORTED
	case WSA_OPERATION_ABORTED: return ZmqPGM_TR("Overlapped operation aborted.");
#endif
#ifdef WSA_IO_INCOMPLETE
	case WSA_IO_INCOMPLETE:
	  return ZmqPGM_TR("Overlapped I/O event object not in signaled state.");
#endif
#ifdef WSA_IO_PENDING
	case WSA_IO_PENDING: return ZmqPGM_TR("Overlapped operations will complete later.");
#endif
#ifdef WSAEINTR
	case WSAEINTR: return ZmqPGM_TR("Interrupted function call.");
#endif
#ifdef WSAEBADF
	case WSAEBADF: return ZmqPGM_TR("File handle is not valid.");
#endif
#ifdef WSAEACCES
	case WSAEACCES: return ZmqPGM_TR("Permission denied.");
#endif
#ifdef WSAEFAULT
	case WSAEFAULT: return ZmqPGM_TR("Bad address.");
#endif
#ifdef WSAEINVAL
	case WSAEINVAL: return ZmqPGM_TR("Invalid argument.");
#endif
#ifdef WSAEMFILE
	case WSAEMFILE: return ZmqPGM_TR("Too many open files.");
#endif
#ifdef WSAEWOULDBLOCK
	case WSAEWOULDBLOCK: return ZmqPGM_TR("Resource temporarily unavailable.");
#endif
#ifdef WSAEINPROGRESS
	case WSAEINPROGRESS: return ZmqPGM_TR("Operation now in progress.");
#endif
#ifdef WSAEALREADY
	case WSAEALREADY: return ZmqPGM_TR("Operation already in progress.");
#endif
#ifdef WSAENOTSOCK
	case WSAENOTSOCK: return ZmqPGM_TR("Socket operation on nonsocket.");
#endif
#ifdef WSAEDESTADDRREQ
	case WSAEDESTADDRREQ: return ZmqPGM_TR("Destination address required.");
#endif
#ifdef WSAEMSGSIZE
	case WSAEMSGSIZE: return ZmqPGM_TR("Message too long.");
#endif
#ifdef WSAEPROTOTYPE
	case WSAEPROTOTYPE: return ZmqPGM_TR("Protocol wrong type for socket.");
#endif
#ifdef WSAENOPROTOOPT
	case WSAENOPROTOOPT: return ZmqPGM_TR("Bad protocol option.");
#endif
#ifdef WSAEPROTONOSUPPORT
	case WSAEPROTONOSUPPORT: return ZmqPGM_TR("Protocol not supported.");
#endif
#ifdef WSAESOCKTNOSUPPORT
	case WSAESOCKTNOSUPPORT: return ZmqPGM_TR("Socket type not supported.");
#endif
#ifdef WSAEOPNOTSUPP
	case WSAEOPNOTSUPP: return ZmqPGM_TR("Operation not supported.");
#endif
#ifdef WSAEPFNOSUPPORT
	case WSAEPFNOSUPPORT: return ZmqPGM_TR("Protocol family not supported.");
#endif
#ifdef WSAEAFNOSUPPORT
	case WSAEAFNOSUPPORT:
	  return ZmqPGM_TR("Address family not supported by protocol family.");
#endif
#ifdef WSAEADDRINUSE
	case WSAEADDRINUSE: return ZmqPGM_TR("Address already in use.");
#endif
#ifdef WSAEADDRNOTAVAIL
	case WSAEADDRNOTAVAIL: return ZmqPGM_TR("Cannot assign requested address.");
#endif
#ifdef WSAENETDOWN
	case WSAENETDOWN: return ZmqPGM_TR("Network is down.");
#endif
#ifdef WSAENETUNREACH
	case WSAENETUNREACH: return ZmqPGM_TR("Network is unreachable.");
#endif
#ifdef WSAENETRESET
	case WSAENETRESET: return ZmqPGM_TR("Network dropped connection on reset.");
#endif
#ifdef WSAECONNABORTED
	case WSAECONNABORTED: return ZmqPGM_TR("Software caused connection abort.");
#endif
#ifdef WSAECONNRESET
	case WSAECONNRESET: return ZmqPGM_TR("Connection reset by peer.");
#endif
#ifdef WSAENOBUFS
	case WSAENOBUFS: return ZmqPGM_TR("No buffer space available.");
#endif
#ifdef WSAEISCONN
	case WSAEISCONN: return ZmqPGM_TR("Socket is already connected.");
#endif
#ifdef WSAENOTCONN
	case WSAENOTCONN: return ZmqPGM_TR("Socket is not connected.");
#endif
#ifdef WSAESHUTDOWN
	case WSAESHUTDOWN: return ZmqPGM_TR("Cannot send after socket shutdown.");
#endif
#ifdef WSAETOOMANYREFS
	case WSAETOOMANYREFS: return ZmqPGM_TR("Too many references.");
#endif
#ifdef WSAETIMEDOUT
	case WSAETIMEDOUT: return ZmqPGM_TR("Connection timed out.");
#endif
#ifdef WSAECONNREFUSED
	case WSAECONNREFUSED: return ZmqPGM_TR("Connection refused.");
#endif
#ifdef WSAELOOP
	case WSAELOOP: return ZmqPGM_TR("Cannot translate name.");
#endif
#ifdef WSAENAMETOOLONG
	case WSAENAMETOOLONG: return ZmqPGM_TR("Name too long.");
#endif
#ifdef WSAEHOSTDOWN
	case WSAEHOSTDOWN: return ZmqPGM_TR("Host is down.");
#endif
#ifdef WSAEHOSTUNREACH
	case WSAEHOSTUNREACH: return ZmqPGM_TR("No route to host.");
#endif
#ifdef WSAENOTEMPTY
	case WSAENOTEMPTY: return ZmqPGM_TR("Directory not empty.");
#endif
#ifdef WSAEPROCLIM
	case WSAEPROCLIM: return ZmqPGM_TR("Too many processes.");
#endif
#ifdef WSAEUSERS
	case WSAEUSERS: return ZmqPGM_TR("User quota exceeded.");
#endif
#ifdef WSAEDQUOT
	case WSAEDQUOT: return ZmqPGM_TR("Disk quota exceeded.");
#endif
#ifdef WSAESTALE
	case WSAESTALE: return ZmqPGM_TR("Stale file handle reference.");
#endif
#ifdef WSAEREMOTE
	case WSAEREMOTE: return ZmqPGM_TR("Item is remote.");
#endif
#ifdef WSASYSNOTREADY
	case WSASYSNOTREADY: return ZmqPGM_TR("Network subsystem is unavailable.");
#endif
#ifdef WSAVERNOTSUPPORTED
	case WSAVERNOTSUPPORTED: return ZmqPGM_TR("Winsock.dll version out of range.");
#endif
#ifdef WSANOTINITIALISED
	case WSANOTINITIALISED: return ZmqPGM_TR("Successful WSAStartup not yet performed.");
#endif
#ifdef WSAEDISCON
	case WSAEDISCON: return ZmqPGM_TR("Graceful shutdown in progress.");
#endif
#ifdef WSAENOMORE
	case WSAENOMORE: return ZmqPGM_TR("No more results.");
#endif
#ifdef WSAECANCELLED
	case WSAECANCELLED: return ZmqPGM_TR("Call has been canceled.");
#endif
#ifdef WSAEINVALIDPROCTABLE
	case WSAEINVALIDPROCTABLE: return ZmqPGM_TR("Procedure call table is invalid.");
#endif
#ifdef WSAEINVALIDPROVIDER
	case WSAEINVALIDPROVIDER: return ZmqPGM_TR("Service provider is invalid.");
#endif
#ifdef WSAEPROVIDERFAILEDINIT
	case WSAEPROVIDERFAILEDINIT: return ZmqPGM_TR("Service provider failed to initialize.");
#endif
#ifdef WSASYSCALLFAILURE
	case WSASYSCALLFAILURE: return ZmqPGM_TR("System call failure.");
#endif
#ifdef WSASERVICE_NOT_FOUND
	case WSASERVICE_NOT_FOUND: return ZmqPGM_TR("Service not found.");
#endif
#ifdef WSATYPE_NOT_FOUND
	case WSATYPE_NOT_FOUND: return ZmqPGM_TR("Class type not found.");
#endif
#ifdef WSA_E_NO_MORE
	case WSA_E_NO_MORE: return ZmqPGM_TR("No more results.");
#endif
#ifdef WSA_E_CANCELLED
	case WSA_E_CANCELLED: return ZmqPGM_TR("Call was canceled.");
#endif
#ifdef WSAEREFUSED
	case WSAEREFUSED: return ZmqPGM_TR("Database query was refused.");
#endif
#ifdef WSAHOST_NOT_FOUND
	case WSAHOST_NOT_FOUND: return ZmqPGM_TR("Host not found.");
#endif
#ifdef WSATRY_AGAIN
	case WSATRY_AGAIN: return ZmqPGM_TR("Nonauthoritative host not found.");
#endif
#ifdef WSANO_RECOVERY
	case WSANO_RECOVERY: return ZmqPGM_TR("This is a nonrecoverable error.");
#endif
#ifdef WSANO_DATA
	case WSANO_DATA: return ZmqPGM_TR("Valid name, no data record of requested type.");
#endif
#ifdef WSA_QOS_RECEIVERS
	case WSA_QOS_RECEIVERS: return ZmqPGM_TR("QOS receivers.");
#endif
#ifdef WSA_QOS_SENDERS
	case WSA_QOS_SENDERS: return ZmqPGM_TR("QOS senders.");
#endif
#ifdef WSA_QOS_NO_SENDERS
	case WSA_QOS_NO_SENDERS: return ZmqPGM_TR("No QOS senders.");
#endif
#ifdef WSA_QOS_NO_RECEIVERS
	case WSA_QOS_NO_RECEIVERS: return ZmqPGM_TR("QOS no receivers.");
#endif
#ifdef WSA_QOS_REQUEST_CONFIRMED
	case WSA_QOS_REQUEST_CONFIRMED: return ZmqPGM_TR("QOS request confirmed.");
#endif
#ifdef WSA_QOS_ADMISSION_FAILURE
	case WSA_QOS_ADMISSION_FAILURE: return ZmqPGM_TR("QOS admission error.");
#endif
#ifdef WSA_QOS_POLICY_FAILURE
	case WSA_QOS_POLICY_FAILURE: return ZmqPGM_TR("QOS policy failure.");
#endif
#ifdef WSA_QOS_BAD_STYLE
	case WSA_QOS_BAD_STYLE: return ZmqPGM_TR("QOS bad style.");
#endif
#ifdef WSA_QOS_BAD_OBJECT
	case WSA_QOS_BAD_OBJECT: return ZmqPGM_TR("QOS bad object.");
#endif
#ifdef WSA_QOS_TRAFFIC_CTRL_ERROR
	case WSA_QOS_TRAFFIC_CTRL_ERROR: return ZmqPGM_TR("QOS traffic control error.");
#endif
#ifdef WSA_QOS_GENERIC_ERROR
	case WSA_QOS_GENERIC_ERROR: return ZmqPGM_TR("QOS generic error.");
#endif
#ifdef WSA_QOS_ESERVICETYPE
	case WSA_QOS_ESERVICETYPE: return ZmqPGM_TR("QOS service type error.");
#endif
#ifdef WSA_QOS_EFLOWSPEC
	case WSA_QOS_EFLOWSPEC: return ZmqPGM_TR("QOS flowspec error.");
#endif
#ifdef WSA_QOS_EPROVSPECBUF
	case WSA_QOS_EPROVSPECBUF: return ZmqPGM_TR("Invalid QOS provider buffer.");
#endif
#ifdef WSA_QOS_EFILTERSTYLE
	case WSA_QOS_EFILTERSTYLE: return ZmqPGM_TR("Invalid QOS filter style.");
#endif
#ifdef WSA_QOS_EFILTERTYPE
	case WSA_QOS_EFILTERTYPE: return ZmqPGM_TR("Invalid QOS filter type.");
#endif
#ifdef WSA_QOS_EFILTERCOUNT
	case WSA_QOS_EFILTERCOUNT: return ZmqPGM_TR("Incorrect QOS filter count.");
#endif
#ifdef WSA_QOS_EOBJLENGTH
	case WSA_QOS_EOBJLENGTH: return ZmqPGM_TR("Invalid QOS object length.");
#endif
#ifdef WSA_QOS_EFLOWCOUNT
	case WSA_QOS_EFLOWCOUNT: return ZmqPGM_TR("Incorrect QOS flow count.");
#endif
#ifdef WSA_QOS_EUNKOWNPSOBJ
	case WSA_QOS_EUNKOWNPSOBJ: return ZmqPGM_TR("Unrecognized QOS object.");
#endif
#ifdef WSA_QOS_EPOLICYOBJ
	case WSA_QOS_EPOLICYOBJ: return ZmqPGM_TR("Invalid QOS policy object.");
#endif
#ifdef WSA_QOS_EFLOWDESC
	case WSA_QOS_EFLOWDESC: return ZmqPGM_TR("Invalid QOS flow descriptor.");
#endif
#ifdef WSA_QOS_EPSFLOWSPEC
	case WSA_QOS_EPSFLOWSPEC: return ZmqPGM_TR("Invalid QOS provider-specific flowspec.");
#endif
#ifdef WSA_QOS_EPSFILTERSPEC
	case WSA_QOS_EPSFILTERSPEC: return ZmqPGM_TR("Invalid QOS provider-specific filterspec.");
#endif
#ifdef WSA_QOS_ESDMODEOBJ
	case WSA_QOS_ESDMODEOBJ: return ZmqPGM_TR("Invalid QOS shape discard mode object.");
#endif
#ifdef WSA_QOS_ESHAPERATEOBJ
	case WSA_QOS_ESHAPERATEOBJ: return ZmqPGM_TR("Invalid QOS shaping rate object.");
#endif
#ifdef WSA_QOS_RESERVED_PETYPE
	case WSA_QOS_RESERVED_PETYPE: return ZmqPGM_TR("Reserved policy QOS element type.");
#endif
	default: return ZmqPGM_TR("Unknown.");
	}
}

const char*
adapterStrerror (
	const int	adapter_errnum
	)
{
	switch (adapter_errnum) {
#ifdef ERROR_ADDRESS_NOT_ASSOCIATED
	case ERROR_ADDRESS_NOT_ASSOCIATED:
	  return ZmqPGM_TR("DHCP lease information was available.");
#endif
#ifdef ERROR_BUFFER_OVERFLOW
	case ERROR_BUFFER_OVERFLOW:
	  return ZmqPGM_TR("The buffer to receive the adapter information is too small.");
#endif
#ifdef ERROR_INVALID_DATA
	case ERROR_INVALID_DATA: return ZmqPGM_TR("Invalid adapter information was retrieved.");
#endif
#ifdef ERROR_INVALID_PARAMETER
	case ERROR_INVALID_PARAMETER: return ZmqPGM_TR("One of the parameters is invalid.");
#endif
#ifdef ERROR_NOT_ENOUGH_MEMORY
	case ERROR_NOT_ENOUGH_MEMORY:
	  return ZmqPGM_TR(
	  "Insufficient memory resources are available to complete the operation.");
#endif
#ifdef ERROR_NO_DATA
	case ERROR_NO_DATA:
	  return ZmqPGM_TR("No adapter information exists for the local computer.");
#endif
#ifdef ERROR_NOT_SUPPORTED
	case ERROR_NOT_SUPPORTED:
	  return ZmqPGM_TR(
	  "The GetAdaptersInfo function is not supported by the operating system running on the "
	  "local computer..");
#endif
	default: return ZmqPGM_TR("Other.");
	}
}

char*
winStrerror (
	char*		buf,
	size_t		buflen,
	const int	win_errnum
	)
{
	const DWORD nSize = (DWORD)buflen;
	FormatMessage (FORMAT_MESSAGE_FROM_SYSTEM,
		       NULL,		/* source */
		       win_errnum,	/* message id */
		       MAKELANGID (LANG_NEUTRAL, SUBLANG_DEFAULT),	/* language id */
		       (LPTSTR)buf,
		       nSize,
		       NULL);		/* arguments */
	return buf;
}

#endif /* _WIN32 */

/* eof */

} // namespace Zmq::PGMImpl
