/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Reed-Solomon forward error correction based on Vandermonde matrices.
 *
 * Output is incompatible with BCH style Reed-Solomon encoding.
 *
 * draft-ietf-rmt-bb-fec-rs-05.txt
 * + rfc5052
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
#include <impl/ZmqPGMFramework_.hh>

#ifdef USE_GALOIS_SSE3
#	include <x86intrin.h>
#endif

namespace Zmq::PGMImpl {

/* Vector GF(2⁸) plus-equals multiplication.
 *
 * d[] += b • s[]
 */

static
void
gfVecAddmul (
	GF8*	 __restrict__ d,
	const GF8		  b,
	const GF8* __restrict__ s,
	uint16_t		  len	/* length of vectors */
	)
{
	uint_fast16_t i;
#ifdef USE_GALOIS_SSE3
	uint_fast16_t count16;
#else
	uint_fast16_t count8;
#endif

	if (ZuUnlikely(b == 0))
		return;

#ifdef USE_GALOIS_MUL_LUT
	const GF8* gfmul_b = &gftable[ (uint16_t)b << 8 ];
#endif

/* Implementation per the Intel IPP whitepaper
 * The Use of Finite Field GF(256) in the Performance Primitives (2008)
 */
#ifdef USE_GALOIS_SSE3
	i = 0;
	count16 = len >> 4;		/* 16-way unrolls */
	if (count16)
	{
/* generate nibble size lookup table for feeding into SSE3 instruction PSHUFB */
		struct {
			GF8	hi[ZmqPGM_GF_NO_ELEMENTS][16];
			GF8	lo[ZmqPGM_GF_NO_ELEMENTS][16];
		} nibble_gftable;
		for (int i = 0; i < ZmqPGM_GF_NO_ELEMENTS; i++) {
			for (int j = 0; j < 16; j++) {
				nibble_gftable.hi[i][j] = gfmul (i, j << 4);
				nibble_gftable.lo[i][j] = gfmul (i, j);
			}
		}

/* operate on GF((2^4)^2) */
		const __m128i hi = _mm_loadu_si128 ((const __m128i*)nibble_gftable.hi[ b ]);
		const __m128i lo = _mm_loadu_si128 ((const __m128i*)nibble_gftable.lo[ b ]);
		const __m128i nibble_mask = _mm_set1_epi8 (0x0f);
		while (count16--) {
			const __m128i dst = _mm_load_si128 ((__m128i *)(&d[i]));
			const __m128i src = _mm_load_si128 ((__m128i *)(&s[i]));
			__m128i tmp = _mm_shuffle_epi8 (lo, _mm_and_si128 (nibble_mask, src));
			tmp = _mm_xor_si128 (tmp, _mm_shuffle_epi8 (hi,
			  _mm_and_si128 (nibble_mask, _mm_srli_epi64 (src, 4))));

			tmp = _mm_xor_si128 (dst, tmp);
			_mm_store_si128 ((__m128i *)(&d[i]), tmp);
			i += 16;
		}

/* remaining */
		len %= 16;
	}
#else
	i = 0;
	count8 = len >> 3;		/* 8-way unrolls */
	if (count8)
	{
		while (count8--) {
#	ifdef USE_GALOIS_MUL_LUT
			d[i  ] ^= gfmul_b[ s[i  ] ];
			d[i+1] ^= gfmul_b[ s[i+1] ];
			d[i+2] ^= gfmul_b[ s[i+2] ];
			d[i+3] ^= gfmul_b[ s[i+3] ];
			d[i+4] ^= gfmul_b[ s[i+4] ];
			d[i+5] ^= gfmul_b[ s[i+5] ];
			d[i+6] ^= gfmul_b[ s[i+6] ];
			d[i+7] ^= gfmul_b[ s[i+7] ];
#	else
			d[i  ] ^= gfmul( b, s[i  ] );
			d[i+1] ^= gfmul( b, s[i+1] );
			d[i+2] ^= gfmul( b, s[i+2] );
			d[i+3] ^= gfmul( b, s[i+3] );
			d[i+4] ^= gfmul( b, s[i+4] );
			d[i+5] ^= gfmul( b, s[i+5] );
			d[i+6] ^= gfmul( b, s[i+6] );
			d[i+7] ^= gfmul( b, s[i+7] );
#	endif
			i += 8;
		}

/* remaining */
		len %= 8;
	}
#endif

	while (len--) {
#ifdef USE_GALOIS_MUL_LUT
		d[i] ^= gfmul_b[ s[i] ];
#else
		d[i] ^= gfmul( b, s[i] );
#endif
		i++;
	}
}

/* Basic matrix multiplication.
 *
 * C = AB
 *         n
 * c_i,j = ∑  a_i,j × b_r,j = a_i,1 × b_1,j + a_i,2 × b_2,j + ⋯ + a_i,n × b_n,j
 *        r=1
 */

static
void
matmul (
	const GF8* __restrict__ a,	/* m-by-n */
	const GF8* __restrict__ b,	/* n-by-p */
	GF8*	 __restrict__ c,	/* ∴ m-by-p */
	const uint16_t		  m,
	const uint16_t		  n,
	const uint16_t		  p
	)
{
	for (uint_fast16_t j = 0; j < m; j++)
	{
		for (uint_fast16_t i = 0; i < p; i++)
		{
			GF8 sum = 0;

			for (uint_fast16_t k = 0; k < n; k++)
			{
				sum ^= gfmul ( a[ (j * n) + k ], b[ (k * p) + i ] );
			}

			c[ (j * p) + i ] = sum;
		}
	}
}

/* Generic square matrix inversion
 */

#ifdef USE_XOR_SWAP
/* whilst cute the xor swap is quite slow */
#define SWAP(a, b)	(((a) ^= (b)), ((b) ^= (a)), ((a) ^= (b)))
#else
#define SWAP(a, b)	do { const GF8 _t = (b); (b) = (a); (a) = _t; } while (0)
#endif

static
void
matinv (
	GF8*		M,		/* is n-by-n */
	const uint8_t		n
	)
{
	auto pivot_rowsStorage = ZmScratch(uint8_t, n);
	uint8_t* pivot_rows = pivot_rowsStorage.data();
	auto pivot_colsStorage = ZmScratch(uint8_t, n);
	uint8_t* pivot_cols = pivot_colsStorage.data();
	auto pivotsStorage = ZmScratch(bool, n);
	bool* pivots = pivotsStorage.data();
	memset (pivots, 0, sizeof (bool) * n);

	auto identityStorage = ZmScratch(GF8, n);
	GF8* identity = identityStorage.data();
	memset (identity, 0, sizeof (GF8) * n);

	for (uint_fast8_t i = 0; i < n; i++)
	{
		uint_fast8_t row = 0, col = 0;

/* check diagonal for new pivot */
		if (!pivots[ i ] && M[ (i * n) + i ])
		{
			row = col = i;
		}
		else
		{
			for (uint_fast8_t j = 0; j < n; j++)
			{
				if (pivots[ j ]) continue;

				for (uint_fast8_t x = 0; x < n; x++)
				{
					if (!pivots[ x ] && M[ (j * n) + x ])
					{
						row = j;
						col = x;
						goto found;
					}
				}
			}
		}

found:
		pivots[ col ] = true;

/* pivot */
		if (row != col)
		{
			for (uint_fast8_t x = 0; x < n; x++)
			{
				GF8 *pivot_row = &M[ (row * n) + x ],
					  *pivot_col = &M[ (col * n) + x ];
				SWAP( *pivot_row, *pivot_col );
			}
		}

/* save location */
		pivot_rows[ i ] = row;
		pivot_cols[ i ] = col;

/* divide row by pivot element */
		if (M[ (col * n) + col ] != 1)
		{
			const GF8 c = M[ (col * n) + col ];
					    M[ (col * n) + col ] = 1;

			for (uint_fast8_t x = 0; x < n; x++)
			{
				M[ (col * n) + x ] = gfdiv( M[ (col * n) + x ], c );
			}
		}

/* reduce if not an identity row */
		identity[ col ] = 1;
		if (memcmp (&M[ (col * n) ], identity, n * sizeof(GF8)))
		{
			for (	uint_fast8_t x = 0;
				x < n;
				x++ )
			{
				if (x == col) continue;

				const GF8 c = M[ (x * n) + col ];
						    M[ (x * n) + col ] = 0;

				gfVecAddmul (&M[ x * n ], c, &M[ col * n ], n);
			}
		}
		identity[ col ] = 0;
	}

/* revert all pivots */
	for (int_fast16_t i = n - 1; i >= 0; i--)
	{
		if (pivot_rows[ i ] != pivot_cols[ i ])
		{
			for (uint_fast8_t j = 0; j < n; j++)
			{
				GF8 *pivot_row = &M[ (j * n) + pivot_rows[ i ] ],
					  *pivot_col = &M[ (j * n) + pivot_cols[ i ] ];
				SWAP( *pivot_row, *pivot_col );
			}
		}
	}
}

/* Gauss–Jordan elimination optimised for Vandermonde matrices
 *
 * matrix = matrix⁻¹
 *
 * A Vandermonde matrix exhibits geometric progression in each row:
 *
 *     ⎡  1  α₁  α₁² ⋯ α₁^^(n-1) ⎤
 * V = ⎢  1  α₂  α₂² ⋯ α₂^^(n-1) ⎥
 *     ⎣  1  α₃  α₃² ⋯ α₃^^(n-1) ⎦
 *
 * First column is actually α_m⁰, second column is α_m¹.
 *
 * nb: produces a modified Vandermonde matrix optimised for subsequent
 * multiplication terms.
 */

static
void
matinvVandermonde (
	GF8*		V,		/* is n-by-n */
	const uint8_t		n
	)
{
/* trivial cases */
	if (n == 1) return;

/* P_j(α) is polynomial of degree n - 1 defined by
 *
 *          n
 * P_j(α) = ∏ (α - α_m)
 *         m=1
 *
 * 1: Work out coefficients.
 */

	auto PStorage = ZmScratch(GF8, n);
	GF8* P = PStorage.data();
	memset (P, 0, sizeof (GF8) * n);

/* copy across second row, i.e. j = 2 */
	for (uint_fast8_t i = 0; i < n; i++)
	{
		P[ i ] = V[ (i * n) + 1 ];
	}

	auto alphaStorage = ZmScratch(GF8, n);
	GF8* alpha = alphaStorage.data();
	memset (alpha, 0, sizeof (GF8) * n);

	alpha[ n - 1 ] = P[ 0 ];
	for (uint_fast8_t i = 1; i < n; i++)
	{
		for (uint_fast8_t j = (n - i); j < (n - 1); j++)
		{
			alpha[ j ] ^= gfmul( P[ i ], alpha[ j + 1 ] );
		}
		alpha[ n - 1 ] ^= P[ i ];
	}

/* 2: Obtain numberators and denominators by synthetic division.
 */

	auto bStorage = ZmScratch(GF8, n);
	GF8* b = bStorage.data();
	b[ n - 1 ] = 1;
	for (uint_fast8_t j = 0; j < n; j++)
	{
		const GF8 xx = P[ j ];
		GF8 t = 1;

/* skip first iteration */
		for (int_fast16_t i = n - 2; i >= 0; i--)
		{
			b[ i ] = alpha[ i + 1 ] ^ gfmul( xx, b[ i + 1 ] );
			t = gfmul( xx, t ) ^ b[ i ];
		}

		for (uint_fast8_t i = 0; i < n; i++)
		{
			V[ (i * n) + j ] = gfdiv ( b[ i ], t );
		}
	}
}

/* create the generator matrix of a reed-solomon code.
 *
 *          s             GM            e
 *   ⎧  ⎡   s₀  ⎤   ⎡ 1 0     0 ⎤   ⎡   e₀  ⎤  ⎫
 *   ⎪  ⎢   ⋮   ⎥   ⎢ 0 1       ⎥ = ⎢   ⋮   ⎥  ⎬ n
 * k ⎨  ⎢   ⋮   ⎥ × ⎢     ⋱     ⎥   ⎣e_{n-1}⎦  ⎭
 *   ⎪  ⎢   ⋮   ⎥   ⎢       ⋱   ⎥
 *   ⎩  ⎣s_{k-1}⎦   ⎣ 0 0     1 ⎦
 *
 * e = s × GM
 */

void
ReedSolomon::create(
	const uint8_t		n,
	const uint8_t		k
	)
{
	ZmAssert(n > 0);
	ZmAssert(k > 0);

	this->n	= n;
	this->k	= k;
	GM.length(unsigned(n) * k, true);
	RM.length(unsigned(k) * k, true);

/* alpha = root of primitive polynomial of degree m
 *                 ( 1 + x² + x³ + x⁴ + x⁸ )
 *
 * V = Vandermonde matrix of k rows and n columns.
 *
 * Be careful, Harry!
 */
#ifdef USE_MALLOC_MATRIX
	GF8* V = ZmqPGM_NEW0 (GF8, n * k);
#else
	auto VStorage = ZmScratch(GF8, unsigned(n) * k);
	GF8* V = VStorage.data();
	memset (V, 0, n * k);
#endif
	GF8* p = V + k;
	V[0] = 1;
	for (uint_fast8_t j = 0; j < (n - 1); j++)
	{
		for (uint_fast8_t i = 0; i < k; i++)
		{
/* the {i, j} entry of V_{k,n} is v_{i,j} = α^^(i×j),
 * where 0 <= i <= k - 1 and 0 <= j <= n - 1.
 */
			*p++ = gfantilog[ ( i * j ) % ZmqPGM_GF_MAX ];
		}
	}

/* This generator matrix would create a Maximum Distance Separable (MDS)
 * matrix, a systematic result is required, i.e. original data is left
 * unchanged.
 *
 * GM = V_{k,k}⁻¹ × V_{k,n}
 *
 * 1: matrix V_{k,k} formed by the first k columns of V_{k,n}
 */
	GF8* V_kk = V;
	GF8* V_kn = V + (k * k);

/* 2: invert it
 */
	matinvVandermonde (V_kk, k);

/* 3: multiply by V_{k,n}
 */
	matmul (V_kn, V_kk, GM.data() + (k * k), n - k, k, k);

#ifdef USE_MALLOC_MATRIX
	memFree (V);
#endif

/* 4: set identity matrix for original data
 */
	for (uint_fast8_t i = 0; i < k; i++)
	{
		GM[ (i * k) + i ] = 1;
	}
}

void
ReedSolomon::destroy()
{
	GM.null();
	RM.null();
}

/* create a parity packet from a vector of original data packets and
 * FEC block packet offset.
 */

void
ReedSolomon::encode(
	const GF8** __restrict__ src,		/* length rs_t::k */
	const uint8_t		   offset,
	GF8*	  __restrict__ dst,
	const uint16_t		   len
	)
{
	ZmAssert(NULL != src);
	ZmAssert(offset >= k && offset < n);	/* parity packet */
	ZmAssert(NULL != dst);
	ZmAssert(len > 0);

	memset (dst, 0, len);
	for (uint_fast8_t i = 0; i < k; i++)
	{
		const GF8 c = GM[ (offset * k) + i ];
		gfVecAddmul (dst, c, src[i], len);
	}
}

/* original data block of packets with missing packet entries replaced
 * with on-demand parity packets.
 */

void
ReedSolomon::decode_parity_inline(
	GF8**    __restrict__ block,		/* length rs_t::k */
	const uint8_t* __restrict__	offsets,
	  /* offsets within FEC block, 0 < offset < n */
	const uint16_t	        len		/* packet length */
	)
{
	ZmAssert(NULL != block);
	ZmAssert(NULL != offsets);
	ZmAssert(len > 0);

/* create new recovery matrix from generator
 */
	for (uint_fast8_t i = 0; i < k; i++)
	{
		if (offsets[i] < k) {
			memset (&RM[ i * k ], 0, k * sizeof(GF8));
			RM[ (i * k) + i ] = 1;
			continue;
		}
		memcpy (&RM[ i * k ], &GM[ offsets[ i ] * k ], k * sizeof(GF8));
	}

/* invert */
	matinv(RM.data(), k);

	unsigned missing = 0;
	for (unsigned j = 0; j < k; ++j) missing += offsets[j] >= k;
	const unsigned workspaceSize = missing * len;
	auto workspace = ZmScratch(GF8, workspaceSize);
	auto* erasure = workspace.data();

	// Compute all missing rows before copying into their input buffers.
	for (unsigned j = 0; j < k; ++j) {
		if (offsets[j] < k) continue;
		memset(erasure, 0, len);
		for (unsigned i = 0; i < k; ++i)
			gfVecAddmul(erasure, RM[(j * k) + i], block[i], len);
		erasure += len;
	}

	erasure = workspace.data();
	for (unsigned j = 0; j < k; ++j) {
		if (offsets[j] < k) continue;
		memcpy(block[j], erasure, len);
		erasure += len;
	}
}

/* entire FEC block of original data and parity packets.
 *
 * erased packet buffers must be zeroed.
 */

void
ReedSolomon::decode_parity_appended(
	GF8**    __restrict__ block,	/* length rs_t::n, the FEC block */
	const uint8_t* __restrict__ offsets,	/* ordered index of packets */
	const uint16_t	        len		/* packet length */
	)
{
	ZmAssert(NULL != block);
	ZmAssert(NULL != offsets);
	ZmAssert(len > 0);

/* create new recovery matrix from generator
 */
	for (uint_fast8_t i = 0; i < k; i++)
	{
		if (offsets[i] < k) {
			memset (&RM[ i * k ], 0, k * sizeof(GF8));
			RM[ (i * k) + i ] = 1;
			continue;
		}
		memcpy (&RM[ i * k ], &GM[ offsets[ i ] * k ], k * sizeof(GF8));
	}

/* invert */
	matinv(RM.data(), k);

/* multiply out, through the length of erasures[] */
	for (uint_fast8_t j = 0; j < k; j++)
	{
		if (offsets[ j ] < k)
			continue;

		uint_fast8_t p = k;
		GF8* erasure = block[ j ];
		for (uint_fast8_t i = 0; i < k; i++)
		{
			GF8* src;
			if (offsets[ i ] < k)
				src = block[ i ];
			else
				src = block[ p++ ];
			const GF8 c = RM[ (j * k) + i ];
			gfVecAddmul (erasure, c, src, len);
		}
	}
}

/* eof */

} // namespace Zmq::PGMImpl
