/*
 * Galois field maths.
 *
 * Copyright (c) 2006-2008 Miru Limited.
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

#ifndef ZmqPGMGalois__HH
#define ZmqPGMGalois__HH

#if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
#	error "Only <ZmqPGMFramework_.hh> can be included directly."
#endif


#include <pgm/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

/* 8 bit wide galois field integer: GF(2⁸) */
#ifdef _MSC_VER
using GF8 = uint8_t;
#else
typedef uint8_t __attribute__((__may_alias__)) GF8;
#endif

/* E denotes the encoding symbol length in bytes.
 * S denotes the symbol size in units of m-bit elements.  When m = 8,
 * then S and E are equal.
 */
#define ZmqPGM_GF_ELEMENT_BYTES	sizeof(GF8)

/* m defines the length of the elements in the finite field, in bits.
 * m belongs to {2..16}.
 */
#define ZmqPGM_GF_ELEMENT_BITS	( 8 * ZmqPGM_GF_ELEMENT_BYTES )

/* q defines the number of elements in the finite field.
 */
#define ZmqPGM_GF_NO_ELEMENTS	( 1 << ZmqPGM_GF_ELEMENT_BITS )
#define ZmqPGM_GF_MAX		( ZmqPGM_GF_NO_ELEMENTS - 1 )


extern const GF8 gflog[ZmqPGM_GF_NO_ELEMENTS];
extern const GF8 gfantilog[ZmqPGM_GF_NO_ELEMENTS];

#ifdef USE_GALOIS_MUL_LUT
extern const GF8 gftable[ZmqPGM_GF_NO_ELEMENTS * ZmqPGM_GF_NO_ELEMENTS];
#endif

/* In a finite field with characteristic 2, addition and subtraction are
 * identical, and are accomplished using the XOR operator.
 */
static inline
GF8
gfadd (
	GF8	a,
	GF8	b
	)
{
	return a ^ b;
}

static inline
GF8
gfaddEquals (
	GF8	a,
	GF8	b
	)
{
	return a ^= b;
}

static inline
GF8
gfsub (
	GF8	a,
	GF8	b
	)
{
	return gfadd (a, b);
}

static inline
GF8
gfsubEquals (
	GF8	a,
	GF8	b
	)
{
	return gfaddEquals (a, b);
}

static inline
GF8
gfmul (
	GF8	a,
	GF8	b
	)
{
	if (ZuUnlikely( !(a && b) )) {
		return 0;
	}

#ifdef USE_GALOIS_MUL_LUT
	return gftable[ (uint16_t)a << 8 | (uint16_t)b ];
#else
	const unsigned sum = gflog[ a ] + gflog[ b ];
	return sum >= ZmqPGM_GF_MAX ? gfantilog[ sum - ZmqPGM_GF_MAX ] : gfantilog[ sum ];
#endif
}

static inline
GF8
gfdiv (
	GF8	a,
	GF8	b
	)
{
/* C89 version */
	const int sum = gflog[ a ] - gflog[ b ];
	if (ZuUnlikely( !a )) {
		return 0;
	}

	return sum < 0 ? gfantilog[ sum + ZmqPGM_GF_MAX ] : gfantilog[ sum ];
}

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMGalois__HH */
