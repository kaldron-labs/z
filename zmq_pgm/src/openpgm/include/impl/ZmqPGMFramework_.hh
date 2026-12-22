/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * Framework collection.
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

#ifndef ZmqPGMFramework__HH
#define ZmqPGMFramework__HH

#include <zof/ZmAtomic.hh>
#include <zof/ZmPlatform.hh>
#include <zof/ZmPLock.hh>
#include <zof/ZmRWLock.hh>
#include <zof/ZmScratch.hh>
#include <zof/ZmSpinLock.hh>

#define ZmqPGMFramework_Inside

#include <zof/ZuByteSwap.hh>
#include <zof/ZuIntrin.hh>

#include <pgm/ZmqPGMError.hh>
#include <pgm/ZmqPGMGSI.hh>
#include <pgm/ZmqPGMMem.hh>
#include <pgm/ZmqPGMMsgVec.hh>
#include <pgm/ZmqPGMPacket.hh>
#include <pgm/ZmqPGMPacketBuf.hh>
#include <pgm/ZmqPGMSocket.hh>
#include <pgm/ZmqPGMTime.hh>
#include <pgm/ZmqPGMTSI.hh>
#include <pgm/ZmqPGMTypes.hh>

#include <impl/ZmqPGMChecksum_.hh>
#include <impl/ZmqPGMCPU_.hh>
#include <impl/ZmqPGMErrno_.hh>
#include <impl/ZmqPGMFixed_.hh>
#include <impl/ZmqPGMGalois_.hh>
#include <impl/ZmqPGMGetIfAddrs_.hh>
#include <impl/ZmqPGMGetNetByName_.hh>
#include <impl/ZmqPGMGetNodeAddr_.hh>
#include <impl/ZmqPGMHistogram_.hh>
#include <impl/ZmqPGMIndexToAddr_.hh>
#include <impl/ZmqPGMIndexToName_.hh>
#include <impl/ZmqPGMInetNetwork_.hh>
#include <impl/ZmqPGMIP_.hh>
#include <impl/ZmqPGMMD5_.hh>
#include <impl/ZmqPGMMessages_.hh>
#include <impl/ZmqPGMNameToIndex_.hh>
#include <impl/ZmqPGMProcessor_.hh>
#include <impl/ZmqPGMRateControl_.hh>
#include <impl/ZmqPGMReedSolomon_.hh>
#include <impl/ZmqPGMSecurity_.hh>
#include <impl/ZmqPGMSeq_.hh>
#include <impl/ZmqPGMSockaddr_.hh>
#include <impl/ZmqPGMWsaError_.hh>

#undef ZmqPGMFramework_Inside

#endif /* ZmqPGMFramework__HH */
