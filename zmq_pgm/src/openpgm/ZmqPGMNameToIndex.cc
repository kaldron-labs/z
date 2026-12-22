/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Interface name to interface index function.  Defined as part of RFC2553
 * for IPv6 basic socket extensions.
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
#ifdef _WIN32
#	include <ws2tcpip.h>
#	include <iphlpapi.h>
#endif
#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

//#define NAMETOINDEX_DEBUG

#define MAX_TRIES		3
#define DEFAULT_BUFFER_SIZE	4096


#ifdef _WIN32
static inline
void*
heapAlloc (
	const size_t	n_bytes
	)
{
#       ifdef USE_HEAPALLOC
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
#       ifdef USE_HEAPALLOC
	HeapFree (GetProcessHeap(), 0, mem);
#	else
	memFree (mem);
#	endif
}

/* Retrieve adapter index via name.
 * Wine edition:  First try GetAdapterIndex() then fallback to enumerating
 * adapters via GetAdaptersInfo().
 *
 * On error returns zero, no errors are defined.
 *
 * Requires Windows 2000 or Wine 1.0.
 */

static
unsigned					/* type matching if_nametoindex() */
getadaptersinfoNametoindex (
	const sa_family_t	iffamily,
	const char*		ifname
	)
{
	if (!(NULL != ifname)) return 0;

	ZmAssert(AF_INET6 != iffamily);

	DWORD dwRet, ifIndex;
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
		ZmqPGM_WARN (ZmqPGM_TR(
		  "GetAdaptersInfo repeatedly failed with ERROR_BUFFER_OVERFLOW."));
		if (pAdapterInfo)
			heapFree (pAdapterInfo);
		return 0;
	default:
		ZmqPGM_WARN (ZmqPGM_TR("GetAdaptersInfo failed"));
		if (pAdapterInfo)
			heapFree (pAdapterInfo);
		return 0;
	}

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

			if (0 == strncmp (ifname, pAdapter->AdapterName, IF_NAMESIZE)) {
				ifIndex = pAdapter->Index;
				heapFree (pAdapterInfo);
				return ifIndex;
			}
		}
	}

	if (pAdapterInfo)
		heapFree (pAdapterInfo);
	return 0;
}

/* Retrieve adapter index via name.
 * Windows edition:  First try GetAdapterIndex() then fallback to enumerating
 * adapters via GetAdaptersAddresses().
 *
 * On error returns zero, no errors are defined.
 *
 * Requires Windows XP or Wine 1.3.
 */

static
unsigned					/* type matching if_nametoindex() */
adapterNameToIndex (
	const sa_family_t	iffamily,
	const char*		ifname
	)
{
	if (!(NULL != ifname)) return 0;

	ULONG ifIndex;
	DWORD dwSize = DEFAULT_BUFFER_SIZE, dwRet;
	IP_ADAPTER_ADDRESSES *pAdapterAddresses = NULL, *adapter;
	char szAdapterName[IF_NAMESIZE];

/* first see if GetAdapterIndex is working,
 */
	strncpyS (szAdapterName, sizeof (szAdapterName), ifname, _TRUNCATE);
	dwRet = GetAdapterIndex ((LPWSTR)szAdapterName, &ifIndex);
	if (NO_ERROR == dwRet)
		return ifIndex;

/* fallback to finding index via iterating adapter list */

/* loop to handle interfaces coming online causing a buffer overflow
 * between first call to list buffer length and second call to enumerate.
 */
	for (unsigned i = MAX_TRIES; i; i--)
	{
		pAdapterAddresses = (IP_ADAPTER_ADDRESSES*)heapAlloc (dwSize);
		dwRet = GetAdaptersAddresses (AF_UNSPEC,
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
		ZmqPGM_WARN (ZmqPGM_TR(
		  "GetAdaptersAddresses repeatedly failed with ERROR_BUFFER_OVERFLOW"));
		if (pAdapterAddresses)
			heapFree (pAdapterAddresses);
		return 0;
	default:
		ZmqPGM_WARN (ZmqPGM_TR("GetAdaptersAddresses failed"));
		if (pAdapterAddresses)
			heapFree (pAdapterAddresses);
		return 0;
	}

	for (adapter = pAdapterAddresses;
		adapter;
		adapter = adapter->Next)
	{
		if (0 == strcmp (szAdapterName, adapter->AdapterName)) {
			ifIndex = AF_INET6 == iffamily ? adapter->Ipv6IfIndex : adapter->IfIndex;
			heapFree (pAdapterAddresses);
			return ifIndex;
		}
	}

	if (pAdapterAddresses)
		heapFree (pAdapterAddresses);
	return 0;
}
#endif /* _WIN32 */

/* Retrieve interface index for a specified adapter name.
 * On error returns zero, no errors are defined.
 */

unsigned					/* type matching if_nametoindex() */
ifNametoindex (
#ifndef _WIN32
	 const sa_family_t iffamily,
#else
	const sa_family_t	iffamily,
#endif
	const char*		ifname
	)
{
	if (!(NULL != ifname)) return 0;

#ifndef _WIN32
/* Vista+ implements if_nametoindex for IPv6 */
	return if_nametoindex (ifname);
#else
	return adapterNameToIndex (iffamily, ifname);
#endif
}

/* eof */

} // namespace Zmq::PGMImpl
