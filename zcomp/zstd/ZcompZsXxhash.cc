/*
 * xxHash - Extremely Fast Hash algorithm
 * Copyright (c) Yann Collet - Meta Platforms, Inc
 *
 * This source code is licensed under both the BSD-style license (found in the
 * LICENSE file in the root directory of this source tree) and the GPLv2 (found
 * in the COPYING file in the root directory of this source tree).
 * You may select, at your option, one of the above-listed licenses.
 */

/*
 * xxhash.c instantiates functions defined in xxhash.h
 */

/*
 * xxHash - Extremely Fast Hash algorithm
 * Header File
 * Copyright (c) Yann Collet - Meta Platforms, Inc
 *
 * This source code is licensed under both the BSD-style license (found in the
 * LICENSE file in the root directory of this source tree) and the GPLv2 (found
 * in the COPYING file in the root directory of this source tree).
 * You may select, at your option, one of the above-listed licenses.
 */

#include "ZcompZsXxhash.hh"

static constexpr U64 Prime1 = 0x9e3779b185ebca87ULL;
static constexpr U64 Prime2 = 0xc2b2ae3d27d4eb4fULL;
static constexpr U64 Prime3 = 0x165667b19e3779f9ULL;
static constexpr U64 Prime4 = 0x85ebca77c2b2ae63ULL;
static constexpr U64 Prime5 = 0x27d4eb2f165667c5ULL;

static U64 rotl(U64 n, unsigned bits) { return (n << bits) | (n >> (64 - bits)); }

static U64 hashRound(U64 acc, U64 input) { return rotl(acc + input * Prime2, 31) * Prime1; }

static U64 mergeRound(U64 acc, U64 val) { return (acc ^ hashRound(0, val)) * Prime1 + Prime4; }

static U64 finalize(U64 hash, const BYTE *ptr, size_t len)
{
  for (; len >= 8; len -= 8, ptr += 8) {
    hash ^= hashRound(0, MEM_readLE64(ptr));
    hash = rotl(hash, 27) * Prime1 + Prime4;
  }
  if (len >= 4) {
    hash ^= U64(MEM_readLE32(ptr)) * Prime1;
    hash = rotl(hash, 23) * Prime2 + Prime3;
    ptr += 4;
    len -= 4;
  }
  while (len--) {
    hash ^= *ptr++ * Prime5;
    hash = rotl(hash, 11) * Prime1;
  }
  hash ^= hash >> 33;
  hash *= Prime2;
  hash ^= hash >> 29;
  hash *= Prime3;
  return hash ^ (hash >> 32);
}

void XXH64_reset(XXH64_state_t *state, U64 seed)
{
  state->total_len = 0;
  state->memsize = 0;
  state->v[0] = seed + Prime1 + Prime2;
  state->v[1] = seed + Prime2;
  state->v[2] = seed;
  state->v[3] = seed - Prime1;
}

static void stripe(XXH64_state_t *state, const BYTE *p)
{
  state->v[0] = hashRound(state->v[0], MEM_readLE64(p));
  state->v[1] = hashRound(state->v[1], MEM_readLE64(p + 8));
  state->v[2] = hashRound(state->v[2], MEM_readLE64(p + 16));
  state->v[3] = hashRound(state->v[3], MEM_readLE64(p + 24));
}

void XXH64_update(XXH64_state_t *state, const void *input, size_t len)
{
  if (!len) return;
  auto p = static_cast<const BYTE *>(input);
  auto scratch = reinterpret_cast<BYTE *>(state->mem64);
  state->total_len += len;

  size_t fill = 32 - state->memsize;
  if (len < fill) {
    ZSTD_memcpy(scratch + state->memsize, p, len);
    state->memsize += unsigned(len);
    return;
  }

  if (state->memsize) {
    ZSTD_memcpy(scratch + state->memsize, p, fill);
    stripe(state, scratch);
    p += fill;
    len -= fill;
  }

  for (; len >= 32; len -= 32, p += 32) stripe(state, p);
  if (len) ZSTD_memcpy(scratch, p, len);
  state->memsize = unsigned(len);
}

U64 XXH64_digest(const XXH64_state_t *state)
{
  auto hash = state->v[2] + Prime5;
  if (state->total_len >= 32) {
    hash = rotl(state->v[0], 1) + rotl(state->v[1], 7) + rotl(state->v[2], 12) +
      rotl(state->v[3], 18);
    for (auto lane : state->v) hash = mergeRound(hash, lane);
  }
  return finalize(
    hash + state->total_len, reinterpret_cast<const BYTE *>(state->mem64), state->memsize);
}
