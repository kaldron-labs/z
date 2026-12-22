//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// Cross-platform data types.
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

#ifndef ZmqPGMTypes_HH
#define ZmqPGMTypes_HH

#ifndef _MSC_VER
#include <sys/param.h>
#include <sys/types.h>
#endif

#ifdef _WIN32
#include <ws2tcpip.h>
#include <winsock2.h>
#if !defined(ZmqPGM_SA_FAMILY_T_DEFINED)
#if defined(_MSC_VER)
#define sa_family_t ADDRESS_FAMILY
#else
#define sa_family_t USHORT
#endif
#define ZmqPGM_SA_FAMILY_T_DEFINED
#endif
#if !defined(ZmqPGM_IN_PORT_T_DEFINED)
#define in_port_t uint16_t
#define ZmqPGM_IN_PORT_T_DEFINED
#endif
#endif

#include <stdint.h>
#include <algorithm>
#include <iterator>

#include <zof/ZuLib.hh>

#endif /* ZmqPGMTypes_HH */
