/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * PGM engine environment, i.e. bare minimum to get anything running.
 * - WinSock on Windows,
 * - Thread API to detect #cores,
 * - Logging API for global lock and debug flags,
 * - Memory API for debug flags,
 * - PRNG API for global lock on global generator,
 * - Timing API for calibration, device locking as appropriate,
 * - PGM protocol# resolution,
 * - Lock on global list of PGM sockets.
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

#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMMem_.hh>
#include <pgm/ZmqPGMEngine.hh>
#include <pgm/ZmqPGMVersion.hh>

namespace Zmq::PGMImpl {

//#define ENGINE_DEBUG


/* locals */
static ZmAtomic<uint32_t> refCount	 = 0;

static CPU	cpu;

bool
init (
	Error**	error
	)
{
	if (refCount.xchAdd(1) > 0)
		return true;

/* capture run-time platform information */
	cpu.cpuid();

/* initialise dependent modules */

	ZmqPGM_MINOR ("OpenPGM %d.%d.%d%s%s%s %s %s %s %s",
			majorVersion, minorVersion, microVersion,
			buildRevision ? " (" : "", buildRevision ? buildRevision :
			  "", buildRevision ? ")" : "",
			buildDate, buildTime, buildSystem, buildMachine);

	memInit();


#ifdef _WIN32
	WORD wVersionRequested = MAKEWORD (2, 2);
	WSADATA wsaData;
	if (WSAStartup (wVersionRequested, &wsaData) != 0)
	{
		const int save_errno = WSAGetLastError ();
		setError (error,
			     ZmqPGM_ERROR_DOMAIN_ENGINE,
			     errorFromWsaErrno (save_errno),
			     ZmqPGM_TR("WSAStartup failure: %s"),
			     wsastrerror (save_errno));
		goto err_shutdown;
	}

	if (LOBYTE (wsaData.wVersion) != 2 || HIBYTE (wsaData.wVersion) != 2)
	{
		WSACleanup();
		setError (error,
			       ZmqPGM_ERROR_DOMAIN_ENGINE,
			       ZmqPGM_ERROR_FAILED,
			       ZmqPGM_TR("WSAStartup failed to provide requested version 2.2."));
		goto err_shutdown;
	}

#else
	(void)error;
#endif

/* set preferred checksum algorithm */
	checksumInit (&cpu);

	return true;

#ifdef _WIN32
err_shutdown:

	memShutdown();

	--refCount;
	return false;
#endif
}

/* returns TRUE on success, returns FALSE if an error occurred.
 */

bool
shutdown (void)
{
/* cannot use pgm_return_val_if_fail() as logging may not be started */
	if (0 == uint32_t(refCount))
		return false;

	if (refCount.xchSub(1) != 1)
		return true;


#ifdef _WIN32
	WSACleanup();
#endif

	memShutdown();

	return true;
}

/* eof */

} // namespace Zmq::PGMImpl
