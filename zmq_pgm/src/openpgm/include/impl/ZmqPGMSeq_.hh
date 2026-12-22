/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * Serial number arithmetic: rfc 1982.
 *
 * Note C99 spec 6.3.1.8p2 states that binary operator operands should
 * be promoted to the larger size and preserve value.  Some C89 compilers
 * however truncate high order bits and thus this code explicitly checks
 * for expected result instead of trusting the compilers boolean cast.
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

#ifndef ZmqPGMSeq__HH
#define ZmqPGMSeq__HH

#if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
#	error "Only <ZmqPGMFramework_.hh> can be included directly."
#endif


#include <pgm/ZmqPGMTypes.hh>
#include <impl/ZmqPGMMessages_.hh>

namespace Zmq::PGMImpl {

#define ZmqPGM_UINT32_SIGN_BIT		(1UL<<31)
#define ZmqPGM_UINT64_SIGN_BIT		(1ULL<<63)

/* declare for GCC attributes */
static inline bool uint32Lt  (const uint32_t, const uint32_t) ;
static inline bool uint32Lte (const uint32_t, const uint32_t) ;
static inline bool uint32Gt  (const uint32_t, const uint32_t) ;
static inline bool uint32Gte (const uint32_t, const uint32_t) ;
static inline bool uint64Lt  (const uint64_t, const uint64_t) ;
static inline bool uint64Lte (const uint64_t, const uint64_t) ;
static inline bool uint64Gt  (const uint64_t, const uint64_t) ;
static inline bool uint64Gte (const uint64_t, const uint64_t) ;

/* 32 bit */
static inline
bool uint32Lt (
	const uint32_t	s,
	const uint32_t	t
	)
{
	ZmAssert(sizeof(int) >= 4);
	return ((s - t) & ZmqPGM_UINT32_SIGN_BIT) != 0;
}

static inline
bool
uint32Lte (
	const uint32_t	s,
	const uint32_t	t
	)
{
	ZmAssert(sizeof(int) >= 4);
	return s == t || ((s - t) & ZmqPGM_UINT32_SIGN_BIT) != 0;
}

static inline
bool
uint32Gt (
	const uint32_t	s,
	const uint32_t	t
	)
{
	ZmAssert(sizeof(int) >= 4);
	return ((t - s) & ZmqPGM_UINT32_SIGN_BIT) != 0;
}

static inline
bool
uint32Gte (
	const uint32_t	s,
	const uint32_t	t
	)
{
	ZmAssert(sizeof(int) >= 4);
	return s == t || ((t - s) & ZmqPGM_UINT32_SIGN_BIT) != 0;
}

/* 64 bit */
static inline
bool
uint64Lt (
	const uint64_t	s,
	const uint64_t	t
	)
{
	return ((s - t) & ZmqPGM_UINT64_SIGN_BIT) != 0;
}

static inline
bool
uint64Lte (
	const uint64_t	s,
	const uint64_t	t
	)
{
	return s == t || ((s - t) & ZmqPGM_UINT64_SIGN_BIT) != 0;
}

static inline
bool
uint64Gt (
	const uint64_t	s,
	const uint64_t	t
	)
{
	return ((t - s) & ZmqPGM_UINT64_SIGN_BIT) != 0;
}

static inline
bool
uint64Gte (
	const uint64_t	s,
	const uint64_t	t
	)
{
	return s == t || ((t - s) & ZmqPGM_UINT64_SIGN_BIT) != 0;
}

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMSeq__HH */
