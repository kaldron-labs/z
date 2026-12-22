/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * portable fail fast memory allocation.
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

#ifndef ZmqPGMMem_HH
#define ZmqPGMMem_HH

#ifdef HAVE_ALLOCA_H
#	include <alloca.h>
#elif defined(_WIN32)
#	include <malloc.h>
#else
#	include <stdlib.h>
#endif
#include <string.h>

#include <pgm/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

extern bool memGcFriendly;

void* memAlloc (const size_t) __attribute__((malloc)) __attribute__((alloc_size(1)));
void* mallocN (const size_t, const size_t) __attribute__((malloc)) __attribute__((alloc_size(1,
  2)));
void* memAllocZero (const size_t) __attribute__((malloc)) __attribute__((alloc_size(1)));
void* malloc0N (const size_t, const size_t) __attribute__((malloc)) __attribute__((alloc_size(1,
  2)));
void* memdup (const void*, const size_t) __attribute__((malloc));
void* memResize (void*, const size_t) ;
void memFree (void*);

/* Convenience memory allocators that wont work well above 32-bit sizes
 */
#define ZmqPGM_NEW(struct_type, n_structs) \
	((struct_type*)mallocN ((size_t)sizeof(struct_type), (size_t)(n_structs)))
#define ZmqPGM_NEW0(struct_type, n_structs) \
	((struct_type*)malloc0N ((size_t)sizeof(struct_type), (size_t)(n_structs)))


inline char* dupString(const char* text)
{
	if (!text) return nullptr;
	const size_t bytes = strlen(text) + 1;
	return static_cast<char*>(memcpy(memAlloc(bytes), text, bytes));
}

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMMem_HH */
