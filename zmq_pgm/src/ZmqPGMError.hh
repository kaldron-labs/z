//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// portable error reporting.
//
// Copyright (c) 2010 Miru Limited.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU Lesser General Public
// License as published by the Free Software Foundation; either
// version 2.1 of the License, or (at your option) any later version.
//
// This library is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public
// License along with this library; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#ifndef ZmqPGMError_HH
#define ZmqPGMError_HH

#include <zof/ZuUnion.hh>

#include <zof/ZtEnum.hh>

#include <zof/ZePlatform.hh>

#include <zof/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

ZtEnumNS(, ErrorDomain, int8_t, Interface, Packet, Rx, Time, Cxn, Engine, HTTP, SNMP);

ZtEnumNS(, ErrorCode, int8_t, AddrFamily, AFNoSupport, Again, BadEntry, BadFD, Bounds, Checksum,
	 ConnReset, Fail, Fault, InProgress, Intr, Inval, MFile, NFile, NoBufs, NoData, NoDev,
	 NoEnt, NoMem, NoName, NoNet, NoProtoOpt, NoSys, NotUnique, NxIO, Perm, ProcLimit, Proto,
	 Range, Service, SockTypeNoSupport, SysNotReady, System, VersionNotSupported, XDev,
	 Failed);

using InitResult = ZuUnion<void, ZeException>;
using StartResult = ZuUnion<void, ZeException>;

ErrorCode::T errorFromErrno(int);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMError_HH */
