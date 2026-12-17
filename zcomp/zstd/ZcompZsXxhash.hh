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

#ifndef ZcompZsXxhash_HH
#define ZcompZsXxhash_HH

#include "ZcompZsMem.hh"

struct XXH64_state_t {
  U64		total_len;
  U64		v[4];
  U64		mem64[4];
  unsigned	memsize;
};

void XXH64_reset(XXH64_state_t *, U64 seed);
void XXH64_update(XXH64_state_t *, const void *, size_t);
U64 XXH64_digest(const XXH64_state_t *);

#endif /* ZcompZsXxhash_HH */
