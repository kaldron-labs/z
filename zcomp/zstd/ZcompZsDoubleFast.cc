/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 * All rights reserved.
 *
 * This source code is licensed under both the BSD-style license (found in the
 * LICENSE file in the root directory of this source tree) and the GPLv2 (found
 * in the COPYING file in the root directory of this source tree).
 * You may select, at your option, one of the above-listed licenses.
 */

#include "ZcompZsInternal.hh"
#include "ZcompZsDoubleFast.hh"

#ifndef ZSTD_EXCLUDE_DFAST_BLOCK_COMPRESSOR

FORCE_INLINE_TEMPLATE
ZSTD_ALLOW_POINTER_OVF_ATTR
size_t ZSTD_compBlock_DfastNoDict(
  ZSTD_MatchState_t *ms, SeqStore_t *seqStore, U32 rep[ZSTD_REP_NUM], void const *src,
  size_t srcSize, U32 const mls /* template */)
{
  ZSTD_compressionParameters const *cParams = &ms->cParams;
  U32 *const			    hashLong = ms->hashTable;
  const U32			    hBitsL = cParams->hashLog;
  U32 *const			    hashSmall = ms->chainTable;
  const U32			    hBitsS = cParams->chainLog;
  const BYTE *const		    base = ms->window.base;
  const BYTE *const		    istart = (const BYTE *)src;
  const BYTE			   *anchor = istart;
  const U32			    endIndex = (U32)((size_t)(istart - base) + srcSize);
  /* presumes that, if there is a dictionary, it must be using Attach mode */
  const U32 prefixLowestIndex = ZSTD_getLowestPrefixIndex(ms, endIndex, cParams->windowLog);
  const BYTE *const prefixLowest = base + prefixLowestIndex;
  const BYTE *const iend = istart + srcSize;
  const BYTE *const ilimit = iend - HASH_READ_SIZE;
  U32		    offset_1 = rep[0], offset_2 = rep[1];
  U32		    offsetSaved1 = 0, offsetSaved2 = 0;

  size_t mLength;
  U32	 offset;
  U32	 curr;

  /* how many positions to search before increasing step size */
  const size_t kStepIncr = 1 << kSearchStrength;
  /* the position at which to increment the step size if no match is found */
  const BYTE *nextStep;
  size_t      step; /* the current step size */

  size_t hl0; /* the long hash at ip */
  size_t hl1; /* the long hash at ip1 */

  U32 idxl0; /* the long match index for ip */
  U32 idxl1; /* the long match index for ip1 */

  const BYTE *matchl0;	    /* the long match for ip */
  const BYTE *matchs0;	    /* the short match for ip */
  const BYTE *matchl1;	    /* the long match for ip1 */
  const BYTE *matchs0_safe; /* matchs0 or safe address */

  const BYTE *ip = istart; /* the current position */
  const BYTE *ip1;	   /* the next position */
  /* Array of ~random data, should have low probability of matching data
   * we load from here instead of from tables, if matchl0/matchl1 are
   * invalid indices. Used to avoid unpredictable branches. */
  const BYTE dummy[] = {0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0, 0xe2, 0xb4};

  DEBUGLOG(5, "ZSTD_compBlock_DfastNoDict");

  /* init */
  ip += ((ip - prefixLowest) == 0);
  {
    U32 const current = (U32)(ip - base);
    U32 const windowLow = ZSTD_getLowestPrefixIndex(ms, current, cParams->windowLog);
    U32 const maxRep = current - windowLow;
    if (offset_2 > maxRep) offsetSaved2 = offset_2, offset_2 = 0;
    if (offset_1 > maxRep) offsetSaved1 = offset_1, offset_1 = 0;
  }

  /* Outer Loop: one iteration per match found and stored */
  while (1) {
    step = 1;
    nextStep = ip + kStepIncr;
    ip1 = ip + step;

    if (ip1 > ilimit) { goto _cleanup; }

    hl0 = ZSTD_hashPtr(ip, hBitsL, 8);
    idxl0 = hashLong[hl0];
    matchl0 = base + idxl0;

    /* Inner Loop: one iteration per search / position */
    do {
      const size_t hs0 = ZSTD_hashPtr(ip, hBitsS, mls);
      const U32	   idxs0 = hashSmall[hs0];
      curr = (U32)(ip - base);
      matchs0 = base + idxs0;

      hashLong[hl0] = hashSmall[hs0] = curr; /* update hash tables */

      /* check noDict repcode */
      if ((offset_1 > 0) & (MEM_read32(ip + 1 - offset_1) == MEM_read32(ip + 1))) {
	mLength = ZSTD_count(ip + 1 + 4, ip + 1 + 4 - offset_1, iend) + 4;
	ip++;
	ZSTD_storeSeq(
	  seqStore, (size_t)(ip - anchor), anchor, iend, REPCODE1_TO_OFFBASE, mLength);
	goto _match_stored;
      }

      hl1 = ZSTD_hashPtr(ip1, hBitsL, 8);

      /* idxl0 > prefixLowestIndex is a (somewhat) unpredictable branch.
       * However expression below complies into conditional move. Since
       * match is unlikely and we only *branch* on idxl0 > prefixLowestIndex
       * if there is a match, all branches become predictable. */
      {
	const BYTE *const matchl0_safe =
	  ZSTD_selectAddr(idxl0, prefixLowestIndex, matchl0, &dummy[0]);

	/* check prefix long match */
	if (MEM_read64(matchl0_safe) == MEM_read64(ip) && matchl0_safe == matchl0) {
	  mLength = ZSTD_count(ip + 8, matchl0 + 8, iend) + 8;
	  offset = (U32)(ip - matchl0);
	  while (((ip > anchor) & (matchl0 > prefixLowest)) && (ip[-1] == matchl0[-1])) {
	    ip--;
	    matchl0--;
	    mLength++;
	  } /* catch up */
	  goto _match_found;
	}
      }

      idxl1 = hashLong[hl1];
      matchl1 = base + idxl1;

      /* Same optimization as matchl0 above */
      matchs0_safe = ZSTD_selectAddr(idxs0, prefixLowestIndex, matchs0, &dummy[0]);

      /* check prefix short match */
      if (MEM_read32(matchs0_safe) == MEM_read32(ip) && matchs0_safe == matchs0) {
	goto _search_next_long;
      }

      if (ip1 >= nextStep) {
	PREFETCH_L1(ip1 + 64);
	PREFETCH_L1(ip1 + 128);
	step++;
	nextStep += kStepIncr;
      }
      ip = ip1;
      ip1 += step;

      hl0 = hl1;
      idxl0 = idxl1;
      matchl0 = matchl1;
#if defined(__aarch64__)
      PREFETCH_L1(ip + 256);
#endif
    } while (ip1 <= ilimit);

_cleanup:
    /* If offset_1 started invalid (offsetSaved1 != 0) and became valid (offset_1 != 0),
     * rotate saved offsets. See comment in ZSTD_compressBlock_fast_noDict for more context. */
    offsetSaved2 = ((offsetSaved1 != 0) && (offset_1 != 0)) ? offsetSaved1 : offsetSaved2;

    /* save reps for next block */
    rep[0] = offset_1 ? offset_1 : offsetSaved1;
    rep[1] = offset_2 ? offset_2 : offsetSaved2;

    /* Return the last literals size */
    return (size_t)(iend - anchor);

_search_next_long:

    /* short match found: let's check for a longer one */
    mLength = ZSTD_count(ip + 4, matchs0 + 4, iend) + 4;
    offset = (U32)(ip - matchs0);

    /* check long match at +1 position */
    if ((idxl1 > prefixLowestIndex) && (MEM_read64(matchl1) == MEM_read64(ip1))) {
      size_t const l1len = ZSTD_count(ip1 + 8, matchl1 + 8, iend) + 8;
      if (l1len > mLength) {
	/* use the long match instead */
	ip = ip1;
	mLength = l1len;
	offset = (U32)(ip - matchl1);
	matchs0 = matchl1;
      }
    }

    while (((ip > anchor) & (matchs0 > prefixLowest)) && (ip[-1] == matchs0[-1])) {
      ip--;
      matchs0--;
      mLength++;
    } /* complete backward */

    /* fall-through */

_match_found: /* requires ip, offset, mLength */
    offset_2 = offset_1;
    offset_1 = offset;

    if (step < 4) {
      /* It is unsafe to write this value back to the hashtable when ip1 is
       * greater than or equal to the new ip we will have after we're done
       * processing this match. Rather than perform that test directly
       * (ip1 >= ip + mLength), which costs speed in practice, we do a simpler
       * more predictable test. The minmatch even if we take a short match is
       * 4 bytes, so as long as step, the distance between ip and ip1
       * (initially) is less than 4, we know ip1 < new ip. */
      hashLong[hl1] = (U32)(ip1 - base);
    }

    ZSTD_storeSeq(
      seqStore, (size_t)(ip - anchor), anchor, iend, OFFSET_TO_OFFBASE(offset), mLength);

_match_stored:
    /* match found */
    ip += mLength;
    anchor = ip;

    if (ip <= ilimit) {
      /* Complementary insertion */
      /* done after iLimit test, as candidates could be > iend-8 */
      {
	U32 const indexToInsert = curr + 2;
	hashLong[ZSTD_hashPtr(base + indexToInsert, hBitsL, 8)] = indexToInsert;
	hashLong[ZSTD_hashPtr(ip - 2, hBitsL, 8)] = (U32)(ip - 2 - base);
	hashSmall[ZSTD_hashPtr(base + indexToInsert, hBitsS, mls)] = indexToInsert;
	hashSmall[ZSTD_hashPtr(ip - 1, hBitsS, mls)] = (U32)(ip - 1 - base);
      }

      /* check immediate repcode */
      while (
	(ip <= ilimit) && ((offset_2 > 0) & (MEM_read32(ip) == MEM_read32(ip - offset_2)))) {
	/* store sequence */
	size_t const rLength = ZSTD_count(ip + 4, ip + 4 - offset_2, iend) + 4;
	U32 const    tmpOff = offset_2;
	offset_2 = offset_1;
	offset_1 = tmpOff; /* swap offset_2 <=> offset_1 */
	hashSmall[ZSTD_hashPtr(ip, hBitsS, mls)] = (U32)(ip - base);
	hashLong[ZSTD_hashPtr(ip, hBitsL, 8)] = (U32)(ip - base);
	ZSTD_storeSeq(seqStore, 0, anchor, iend, REPCODE1_TO_OFFBASE, rLength);
	ip += rLength;
	anchor = ip;
	continue; /* faster when present ... (?) */
      }
    }
  }
}

#define ZSTD_GEN_DFAST_FN(mls) \
  static size_t compBlockNoDict##mls( \
    ZSTD_MatchState_t *ms, SeqStore_t *seqStore, U32 rep[ZSTD_REP_NUM], const void *src, \
    size_t srcSize) \
  { return ZSTD_compBlock_DfastNoDict(ms, seqStore, rep, src, srcSize, mls); }

ZSTD_GEN_DFAST_FN(4)
ZSTD_GEN_DFAST_FN(5)
ZSTD_GEN_DFAST_FN(6)
ZSTD_GEN_DFAST_FN(7)

size_t ZSTD_compBlock_Dfast(
  ZSTD_MatchState_t *ms, SeqStore_t *seqStore, U32 rep[ZSTD_REP_NUM], void const *src,
  size_t srcSize)
{
  const U32 mls = ms->cParams.minMatch;
  switch (mls) {
  default: /* includes case 3 */
  case 4:
    return compBlockNoDict4(ms, seqStore, rep, src, srcSize);
  case 5:
    return compBlockNoDict5(ms, seqStore, rep, src, srcSize);
  case 6:
    return compBlockNoDict6(ms, seqStore, rep, src, srcSize);
  case 7:
    return compBlockNoDict7(ms, seqStore, rep, src, srcSize);
  }
}

#endif /* ZSTD_EXCLUDE_DFAST_BLOCK_COMPRESSOR */
