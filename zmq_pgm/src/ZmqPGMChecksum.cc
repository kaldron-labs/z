//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// PGM checksum and checksum-copy routines.
//
// Checksum performance is typically proportional to clock speed independent
// of chipset.	Counter to this memcpy() performance on Nehalem and newer
// chipsets can be significantly more efficient per bit when running a
// checksum-copy.
//
// TBD: Intel ADX enables acceleration of checksumming for instances such as
// IPoIB by multi-precision add-carry instruction extensions:
// https://lkml.org/lkml/2013/10/11/534
//
// TBD: AVX-512 acceleration.
//
// TBD: Checksum HCA acceleration via IB_DEVICE_RAW_IP_CSUM and similar.
//
// Reminder: MSVC does not support inline assembler with Win64.
//
// Copyright (c) 2006-2016 Miru Limited.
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

#include <string.h>

#include <zof/ZuByteSwap.hh>

#include <zof/ZmAssert.hh>

#include <zof/ZiLog.hh>

#include <zof/ZmqPGMChecksum.hh>
#include <zof/ZmqPGMFixed.hh>

#ifdef _MSC_VER
#include <intrin.h>
#else
#if defined(__i386__) || defined(__x86_64__)
#include <x86intrin.h>
#endif
#endif

namespace Zmq::PGMImpl {

// Source and destination may have different alignment.
template <typename T>
static inline T loadWord(const uint8_t *src)
{
  T word;
  memcpy(&word, src, sizeof(T));
  return word;
}

template <typename T>
static inline T copyWord(uint8_t *dst, const uint8_t *src)
{
  T word = loadWord<T>(src);
  memcpy(dst, &word, sizeof(T));
  return word;
}


static uint16_t do_csum_8bit(const uint8_t *, uint16_t, uint32_t);
static uint16_t do_csum_16bit(const uint8_t *, uint16_t, uint32_t);
static uint16_t do_csum_32bit(const uint8_t *, uint16_t, uint32_t);
static uint16_t do_csum_64bit(const uint8_t *, uint16_t, uint32_t);
#if defined(__amd64) || defined(__x86_64__)
static uint16_t do_csum_vector(const uint8_t *, uint16_t, uint32_t);
#endif
// MMX - First generation SIMD instructions, MMX registers are shared with x87 FPU.
#if defined(__MMX__)
static uint16_t do_csum_mmx(const uint8_t *, uint16_t, uint32_t);
#endif
// SSE - Integer math support only extends the set of 64-bit operations.
// SSE2 - Adds integer instructions on __m128 types.
#if defined(__SSE2__) || defined(_M_AMD64) || defined(_M_X64)
static uint16_t do_csum_sse2(const uint8_t *, uint16_t, uint32_t);
#endif
// SSE3 - Adds unalighed load instruction LDDQU (_mm_lddqu_si128), but no store.
#if defined(__SSE3__) || defined(_M_AMD64) || defined(_M_X64)
static uint16_t do_csum_sse3(const uint8_t *, uint16_t, uint32_t);
#endif
// SSSE3 - Introduces more packed integer operations.
// SSE4.1 - Adds packed zero extension to wider types.
#if defined(__SSE4_1__) || defined(_M_AMD64) || defined(_M_X64)
static uint16_t do_csum_sse41(const uint8_t *, uint16_t, uint32_t);
#endif
// SSE4.2 - Adds STTN and CRC32 operations.
// POPCNT & LZNCT
// SSE4a - Streaming store and combined mask-shift operation.
// AVX - New three operand instructions.
// AVX2 - Expands existing instructions to 256-bit operands.
#if defined(__AVX2__) || defined(_M_AMD64) || defined(_M_X64)
static uint16_t do_csum_avx2(const uint8_t *, uint16_t, uint32_t);
#endif
// F16C (SSE5) - Floating point conversion.
// XOP - Extended operations. including integer FMA. horizontal arithmetic.
// FMA - Fused multiply-add.
// AVX-512 - Adds 512-bit operands.

static uint16_t (*do_csum)(const uint8_t *, uint16_t, uint32_t) = NULL;
static uint16_t (*do_csumcpy)(const uint8_t *src, uint8_t *dst, uint16_t len,
			      uint32_t csum) = NULL;

// Explicitly protecting against alignment issues, so hush compiler.
#if (__GNUC__ > 4) || (__GNUC__ == 4 && __GNUC_MINOR__ >= 6) || defined(__clang__)
#pragma GCC diagnostic ignored "-Wcast-align"
#endif

// Endian independent checksum routine.
//
// Avoid direct usage of reg8 & reg16 operators as latency cannot be eliminated
// on Ivy Bridge Intel microarchitecture.  Similarly punt to the compiler to avoid
// partial register stalls.

static uint16_t do_csum_8bit(const uint8_t *buf, uint16_t len, uint32_t csum)
{
  Fixed32 acc = csum;

  while (len >= sizeof(uint16_t)) {
    // first byte as most significant
    uint_fast16_t word16 = (*buf++) << 8;
    // second byte as least significant
    word16 |= (*buf++);
    acc += word16;
    len -= 2;
  }
  // trailing odd byte
  if (len > 0) {
    const uint_fast16_t word16 = (*buf) << 8;
    acc += word16;
  }
  // fold accumulator down to 16-bits
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  return ZuBE<uint16_t>(uint16_t(acc));
}

// Checksum and copy.  The theory being that cache locality benefits
// calculation of the checksum whilst reading to copy.	The concern
// however is that string operations may execute significantly faster
// allowing a basic pipeline model to be preferred.
//
// Each CPU generation exhibits different characteristics, especially
// with introduction of operators that can use wider data paths.
static uint16_t do_csumcpy_8bit(const uint8_t *src, uint8_t *dst,
				uint16_t len, uint32_t csum)
{
  Fixed32 acc = csum;

  while (len >= sizeof(uint16_t)) {
    // first byte as most significant
    uint_fast16_t word16 = (*dst++ = *src++) << 8;
    // second byte as least significant
    word16 |= (*dst++ = *src++);
    acc += word16;
    len -= 2;
  }
  // trailing odd byte
  if (len > 0) {
    const uint_fast16_t word16 = (*dst = *src) << 8;
    acc += word16;
  }
  // fold accumulator down to 16-bits
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  return ZuBE<uint16_t>(uint16_t(acc));
}

// When handling 16-bit words do not assume the pointer provided is aligned on
// a word.  Aligned reads will also perform faster on platforms that support
// unaligned word accesses.
//
// Per Intel Rule #17,
// http://www.intel.com/content/dam/doc/manual/64-ia-32-architectures-optimization-manual.pdf
//
// A Pentium 4 can predict exit branch for 16 or fewer iterations.  Conversely
// the Pentium M recommends not unrolling above 64 iterations.
static uint16_t do_csum_16bit(const uint8_t *buf, uint16_t len, uint32_t csum)
{
  Fixed32 acc = csum;
  uint8_t remainder[2]{};
  uint_fast16_t count8;
  bool is_odd;

  // empty buffer
  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  is_odd = (uintptr_t(buf) & 1);
  // align first byte
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *buf++;
    len--;
  }
  // 8-byte unrolls
  count8 = len >> 3;
  while (count8--) {
    acc += loadWord<uint16_t>(buf);
    acc += loadWord<uint16_t>(buf + 2);
    acc += loadWord<uint16_t>(buf + 4);
    acc += loadWord<uint16_t>(buf + 6);
    buf += 8;
  }
  len %= 8;
  // final 7 bytes
  while (len >= sizeof(uint16_t)) {
    const uint_fast16_t word16 = loadWord<uint16_t>(buf);
    acc += word16;
    len -= 2;
    buf += 2;
  }
  // trailing odd byte
  if (len > 0) {
    remainder[0] = *buf;
  }
  acc += ZuCast<uint16_t>(remainder);
  // fold accumulator down to 16-bits
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}

static uint16_t do_csumcpy_16bit(const uint8_t *src, uint8_t *dst,
				 uint16_t len, uint32_t csum)
{
  Fixed32 acc = csum;
  uint8_t remainder[2]{};
  uint_fast16_t count8;
  bool is_odd;

  // empty buffer
  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  is_odd = (uintptr_t(src) & 1);
  // align first byte
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *dst++ = *src++;
    len--;
  }
  // 8-byte unrolls, anything larger than 16-byte or less than 8 loses performance
  count8 = len >> 3;
  while (count8--) {
    acc += copyWord<uint16_t>(dst, src);
    acc += copyWord<uint16_t>(dst + 2, src + 2);
    acc += copyWord<uint16_t>(dst + 4, src + 4);
    acc += copyWord<uint16_t>(dst + 6, src + 6);
    src += 8;
    dst += 8;
  }
  len %= 8;
  // final 7 bytes
  while (len >= sizeof(uint16_t)) {
    const uint_fast16_t word16 = copyWord<uint16_t>(dst, src);
    acc += word16;
    len -= 2;
    src += 2;
    dst += 2;
  }
  // trailing odd byte
  if (len > 0) {
    remainder[0] = *dst = *src;
  }
  acc += ZuCast<uint16_t>(remainder);
  // fold accumulator down to 16-bits
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}

static uint16_t do_csum_32bit(const uint8_t *buf, uint16_t len, uint32_t csum)
{
  Fixed32 acc = csum;
  uint8_t remainder[2]{};
  uint_fast16_t count;
  bool is_odd;

  // empty buffer
  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  is_odd = (uintptr_t(buf) & 1);
  // align first byte
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *buf++;
    len--;
  }
  // 16-bit words
  count = len >> 1;
  if (count) {
    if (uintptr_t(buf) & 2) {
      const uint_fast16_t t = loadWord<uint16_t>(buf);
      acc += t;
      count--;
      len -= 2;
      buf += 2;
    }
    // 32-bit words
    count >>= 1;
    if (count) {
      while (count--) {
	const Fixed32 word32 = loadWord<uint32_t>(buf);
	acc += word32;
	// detect carry without native adc operator
	if (acc < word32)
	  acc++;
	buf += 4;
      }
      acc = (acc >> 16) + (acc & 0xffff);
    }
    if (len & 2) {
      const uint_fast16_t t = loadWord<uint16_t>(buf);
      acc += t;
      buf += 2;
    }
  }
  // trailing odd byte
  if (len & 1) {
    remainder[0] = *buf;
  }
  acc += ZuCast<uint16_t>(remainder);
  // fold accumulator down to 16-bits
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}

static uint16_t do_csumcpy_32bit(const uint8_t *src, uint8_t *dst,
				 uint16_t len, uint32_t csum)
{
  Fixed32 acc = csum;
  uint8_t remainder[2]{};
  uint_fast16_t count;
  bool is_odd;

  // empty buffer
  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  is_odd = (uintptr_t(src) & 1);
  // align first byte
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *dst++ = *src++;
    len--;
  }
  // 16-bit words
  count = len >> 1;
  if (count) {
    if (uintptr_t(src) & 2) {
      const uint_fast16_t word16 = copyWord<uint16_t>(dst, src);
      acc += word16;
      count--;
      len -= 2;
      src += 2;
      dst += 2;
    }
    // 32-bit words
    count >>= 1;
    if (count) {
      while (count--) {
	const Fixed32 word32 = copyWord<uint32_t>(dst, src);
	acc += word32;
	if (acc < word32)
	  acc++;
	src += 4;
	dst += 4;
      }
      acc = (acc >> 16) + (acc & 0xffff);
    }
    if (len & 2) {
      const uint_fast16_t word16 = copyWord<uint16_t>(dst, src);
      acc += word16;
      src += 2;
      dst += 2;
    }
  }
  // trailing odd byte
  if (len & 1) {
    remainder[0] = *dst = *src;
  }
  acc += ZuCast<uint16_t>(remainder);
  // fold accumulator down to 16-bits
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}

// best if architecture has native 64-bit words

static uint16_t do_csum_64bit(const uint8_t *buf, uint16_t len, uint32_t csum)
{
  uint_fast64_t acc = csum;
  uint8_t remainder[2]{};
  uint_fast16_t count;
  bool is_odd;

  // empty buffer
  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  is_odd = (uintptr_t(buf) & 1);
  // align first byte
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *buf++;
    len--;
  }
  // 16-bit words
  count = len >> 1;
  if (count) {
    if (uintptr_t(buf) & 2) {
      const uint_fast16_t word16 = loadWord<uint16_t>(buf);
      acc += word16;
      count--;
      len -= 2;
      buf += 2;
    }
    // 32-bit words
    count >>= 1;
    if (count) {
      if (uintptr_t(buf) & 4) {
	const Fixed32 word32 = loadWord<uint32_t>(buf);
	acc += word32;
	count--;
	len -= 4;
	buf += 4;
      }
      // 64-bit words
      count >>= 1;
      if (count) {
	while (count) {
	  const uint_fast64_t word64 = loadWord<uint64_t>(buf);
	  acc += word64;
	  if (acc < word64)
	    acc++;
	  count--;
	  buf += 8;
	}
	acc = (acc >> 32) + (acc & 0xffffffff);
      }
      if (len & 4) {
	const Fixed32 word32 = loadWord<uint32_t>(buf);
	acc += word32;
	buf += 4;
      }
    }
    if (len & 2) {
      const uint_fast16_t word16 = loadWord<uint16_t>(buf);
      acc += word16;
      buf += 2;
    }
  }
  // trailing odd byte
  if (len & 1) {
    remainder[0] = *buf;
  }
  acc += ZuCast<uint16_t>(remainder);
  // fold accumulator down to 16-bits
  acc = (acc >> 32) + (acc & 0xffffffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}

static uint16_t do_csumcpy_64bit(const uint8_t *src, uint8_t *dst,
				 uint16_t len, uint32_t csum)
{
  uint_fast64_t acc = csum;
  uint8_t remainder[2]{};
  uint_fast16_t count;
  bool is_odd;

  // empty buffer
  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  is_odd = (uintptr_t(src) & 1);
  // align first byte
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *dst++ = *src++;
    len--;
  }
  // 16-bit words
  count = len >> 1;
  if (count) {
    if (uintptr_t(src) & 2) {
      const uint_fast16_t word16 = copyWord<uint16_t>(dst, src);
      acc += word16;
      count--;
      len -= 2;
      src += 2;
      dst += 2;
    }
    // 32-bit words
    count >>= 1;
    if (count) {
      if (uintptr_t(src) & 4) {
	const Fixed32 word32 = copyWord<uint32_t>(dst, src);
	acc += word32;
	count--;
	len -= 4;
	src += 4;
	dst += 4;
      }
      // 64-bit words
      count >>= 1;
      if (count) {
	// 64-byte blocks
	uint_fast16_t count64 = count >> 3;
	if (count64) {
	  while (count64) {
	    uint_fast64_t word64;
	    word64 = copyWord<uint64_t>(dst, src);
	    acc += word64;
	    if (acc < word64)
	      acc++;
	    word64 = copyWord<uint64_t>(dst + 8, src + 8);
	    acc += word64;
	    if (acc < word64)
	      acc++;
	    word64 = copyWord<uint64_t>(dst + 16, src + 16);
	    acc += word64;
	    if (acc < word64)
	      acc++;
	    word64 = copyWord<uint64_t>(dst + 24, src + 24);
	    acc += word64;
	    if (acc < word64)
	      acc++;
	    word64 = copyWord<uint64_t>(dst + 32, src + 32);
	    acc += word64;
	    if (acc < word64)
	      acc++;
	    word64 = copyWord<uint64_t>(dst + 40, src + 40);
	    acc += word64;
	    if (acc < word64)
	      acc++;
	    word64 = copyWord<uint64_t>(dst + 48, src + 48);
	    acc += word64;
	    if (acc < word64)
	      acc++;
	    word64 = copyWord<uint64_t>(dst + 56, src + 56);
	    acc += word64;
	    if (acc < word64)
	      acc++;
	    count64--;
	    src += 64;
	    dst += 64;
	  }
	  acc = (acc >> 32) + (acc & 0xffffffff);
	  count %= 8;
	}

	// last 56 bytes
	while (count) {
	  const uint64_t word64 = copyWord<uint64_t>(dst, src);
	  acc += word64;
	  if (acc < word64)
	    acc++;
	  count--;
	  src += 8;
	  dst += 8;
	}
	acc = (acc >> 32) + (acc & 0xffffffff);
      }
      if (len & 4) {
	const uint32_t word32 = copyWord<uint32_t>(dst, src);
	acc += word32;
	src += 4;
	dst += 4;
      }
    }
    if (len & 2) {
      const uint16_t word16 = copyWord<uint16_t>(dst, src);
      acc += word16;
      src += 2;
      dst += 2;
    }
  }
  // trailing odd byte
  if (len & 1) {
    remainder[0] = *dst = *src;
  }
  acc += ZuCast<uint16_t>(remainder);
  // fold accumulator down to 16-bits
  acc = (acc >> 32) + (acc & 0xffffffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}

#if defined(__amd64) || defined(__x86_64__)
// SIMD instructions unique to AMD/Intel 64-bit, so always little endian.  Any compiler but MSVC
// 64-bit.

static uint16_t do_csum_vector(const uint8_t *buf, uint16_t len, uint32_t csum)
{
  uint64_t acc = csum; // fixed size for asm
  uint8_t remainder[2]{}; // fixed size for endian swap
  uint_fast16_t count;
  bool is_odd;

  // empty buffer
  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  // align first byte
  is_odd = (uintptr_t(buf) & 1);
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *buf++;
    len--;
  }
  // 16-bit words
  count = len >> 1;
  if (count) {
    if (uintptr_t(buf) & 2) {
      const uint16_t word16 = loadWord<uint16_t>(buf);
      acc += word16;
      count--;
      len -= 2;
      buf += 2;
    }
    // 32-bit words
    count >>= 1;
    if (count) {
      if (uintptr_t(buf) & 4) {
	const uint32_t word32 = loadWord<uint32_t>(buf);
	acc += word32;
	count--;
	len -= 4;
	buf += 4;
      }
      // 64-bit words
      count >>= 1;
      if (count) {
	while (count) {
	  uint64_t carry = 0;
	  __asm__ volatile(
	    "addq %1, %0\n\t"
	    "adcq %2, %0"
	    : "=r"(acc)
	    : "m"(*reinterpret_cast<const uint64_t *>(buf)), "r"(carry), "0"(acc)
	    : "cc");
	  if (carry)
	    acc++;
	  count--;
	  buf += 8;
	}
	acc = (acc >> 32) + (acc & 0xffffffff);
      }
      if (len & 4) {
	const uint32_t word32 = loadWord<uint32_t>(buf);
	acc += word32;
	buf += 4;
      }
    }
    if (len & 2) {
      const uint16_t word16 = loadWord<uint16_t>(buf);
      acc += word16;
      buf += 2;
    }
  }
  // trailing odd byte
  if (len & 1) {
    remainder[0] = *buf;
  }
  acc += ZuCast<uint16_t>(remainder);
  // fold accumulator down to 16-bits
  acc = (acc >> 32) + (acc & 0xffffffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}

static uint16_t do_csumcpy_vector(const uint8_t *src, uint8_t *dst,
				  uint16_t len, uint32_t csum)
{
  uint64_t acc = csum; // fixed size for asm
  uint8_t remainder[2]{}; // fixed size for endian swap
  uint_fast16_t count;
  bool is_odd;

  // empty buffer
  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  // fill cache line with source buffer, invalidate destination buffer,
  // perversly for testing high temporal locality is better than no locality,
  // whilst in production no locality may be preferred depending on skb re-use.
  // align first byte
  is_odd = (uintptr_t(src) & 1);
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *dst++ = *src++;
    len--;
  }
  // 16-bit words
  count = len >> 1;
  if (count) {
    if (uintptr_t(src) & 2) {
      const uint16_t word16 = copyWord<uint16_t>(dst, src);
      acc += word16;
      count--;
      len -= 2;
      src += 2;
      dst += 2;
    }
    // 32-bit words
    count >>= 1;
    if (count) {
      if (uintptr_t(src) & 4) {
	const uint32_t word32 = copyWord<uint32_t>(dst, src);
	acc += word32;
	count--;
	len -= 4;
	src += 4;
	dst += 4;
      }
      // 64-bit words
      count >>= 1;
      if (count) {
	// 64-byte blocks
	uint_fast16_t count64 = count >> 3;

	while (count64) {
	  uint64_t carry = 0;
	  __asm__ volatile(
	    "movq 0*8(%1), %%r8\n\t" // load
	    "movq 1*8(%1), %%r9\n\t"
	    "movq 2*8(%1), %%r10\n\t"
	    "movq 3*8(%1), %%r11\n\t"
	    "movq 4*8(%1), %%r12\n\t"
	    "movq 5*8(%1), %%r13\n\t"
	    "movq 6*8(%1), %%r14\n\t"
	    "movq 7*8(%1), %%r15\n\t"
	    "adcq %%r8, %0\n\t"
	    // checksum
	    "adcq %%r9, %0\n\t"
	    "adcq %%r10, %0\n\t"
	    "adcq %%r11, %0\n\t"
	    "adcq %%r12, %0\n\t"
	    "adcq %%r13, %0\n\t"
	    "adcq %%r14, %0\n\t"
	    "adcq %%r15, %0\n\t"
	    "adcq %3, %0\n\t"
	    "movq %%r8, 0*8(%2)\n\t" // save
	    "movq %%r9, 1*8(%2)\n\t"
	    "movq %%r10, 2*8(%2)\n\t"
	    "movq %%r11, 3*8(%2)\n\t"
	    "movq %%r12, 4*8(%2)\n\t"
	    "movq %%r13, 5*8(%2)\n\t"
	    "movq %%r14, 6*8(%2)\n\t"
	    "movq %%r15, 7*8(%2)"
	    : "=r"(acc)
	    : "r"(src), "r"(dst), "r"(carry), "0"(acc)
	    : "cc", "memory", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15");
	  if (carry)
	    acc++;
	  count64--;
	  src += 64;
	  dst += 64;
	}
	count %= 8;
	// last 56 bytes
	while (count) {
	  uint64_t carry = 0;
	  __asm__ volatile(
	    "addq %1, %0\n\t"
	    "adcq %2, %0"
	    : "=r"(acc)
	    : "m"(*reinterpret_cast<const uint64_t *>(src)), "r"(carry), "0"(acc)
	    : "cc");
	  if (carry)
	    acc++;
	  count--;
	  src += 8;
	}
	acc = (acc >> 32) + (acc & 0xffffffff);
      }
      if (len & 4) {
	const uint32_t word32 = copyWord<uint32_t>(dst, src);
	acc += word32;
	src += 4;
	dst += 4;
      }
    }
    if (len & 2) {
      const uint16_t word16 = copyWord<uint16_t>(dst, src);
      acc += word16;
      src += 2;
      dst += 2;
    }
  }
  // trailing odd byte
  if (len & 1) {
    remainder[0] = *dst = *src;
  }
  acc += ZuCast<uint16_t>(remainder);
  // fold accumulator down to 16-bits
  acc = (acc >> 32) + (acc & 0xffffffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}
#endif

#if defined(__MMX__)
static uint16_t do_csum_mmx(const uint8_t *buf, uint16_t len, uint32_t csum)
{
  Fixed32 acc = csum;
  uint8_t remainder[2]{};
  uint_fast16_t count8;
  bool is_odd;

  // empty buffer
  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  is_odd = (uintptr_t(buf) & 1);
  // align first byte
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *buf++;
    len--;
  }
  // 8-byte unrolls
  count8 = len >> 3;
  const __m64 zero = _mm_setzero_si64();
  __m64 sum = zero;
  while (count8--) {
    auto tmp = loadWord<__m64>(buf);

    __m64 lo = _mm_unpacklo_pi16(tmp, zero); // interleave 2×16-bit
    __m64 hi = _mm_unpackhi_pi16(tmp, zero);

    sum = _mm_add_pi32(sum, lo); // add 2×32-bit
    sum = _mm_add_pi32(sum, hi);
    buf += 8;
  }

  // add all 32-bit components together
  sum = _mm_add_pi32(sum, _mm_srli_si64(sum, 32));
  acc += _mm_cvtsi64_si32(sum);
  len %= 8;
  // final 7 bytes
  while (len >= sizeof(uint16_t)) {
    const uint_fast16_t word16 = loadWord<uint16_t>(buf);
    acc += word16;
    len -= 2;
    buf += 2;
  }
  // trailing odd byte
  if (len > 0) {
    remainder[0] = *buf;
  }
  acc += ZuCast<uint16_t>(remainder);
  // fold accumulator down to 16-bits
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}

static uint16_t do_csumcpy_mmx(const uint8_t *src, uint8_t *dst,
			       uint16_t len, uint32_t csum)
{
  Fixed32 acc = csum;
  uint8_t remainder[2]{};
  uint_fast16_t count8;
  bool is_odd;

  // empty buffer
  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  is_odd = (uintptr_t(src) & 1);
  // align first byte
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *dst++ = *src++;
    len--;
  }
  // 8-byte unrolls, anything larger than 16-byte or less than 8 loses performance
  count8 = len >> 3;
  __m64 sum = _mm_setzero_si64();
  while (count8--) {
    auto tmp = loadWord<__m64>(src);
    __m64 lo = _mm_unpacklo_pi16(tmp, _mm_setzero_si64());
    __m64 hi = _mm_unpackhi_pi16(tmp, _mm_setzero_si64());

    sum = _mm_add_pi32(sum, lo);
    sum = _mm_add_pi32(sum, hi);
    memcpy(dst, &tmp, sizeof(tmp));
    src = &src[8];
    dst = &dst[8];
  }

  // add all 32-bit components together
  sum = _mm_add_pi32(sum, _mm_srli_si64(sum, 32));
  acc += _mm_cvtsi64_si32(sum);
  len %= 8;
  // final 7 bytes
  while (len >= sizeof(uint16_t)) {
    const uint_fast16_t word16 = copyWord<uint16_t>(dst, src);
    acc += word16;
    len -= 2;
    src += 2;
    dst += 2;
  }
  // trailing odd byte
  if (len > 0) {
    remainder[0] = *dst = *src;
  }
  acc += ZuCast<uint16_t>(remainder);
  // fold accumulator down to 16-bits
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}
#endif

#if defined(__SSE2__) || defined(_M_AMD64) || defined(_M_X64)
// The __SSEn__ macros are not defined under MSVC.
static uint16_t do_csum_sse2(const uint8_t *buf, uint16_t len, uint32_t csum)
{
  uint_fast64_t acc = csum; // fixed size for asm
  uint8_t remainder[2]{}; // fixed size for endian swap
  uint_fast16_t count2;
  uint_fast16_t count16;
  bool is_odd;

  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  // align first byte
  is_odd = (uintptr_t(buf) & 1);
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *buf++;
    len--;
  }
  // drain upto 14-bytes to align on 128-bit strides
  count2 = (0x10 - (uintptr_t(buf) & 0xf)) >> 1;
  while (len > 1 && count2--) {
    acc += loadWord<uint16_t>(buf);
    buf += 2;
    len -= 2;
  }
  // 128-bit, 16-byte stride
  count16 = len >> 4;
  const __m128i zero = _mm_setzero_si128();
  __m128i sum = zero;
  while (count16--) {
    __m128i tmp = _mm_load_si128(reinterpret_cast<const __m128i *>(buf)); // load 128-bit blob

    // marginal gain with zero constant over _mm_setzero_si128().
    __m128i lo = _mm_unpacklo_epi16(tmp, zero); // interleave 4×16-bit
    __m128i hi = _mm_unpackhi_epi16(tmp, zero);

    sum = _mm_add_epi32(sum, lo); // add 4×32-bit
    sum = _mm_add_epi32(sum, hi);
    buf += 16;
  }

  // add all 32-bit components together
  sum = _mm_add_epi32(sum, _mm_srli_si128(sum, 8)); // shift right 8 bytes
  sum = _mm_add_epi32(sum, _mm_srli_si128(sum, 4));
  acc += _mm_cvtsi128_si32(sum);
  len %= 16;
  // final 15 bytes
  count2 = len >> 1;
  while (count2--) {
    acc += loadWord<uint16_t>(buf);
    buf += 2;
  }
  // trailing odd byte
  if (len & 1) {
    remainder[0] = *buf;
  }
  acc += ZuCast<uint16_t>(remainder);
  acc = (acc >> 32) + (acc & 0xffffffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}

static uint16_t do_csumcpy_sse2(const uint8_t *src, uint8_t *dst,
				uint16_t len, uint32_t csum)
{
  uint64_t acc; // fixed size for asm
  uint8_t remainder[2]{}; // fixed size for endian swap
  uint_fast16_t count2;
  uint_fast16_t count16;
  bool is_odd;

  acc = csum;

  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  // align first byte
  is_odd = (uintptr_t(src) & 1);
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *dst++ = *src++;
    len--;
  }
  // drain upto 14-bytes to align on 128-bit strides
  count2 = (0x10 - (uintptr_t(src) & 0xf)) >> 1;
  while (len > 1 && count2--) {
    acc += copyWord<uint16_t>(dst, src);
    src = &src[2];
    dst = &dst[2];
    len -= 2;
  }
  // 128-bit, 16-byte stride
  count16 = len >> 4;
  __m128i sum = _mm_setzero_si128();
  while (count16--) {
    __m128i tmp = _mm_load_si128(reinterpret_cast<const __m128i *>(src)); // load 128-bit blob
    __m128i lo = _mm_unpacklo_epi16(tmp, _mm_setzero_si128());
    __m128i hi = _mm_unpackhi_epi16(tmp, _mm_setzero_si128());

    sum = _mm_add_epi32(sum, lo);
    sum = _mm_add_epi32(sum, hi);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst), tmp);
    src = &src[16];
    dst = &dst[16];
  }

  // add all 32-bit components together
  sum = _mm_add_epi32(sum, _mm_srli_si128(sum, 8));
  sum = _mm_add_epi32(sum, _mm_srli_si128(sum, 4));
  acc += _mm_cvtsi128_si32(sum);
  len %= 16;
  // final 15 bytes
  count2 = len >> 1;
  while (count2--) {
    acc += copyWord<uint16_t>(dst, src);
    src = &src[2];
    dst = &dst[2];
  }
  // trailing odd byte
  if (len & 1) {
    remainder[0] = *dst = *src;
  }
  acc += ZuCast<uint16_t>(remainder);
  acc = (acc >> 32) + (acc & 0xffffffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}
#endif

#if defined(__SSE3__) || defined(_M_AMD64) || defined(_M_X64)
// The __SSEn__ macros are not defined under MSVC.
static uint16_t do_csum_sse3(const uint8_t *buf, uint16_t len, uint32_t csum)
{
  uint_fast64_t acc = csum; // fixed size for asm
  uint8_t remainder[2]{}; // fixed size for endian swap
  uint_fast16_t count2;
  uint_fast16_t count16;
  bool is_odd;

  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  // align first byte
  is_odd = (uintptr_t(buf) & 1);
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *buf++;
    len--;
  }
  // 128-bit, 16-byte stride
  count16 = len >> 4;
  const __m128i zero = _mm_setzero_si128();
  __m128i sum = zero;
  while (count16--) {
    __m128i tmp = _mm_lddqu_si128(reinterpret_cast<const __m128i *>(buf)); // load 128-bit blob

    // marginal gain with zero constant over _mm_setzero_si128().
    __m128i lo = _mm_unpacklo_epi16(tmp, zero); // interleave 4×16-bit
    __m128i hi = _mm_unpackhi_epi16(tmp, zero);

    sum = _mm_add_epi32(sum, lo); // add 4×32-bit
    sum = _mm_add_epi32(sum, hi);
    buf += 16;
  }

  // add all 32-bit components together
  sum = _mm_add_epi32(sum, _mm_srli_si128(sum, 8)); // shift right 8 bytes
  sum = _mm_add_epi32(sum, _mm_srli_si128(sum, 4));
  acc += _mm_cvtsi128_si32(sum);
  len %= 16;
  // final 15 bytes
  count2 = len >> 1;
  while (count2--) {
    acc += loadWord<uint16_t>(buf);
    buf += 2;
  }
  // trailing odd byte
  if (len & 1) {
    remainder[0] = *buf;
  }
  acc += ZuCast<uint16_t>(remainder);
  acc = (acc >> 32) + (acc & 0xffffffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}
#endif

#if defined(__SSE4_1__) || defined(_M_AMD64) || defined(_M_X64)
static uint16_t do_csum_sse41(const uint8_t *buf, uint16_t len, uint32_t csum)
{
  uint_fast64_t acc = csum; // fixed size for asm
  uint8_t remainder[2]{}; // fixed size for endian swap
  uint_fast16_t count2;
  uint_fast16_t count16;
  bool is_odd;

  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  // align first byte
  is_odd = (uintptr_t(buf) & 1);
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *buf++;
    len--;
  }
  // 128-bit, 16-byte stride
  count16 = len >> 4;
  const __m128i zero = _mm_setzero_si128();
  __m128i sum = zero;
  while (count16--) {
    __m128i tmp = _mm_lddqu_si128(reinterpret_cast<const __m128i *>(buf)); // load 128-bit blob

    // marginal gain with zero constant over _mm_setzero_si128(), however there is no
    // _mm_cvtepu16_epi32
    // that operates on the high 64-bits of tmp.  Note that adding SSE calls will only make
    // performance
    // worse, i.e. the following is slower:
    //
    // __m128i hi = _mm_cvtepu16_epi32 (_mm_srli_si128 (tmp, 8));
    __m128i lo = _mm_cvtepu16_epi32(tmp); // lower bits only
    __m128i hi = _mm_unpackhi_epi16(tmp, zero);

    sum = _mm_add_epi32(sum, lo);
    sum = _mm_add_epi32(sum, hi);
    buf += 16;
  }

  // add all 32-bit components together
  sum = _mm_add_epi32(sum, _mm_srli_si128(sum, 8));
  sum = _mm_add_epi32(sum, _mm_srli_si128(sum, 4));
  acc += _mm_cvtsi128_si32(sum);
  len %= 16;
  // final 15 bytes
  count2 = len >> 1;
  while (count2--) {
    acc += loadWord<uint16_t>(buf);
    buf += 2;
  }
  // trailing odd byte
  if (len & 1) {
    remainder[0] = *buf;
  }
  acc += ZuCast<uint16_t>(remainder);
  acc = (acc >> 32) + (acc & 0xffffffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}
#endif

#if defined(__AVX2__) || defined(_M_AMD64) || defined(_M_X64)
static uint16_t do_csum_avx2(const uint8_t *buf, uint16_t len, uint32_t csum)
{
  uint_fast64_t acc = csum; // fixed size for asm
  uint8_t remainder[2]{}; // fixed size for endian swap
  uint_fast16_t count2;
  uint_fast16_t count32;
  bool is_odd;

  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  // align first byte
  is_odd = (uintptr_t(buf) & 1);
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *buf++;
    len--;
  }
  // 256-bit, 32-byte stride
  count32 = len >> 5;
  const __m256i zero = _mm256_setzero_si256();
  __m256i sum = zero;
  while (count32--) {
    __m256i tmp = _mm256_lddqu_si256(reinterpret_cast<const __m256i *>(buf)); // load 256-bit blob

    __m256i lo = _mm256_unpacklo_epi16(tmp, zero);
    __m256i hi = _mm256_unpackhi_epi16(tmp, zero);

    sum = _mm256_add_epi32(sum, lo);
    sum = _mm256_add_epi32(sum, hi);
    buf += 32;
  }

  // add all 32-bit components together
  sum = _mm256_add_epi32(sum, _mm256_srli_si256(sum, 8));
  sum = _mm256_add_epi32(sum, _mm256_srli_si256(sum, 4));
#ifndef _MSC_VER
  acc += _mm256_extract_epi32(sum, 0) + _mm256_extract_epi32(sum, 4);
#else
  {
    __m128i __Y1 = _mm256_extractf128_si256(sum, 0 >> 2);
    __m128i __Y2 = _mm256_extractf128_si256(sum, 4 >> 2);
    acc += _mm_extract_epi32(__Y1, 0 % 4) + _mm_extract_epi32(__Y2, 4 % 4);
  }
#endif
  len %= 32;
  // final 31 bytes
  count2 = len >> 1;
  while (count2--) {
    acc += loadWord<uint16_t>(buf);
    buf += 2;
  }
  // trailing odd byte
  if (len & 1) {
    remainder[0] = *buf;
  }
  acc += ZuCast<uint16_t>(remainder);
  acc = (acc >> 32) + (acc & 0xffffffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}

static uint16_t do_csumcpy_avx2(const uint8_t *src, uint8_t *dst,
				uint16_t len, uint32_t csum)
{
  uint64_t acc; // fixed size for asm
  uint8_t remainder[2]{}; // fixed size for endian swap
  uint_fast16_t count2;
  uint_fast16_t count32;
  bool is_odd;

  acc = csum;

  if (ZuUnlikely(len == 0))
    return uint16_t(acc);
  // align first byte
  is_odd = (uintptr_t(src) & 1);
  if (ZuUnlikely(is_odd)) {
    remainder[1] = *dst++ = *src++;
    len--;
  }
  // drain upto 31-bytes to align on 256-bit strides
  count2 = (0x20 - (uintptr_t(src) & 0x1f)) >> 1;
  while (len > 1 && count2--) {
    acc += copyWord<uint16_t>(dst, src);
    src = &src[2];
    dst = &dst[2];
    len -= 2;
  }
  // 256-bit, 32-byte stride
  count32 = len >> 5;
  __m256i sum = _mm256_setzero_si256();
  while (count32--) {
    __m256i tmp = _mm256_load_si256(reinterpret_cast<const __m256i *>(src)); // load 128-bit blob
    __m256i lo = _mm256_unpacklo_epi16(tmp, _mm256_setzero_si256());
    __m256i hi = _mm256_unpackhi_epi16(tmp, _mm256_setzero_si256());

    sum = _mm256_add_epi32(sum, lo);
    sum = _mm256_add_epi32(sum, hi);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst), tmp);
    src = &src[32];
    dst = &dst[32];
  }

  // add all 32-bit components together
  sum = _mm256_add_epi32(sum, _mm256_srli_si256(sum, 8));
  sum = _mm256_add_epi32(sum, _mm256_srli_si256(sum, 4));
#ifndef _MSC_VER
  acc += _mm256_extract_epi32(sum, 0) + _mm256_extract_epi32(sum, 4);
#else
  {
    __m128i __Y1 = _mm256_extractf128_si256(sum, 0 >> 2);
    __m128i __Y2 = _mm256_extractf128_si256(sum, 4 >> 2);
    acc += _mm_extract_epi32(__Y1, 0 % 4) + _mm_extract_epi32(__Y2, 4 % 4);
  }
#endif
  len %= 32;
  // final 15 bytes
  count2 = len >> 1;
  while (count2--) {
    acc += copyWord<uint16_t>(dst, src);
    src = &src[2];
    dst = &dst[2];
  }
  // trailing odd byte
  if (len & 1) {
    remainder[0] = *dst = *src;
  }
  acc += ZuCast<uint16_t>(remainder);
  acc = (acc >> 32) + (acc & 0xffffffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc = (acc >> 16) + (acc & 0xffff);
  acc += (acc >> 16);
  if (ZuUnlikely(is_odd))
    acc = ((acc & 0xff) << 8) | ((acc & 0xff00) >> 8);
  return uint16_t(acc);
}
#endif

// TBD: AVX-512 for Skylake and newer architectures.
//
// 	_mm512_setzero_si512()
// 	_mm512_load_si512()		- 64-byte alignment
// 	_mm512_unpacklo_epi16()
// 	_mm512_unpackhi_epi16()
// 	_mm512_add_epi32()
// 	_mm512_srli_si512()
// 	_mm512_extract_epi32()

static uint16_t do_csum_memcpy(const uint8_t *src, uint8_t *dst,
			       uint16_t len, uint32_t csum)
{
  memcpy(dst, src, len);
  return csumPartial({dst, len}, csum);
}

static void selectChecksum()
{
#if defined(__AVX2__) || defined(_M_AMD64) || defined(_M_X64)
  if (__builtin_cpu_supports("avx2")) {
    ZiLOG(Debug, "Zmq.PGM", "Using AVX2 instructions for checksum.");
    do_csum = do_csum_avx2;
    do_csumcpy = do_csumcpy_avx2;
    return;
  }
#endif
#if defined(__SSE4_1__) || defined(_M_AMD64) || defined(_M_X64)
  if (__builtin_cpu_supports("sse4.1")) {
    ZiLOG(Debug, "Zmq.PGM", "Using SSE4.1 instructions for checksum.");
    do_csum = do_csum_sse41;
    do_csumcpy = do_csumcpy_sse2;
    return;
  }
#endif
#if defined(__SSE3__) || defined(_M_AMD64) || defined(_M_X64)
  if (__builtin_cpu_supports("sse3")) {
    ZiLOG(Debug, "Zmq.PGM", "Using SSE3 instructions for checksum.");
    do_csum = do_csum_sse3;
    do_csumcpy = do_csumcpy_sse2;
    return;
  }
#endif
#if defined(__SSE2__) || defined(_M_AMD64) || defined(_M_X64)
  if (__builtin_cpu_supports("sse2")) {
    ZiLOG(Debug, "Zmq.PGM", "Using SSE2 instructions for checksum.");
    do_csum = do_csum_sse2;
    do_csumcpy = do_csumcpy_sse2;
    return;
  }
#endif
#if defined(__MMX__)
  if (__builtin_cpu_supports("mmx")) {
    ZiLOG(Debug, "Zmq.PGM", "Using MMX instructions for checksum.");
    do_csum = do_csum_mmx;
    do_csumcpy = do_csumcpy_mmx;
    return;
  }
#endif

  // defaults to 16-bit checksum and memcpy for SPARC.
  do_csum = do_csum_16bit;

#if defined(__sparc__) || defined(__sparc) || defined(__sparcv9)
  // SPARC will not handle destination & source addresses with different alignment
  do_csumcpy = do_csum_memcpy;
#else
  do_csumcpy = do_csumcpy_16bit;
#endif
}

void checksumInit()
{
  [[maybe_unused]] static const bool initialized = [] {
    selectChecksum();
    return true;
  }();
}

uint32_t csumPartial(ZuBSpan data, uint32_t sum)
{
  ZmAssert(data.length() <= UINT16_MAX);
  sum = (sum >> 16) + (sum & 0xffff);
  sum += do_csum(data.data(), data.length(), 0);
  return (sum >> 16) + (sum & 0xffff);
}

uint32_t csumPartialCopy(ZuBSpan src, ZuSpan<uint8_t> dst)
{
  ZmAssert(src.length() <= dst.length() && src.length() <= UINT16_MAX);
  return do_csumcpy(src.data(), dst.data(), src.length(), 0);
}

// Fold 32 bit checksum accumulator into 16 bit final value.

uint16_t csumFold(uint32_t csum)
{
  csum = (csum >> 16) + (csum & 0xffff);
  csum += (csum >> 16);

  // handle special case of no checksum
  return uint16_t(csum == 0xffff ? csum : ~csum);
}

// Add together two unfolded checksum accumulators

uint32_t csumBlockAdd(uint32_t csum, uint32_t csum2, const uint16_t offset)
{
  if (offset & 1) // byte magic on odd offset
    csum2 = ((csum2 & 0xff00ff) << 8) + ((csum2 >> 8) & 0xff00ff);

  csum += csum2;
  return csum + (csum < csum2);
}

} // namespace Zmq::PGMImpl
