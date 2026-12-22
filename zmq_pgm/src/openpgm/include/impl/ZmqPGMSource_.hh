/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * PGM source socket.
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

#ifndef ZmqPGMSource__HH
#define ZmqPGMSource__HH

#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMReceiver_.hh>

namespace Zmq::PGMImpl {

/* Performance Counters */
ZtEnumNS(, TxCounter, uint8_t,
	DataBytesSent, DataMsgsSent, BytesSent,
	CksumErrors, MalformedNaks, PacketsDiscarded,
	ParityBytesRetransmitted, SelectiveBytesRetransmitted, ParityMsgsRetransmitted,
	SelectiveMsgsRetransmitted, ParityNakPacketsReceived, SelectiveNakPacketsReceived,
	ParityNaksReceived, SelectiveNaksReceived, ParityNaksIgnored,
	SelectiveNaksIgnored, AckErrors, TransmissionCurrentRate,
	AckPacketsReceived, ParityNnakPacketsReceived, SelectiveNnakPacketsReceived,
	ParityNnaksReceived, SelectiveNnaksReceived, NnakErrors);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMSource__HH */
