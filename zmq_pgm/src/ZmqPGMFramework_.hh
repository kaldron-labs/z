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

#include "ZmqPGMError.hh"
#include "ZmqPGMGSI.hh"
#include "ZmqPGMMem.hh"
#include "ZmqPGMMsgVec.hh"
#include "ZmqPGMPacket.hh"
#include "ZmqPGMPacketBuf.hh"
#include "ZmqPGMSocket.hh"
#include "ZmqPGMTime.hh"
#include "ZmqPGMTSI.hh"
#include "ZmqPGMTypes.hh"

#include "ZmqPGMChecksum_.hh"
#include "ZmqPGMCPU_.hh"
#include "ZmqPGMErrno_.hh"
#include "ZmqPGMFixed_.hh"
#include "ZmqPGMGalois_.hh"
#include "ZmqPGMGetIfAddrs_.hh"
#include "ZmqPGMGetNetByName_.hh"
#include "ZmqPGMGetNodeAddr_.hh"
#include "ZmqPGMHistogram_.hh"
#include "ZmqPGMIndexToAddr_.hh"
#include "ZmqPGMIndexToName_.hh"
#include "ZmqPGMInetNetwork_.hh"
#include "ZmqPGMIP_.hh"
#include "ZmqPGMMD5_.hh"
#include "ZmqPGMMessages_.hh"
#include "ZmqPGMNameToIndex_.hh"
#include "ZmqPGMProcessor_.hh"
#include "ZmqPGMRateControl_.hh"
#include "ZmqPGMReedSolomon_.hh"
#include "ZmqPGMSecurity_.hh"
#include "ZmqPGMSeq_.hh"
#include "ZmqPGMSockaddr_.hh"
#include "ZmqPGMWsaError_.hh"

#undef ZmqPGMFramework_Inside

#endif /* ZmqPGMFramework__HH */
