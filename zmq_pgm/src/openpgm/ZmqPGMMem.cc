/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Portable fail fast memory allocation.
 *
 * Run with PGM_DEBUG=gc-friendly to appease most memory profilers.
 *
 * Copyright (c) 2010-2011 Miru Limited.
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
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <zof/ZuICmp.hh>

#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMMem_.hh>

namespace Zmq::PGMImpl {

//#define MEM_DEBUG


/* globals */

bool memGcFriendly  = false;


/* locals */

struct DebugKey {
	const char	*key;
	unsigned	value;
};
struct DebugKey;

static ZmAtomic<uint32_t> mem_ref_count = 0;


static
bool
debug_key_matches (
	const char* __restrict__ key,
	const char* __restrict__ token,
	unsigned	     length
	)
{
	for (; length; length--, key++, token++)
	{
		const char k = (*key   == '_') ? '-' : tolower (*key  );
		const char t = (*token == '_') ? '-' : tolower (*token);
		if (k != t)
			return false;
	}
	return *key == '\0';
}

static
unsigned
parseDebugString (
	const char*	       __restrict__	string,
	const DebugKey* __restrict__	keys,
	const unsigned			nkeys
	)
{
	unsigned result = 0;

	if (NULL == string)
		return result;

	if (ZuICmp<ZuCSpan>::equals(ZuCSpan{string, strlen(string)}, "all"))
	{
		for (unsigned i = 0; i < nkeys; i++)
			result |= keys[i].value;
	}
	else if (ZuICmp<ZuCSpan>::equals(ZuCSpan{string, strlen(string)}, "help"))
	{
		fprintf (stderr, "Supported debug values:");
		for (unsigned i = 0; i < nkeys; i++)
			fprintf (stderr, " %s", keys[i].key);
		fprintf (stderr, "\n");
	}
	else
	{
		while (*string) {
			const char* q = strpbrk (string, ":;, \t");
			if (!q)
				q = string + strlen (string);
			for (unsigned i = 0; i < nkeys; i++)
				if (debug_key_matches (keys[i].key, string,
				  (unsigned)(q - string)))
					result |= keys[i].value;
			string = q;
			if (*string)
				string++;
		}
	}
	return result;
}

void
memInit (void)
{
	static const DebugKey keys[] = {
		{ "gc-friendly", 1 },
	};
	char* env;
	size_t envlen;
	unsigned flags = 0;

	if (mem_ref_count.xchAdd(1) > 0)
		return;

	const errno_t err = dupenvS (&env, &envlen, "PGM_DEBUG");
	if (0 == err && envlen > 0) {
		flags = parseDebugString (env, keys, std::size (keys));
		memFree (env);
	}

	if (flags & 1)
		memGcFriendly = true;
}

void
memShutdown (void)
{
	if (!(uint32_t(mem_ref_count) > 0)) return;

	if (mem_ref_count.xchSub(1) != 1)
		return;

	/* nop */
}

/* malloc wrappers to hard fail */
void*
memAlloc (
	const size_t	n_bytes
	)
{
	if (ZuLikely (n_bytes))
	{
		void* mem = malloc (n_bytes);
		if (mem)
			return mem;

#ifdef __GNUC__
		ZmqPGM_FATAL ("file %s: line %d (%s): failed to allocate %zu bytes",
			__FILE__, __LINE__, __func__,
			n_bytes);
#else
		ZmqPGM_FATAL ("file %s: line %d: failed to allocate %zu bytes",
			__FILE__, __LINE__,
			n_bytes);
#endif
		abort ();
	}
	return NULL;
}

void*
mallocN (
	const size_t	n_blocks,
	const size_t	block_bytes
	)
{
	size_t bytes;
	if (ZuUnlikely(ZuIntrin::mul(n_blocks, block_bytes, &bytes))) {
#ifdef __GNUC__
		ZmqPGM_FATAL ("file %s: line %d (%s): overflow allocating %zu*%zu bytes",
			__FILE__, __LINE__, __func__,
			n_blocks, block_bytes);
#else
		ZmqPGM_FATAL ("file %s: line %d: overflow allocating %zu*%zu bytes",
			__FILE__, __LINE__,
			n_blocks, block_bytes);
#endif
		abort();
	}
	return memAlloc(bytes);
}

void*
memAllocZero (
	const size_t	n_bytes
	)
{
	if (ZuLikely (n_bytes))
	{
		void* mem = calloc (1, n_bytes);
		if (mem)
			return mem;

#ifdef __GNUC__
		ZmqPGM_FATAL ("file %s: line %d (%s): failed to allocate %zu bytes",
			__FILE__, __LINE__, __func__,
			n_bytes);
#else
		ZmqPGM_FATAL ("file %s: line %d: failed to allocate %zu bytes",
			__FILE__, __LINE__,
			n_bytes);
#endif
		abort ();
	}
	return NULL;
}

void*
malloc0N (
	const size_t	n_blocks,
	const size_t	block_bytes
	)
{
	if (ZuLikely (n_blocks && block_bytes))
	{
		void* mem = calloc (n_blocks, block_bytes);
		if (mem)
			return mem;

#ifdef __GNUC__
		ZmqPGM_FATAL ("file %s: line %d (%s): failed to allocate %zu*%zu bytes",
			__FILE__, __LINE__, __func__,
			n_blocks, block_bytes);
#else
		ZmqPGM_FATAL ("file %s: line %d: failed to allocate %zu*%zu bytes",
			__FILE__, __LINE__,
			n_blocks, block_bytes);
#endif
		abort ();
	}
	return NULL;
}

void*
memdup (
	const void*	mem,
	const size_t	n_bytes
	)
{
	void* new_mem;

	if (ZuLikely (NULL != mem))
	{
		new_mem = memAlloc (n_bytes);
		memcpy (new_mem, mem, n_bytes);
	}
	else
		new_mem = NULL;

	return new_mem;
}

void*
memResize (
	void*		mem,
	const size_t	n_bytes
	)
{
	return realloc (mem, n_bytes);
}

void
memFree (
	void*		mem
	)
{
	if (ZuLikely (NULL != mem))
		free (mem);
}

/* eof */

} // namespace Zmq::PGMImpl
