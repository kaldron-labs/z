/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 * All rights reserved.
 *
 * This source code is licensed under both the BSD-style license (found in the
 * LICENSE file in the root directory of this source tree) and the GPLv2 (found
 * in the COPYING file in the root directory of this source tree).
 * You may select, at your option, one of the above-listed licenses.
 */

#ifndef ZcompZsDoubleFast_HH
#define ZcompZsDoubleFast_HH

#include "ZcompZsMem.hh"	      /* U32 */
#include "ZcompZsInternal.hh" /* ZSTD_CCtx, size_t */

#ifndef ZSTD_EXCLUDE_DFAST_BLOCK_COMPRESSOR

void ZSTD_fillDoubleHashTable(
  ZSTD_MatchState_t *ms, void const *end, ZSTD_dictTableLoadMethod_e dtlm,
  ZSTD_tableFillPurpose_e tfp);

size_t ZSTD_compBlock_Dfast(
  ZSTD_MatchState_t *ms, SeqStore_t *seqStore, U32 rep[ZSTD_REP_NUM], void const *src,
  size_t srcSize);
size_t ZSTD_compBlock_DfastDictMS(
  ZSTD_MatchState_t *ms, SeqStore_t *seqStore, U32 rep[ZSTD_REP_NUM], void const *src,
  size_t srcSize);
size_t ZSTD_compBlock_DfastExtDict(
  ZSTD_MatchState_t *ms, SeqStore_t *seqStore, U32 rep[ZSTD_REP_NUM], void const *src,
  size_t srcSize);

#define ZSTD_COMPBLOCK_DFAST ZSTD_compBlock_Dfast
#define ZSTD_COMPBLOCK_DFAST_DICT_MS ZSTD_compBlock_DfastDictMS
#define COMPBLOCK_DFAST_EXT_DICT ZSTD_compBlock_DfastExtDict
#else
#define ZSTD_COMPBLOCK_DFAST NULL
#define ZSTD_COMPBLOCK_DFAST_DICT_MS NULL
#define COMPBLOCK_DFAST_EXT_DICT NULL
#endif /* ZSTD_EXCLUDE_DFAST_BLOCK_COMPRESSOR */

#endif /* ZcompZsDoubleFast_HH */
