/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 * All rights reserved.
 *
 * This source code is licensed under both the BSD-style license (found in the
 * LICENSE file in the root directory of this source tree) and the GPLv2 (found
 * in the COPYING file in the root directory of this source tree).
 * You may select, at your option, one of the above-listed licenses.
 */

/*-*************************************
 *  Dependencies
 ***************************************/
#include "ZcompZsDeps.hh" /* INT_MAX, ZSTD_memset, ZSTD_memcpy */
#include "ZcompZsMem.hh"
#include "ZcompZsErrorPrivate.hh"
#include "ZcompZsHist.hh" /* HIST_countFast_wksp */
#include "ZcompZsFse.hh"
#include "ZcompZsHuf.hh"
#include "ZcompZsInternal.hh"
#include "ZcompZsCompressSequences.hh"
#include "ZcompZsCompressLiterals.hh"
#include "ZcompZsDoubleFast.hh"
#include "ZcompZsCompressSuperblock.hh"
#include "ZcompZsBits.hh" /* ZSTD_highbit32, ZSTD_rotateRight_U64 */

/* ***************************************************************
 *  Tuning parameters
 *****************************************************************/
/*!
 * COMPRESS_HEAPMODE :
 * Select how default decompression function ZSTD_compress() allocates its context,
 * on stack (0, default), or into heap (1).
 * Note that functions with explicit context such as ZSTD_compressCCtx() are unaffected.
 */
#ifndef ZSTD_COMPRESS_HEAPMODE
#define ZSTD_COMPRESS_HEAPMODE 0
#endif

/*!
 * ZSTD_HASHLOG3_MAX :
 * Maximum size of the hash table dedicated to find 3-bytes matches,
 * in log format, aka 17 => 1 << 17 == 128Ki positions.
 * This structure is only used in zstd_opt.
 * Since allocation is centralized for all strategies, it has to be known here.
 * The actual (selected) size of the hash table is then stored in ZSTD_MatchState_t.hashLog3,
 * so that zstd_opt.c doesn't need to know about this constant.
 */
#ifndef ZSTD_HASHLOG3_MAX
#define ZSTD_HASHLOG3_MAX 17
#endif

/*-*************************************
 *  Helper functions
 ***************************************/
/* ZSTD_compressLen()
 * Note that the result from this function is only valid for
 * the one-pass compression functions.
 * When employing the streaming mode,
 * if flushes are frequently altering the size of blocks,
 * the overhead from block headers can make the compressed data larger
 * than the return value of ZSTD_compressLen().
 */
size_t ZSTD_compressLen(size_t srcSize)
{
  size_t const r = ZSTD_COMPRESSLEN(srcSize);
  if (r == 0) return ERROR(srcSize_wrong);
  return r;
}

/*-*************************************
 *  Context memory management
 ***************************************/
struct ZSTD_CDict_s {
  const void			*dictContent;
  size_t			dictContentSize;
  // The dictContentType the CDict was created with
  ZSTD_dictContentType_e	dictContentType;
  // entropy workspace of HUF_WORKSPACE_SIZE bytes
  U32				*entropyWorkspace;
  ZSTD_cwksp			workspace;
  ZSTD_MatchState_t		matchState;
  ZSTD_compressedBlockState_t	cBlockState;
  ZSTD_customMem		customMem;
  U32				dictID;
  // 0 indicates that advanced API was used to select CDict params
  int				compressionLevel;
  // Retain the matchfinder selected when the dictionary was loaded.
  ZSTD_ParamSwitch_e		useRowMatchFinder;
};

ZSTD_CCtx *ZSTD_initStaticCCtx(void *workspace, size_t workspaceSize)
{
  ZSTD_cwksp ws;
  ZSTD_CCtx *cctx;
  if (workspaceSize <= sizeof(ZSTD_CCtx)) return NULL; /* minimum size */
  if ((size_t)workspace & 7) return NULL;	       /* must be 8-aligned */
  ZSTD_cwksp_init(&ws, workspace, workspaceSize, ZSTD_cwksp_static_alloc);

  cctx = (ZSTD_CCtx *)ZSTD_cwksp_reserve_object(&ws, sizeof(ZSTD_CCtx));
  if (cctx == NULL) return NULL;

  ZSTD_memset(cctx, 0, sizeof(ZSTD_CCtx));
  ZSTD_cwksp_move(&cctx->workspace, &ws);
  cctx->staticSize = workspaceSize;

  /* statically sized space. tmpWorkspace never moves (but prev/next block swap places) */
  if (!ZSTD_cwksp_check_available(
	&cctx->workspace, TMP_WORKSPACE_SIZE + 2 * sizeof(ZSTD_compressedBlockState_t)))
    return NULL;
  cctx->blockState.prevCBlock = (ZSTD_compressedBlockState_t *)ZSTD_cwksp_reserve_object(
    &cctx->workspace, sizeof(ZSTD_compressedBlockState_t));
  cctx->blockState.nextCBlock = (ZSTD_compressedBlockState_t *)ZSTD_cwksp_reserve_object(
    &cctx->workspace, sizeof(ZSTD_compressedBlockState_t));
  cctx->tmpWorkspace = ZSTD_cwksp_reserve_object(&cctx->workspace, TMP_WORKSPACE_SIZE);
  cctx->tmpWkspSize = TMP_WORKSPACE_SIZE;
  cctx->bmi2 = ZSTD_cpuSupportsBmi2();
  return cctx;
}

/* private API call, for dictBuilder only */
const SeqStore_t *ZSTD_getSeqStore(const ZSTD_CCtx *ctx) { return &(ctx->seqStore); }

/* Returns true if the strategy supports using a row based matchfinder */
static int ZSTD_rowMatchFinderSupported(const ZSTD_strategy strategy)
{ return (strategy >= ZSTD_greedy && strategy <= ZSTD_lazy2); }

/* Returns true if the strategy and useRowMatchFinder mode indicate that we will use the row
 * based matchfinder for this compression.
 */
static int ZSTD_rowMatchFinderUsed(const ZSTD_strategy strategy, const ZSTD_ParamSwitch_e mode)
{
  assert(mode != ZSTD_ps_auto);
  return ZSTD_rowMatchFinderSupported(strategy) && (mode == ZSTD_ps_enable);
}

/* Returns row matchfinder usage given an initial mode and cParams */
static ZSTD_ParamSwitch_e resolveRowMatchFinderMode(
  ZSTD_ParamSwitch_e mode, const ZSTD_compressionParameters *const cParams)
{
  if (mode != ZSTD_ps_auto)
    return mode; /* if requested enabled, but no SIMD, we still will use row matchfinder */
  mode = ZSTD_ps_disable;
  if (!ZSTD_rowMatchFinderSupported(cParams->strategy)) return mode;
  if (cParams->windowLog > 14) mode = ZSTD_ps_enable;
  return mode;
}

/* Returns block splitter usage (generally speaking, when using slower/stronger compression
 * modes) */
static ZSTD_ParamSwitch_e resolveBlockSplitterMode(
  ZSTD_ParamSwitch_e mode, const ZSTD_compressionParameters *const cParams)
{
  if (mode != ZSTD_ps_auto) return mode;
  return (cParams->strategy >= ZSTD_btopt && cParams->windowLog >= 17) ? ZSTD_ps_enable :
									 ZSTD_ps_disable;
}

/* Returns 1 if the arguments indicate that we should allocate a chainTable, 0 otherwise */
static int ZSTD_allocateChainTable(
  const ZSTD_strategy strategy, const ZSTD_ParamSwitch_e useRowMatchFinder,
  const U32 forDDSDict)
{
  assert(useRowMatchFinder != ZSTD_ps_auto);
  /* We always should allocate a chaintable if we are allocating a matchstate for a DDS
   * dictionary matchstate. We do not allocate a chaintable if we are using ZSTD_fast, or are
   * using the row-based matchfinder.
   */
  return forDDSDict ||
    ((strategy != ZSTD_fast) && !ZSTD_rowMatchFinderUsed(strategy, useRowMatchFinder));
}

/* Returns ZSTD_ps_enable if compression parameters are such that we should
 * enable long distance matching (wlog >= 27, strategy >= btopt).
 * Returns ZSTD_ps_disable otherwise.
 */
static ZSTD_ParamSwitch_e
ZSTD_resolveEnableLdm(ZSTD_ParamSwitch_e mode, const ZSTD_compressionParameters *const cParams)
{
  if (mode != ZSTD_ps_auto) return mode;
  return (cParams->strategy >= ZSTD_btopt && cParams->windowLog >= 27) ? ZSTD_ps_enable :
									 ZSTD_ps_disable;
}

static int ZSTD_resolveExtSeqCheck(int mode) { return mode; }

/* Resolves maxBlockSize to the default if no value is present. */
static size_t ZSTD_resolveMaxBlockSize(size_t maxBlockSize)
{
  if (maxBlockSize == 0) {
    return ZSTD_BLOCKSIZE_MAX;
  } else {
    return maxBlockSize;
  }
}

static ZSTD_ParamSwitch_e ZSTD_resolveExtRepSrch(ZSTD_ParamSwitch_e value, int cLevel)
{
  if (value != ZSTD_ps_auto) return value;
  if (cLevel < 10) {
    return ZSTD_ps_disable;
  } else {
    return ZSTD_ps_enable;
  }
}

/* Returns 1 if compression parameters are such that CDict hashtable and chaintable indices are
 * tagged. If so, the tags need to be removed in ZSTD_resetCCtx_byCopyingCDict. */
static int ZSTD_CDictIndicesAreTagged(const ZSTD_compressionParameters *const cParams)
{ return cParams->strategy == ZSTD_fast || cParams->strategy == ZSTD_dfast; }

static ZSTD_CCtx_params makeCCtxParamsFromCParams(ZSTD_compressionParameters cParams)
{
  ZSTD_CCtx_params cctxParams;
  /* should not matter, as all cParams are presumed properly defined */
  ZSTD_CCtxParams_init(&cctxParams, ZSTD_CLEVEL_DEFAULT);
  cctxParams.cParams = cParams;

  cctxParams.ldmParams.enableLdm = ZSTD_ps_disable;
  cctxParams.postBlockSplitter =
    resolveBlockSplitterMode(cctxParams.postBlockSplitter, &cParams);
  cctxParams.useRowMatchFinder =
    resolveRowMatchFinderMode(cctxParams.useRowMatchFinder, &cParams);
  cctxParams.validateSequences = ZSTD_resolveExtSeqCheck(cctxParams.validateSequences);
  cctxParams.maxBlockSize = ZSTD_resolveMaxBlockSize(cctxParams.maxBlockSize);
  cctxParams.searchForExternalRepcodes =
    ZSTD_resolveExtRepSrch(cctxParams.searchForExternalRepcodes, cctxParams.compressionLevel);
  assert(!ZSTD_checkCParams(cParams));
  return cctxParams;
}

size_t ZSTD_CCtxParams_init(ZSTD_CCtx_params *cctxParams, int compressionLevel)
{
  RETURN_ERROR_IF(!cctxParams, GENERIC, "NULL pointer!");
  ZSTD_memset(cctxParams, 0, sizeof(*cctxParams));
  cctxParams->compressionLevel = compressionLevel;
  cctxParams->fParams.contentSizeFlag = 1;
  return 0;
}

#define ZSTD_NO_CLEVEL 0

/**
 * Initializes `cctxParams` from `params` and `compressionLevel`.
 * @param compressionLevel If params are derived from a compression level then that compression
 * level, otherwise ZSTD_NO_CLEVEL.
 */
static void ZSTD_CCtxParams_init_impl(
  ZSTD_CCtx_params *cctxParams, const ZSTD_parameters *params, int compressionLevel)
{
  assert(!ZSTD_checkCParams(params->cParams));
  ZSTD_memset(cctxParams, 0, sizeof(*cctxParams));
  cctxParams->cParams = params->cParams;
  cctxParams->fParams = params->fParams;
  /* Should not matter, as all cParams are presumed properly defined.
   * But, set it for tracing anyway.
   */
  cctxParams->compressionLevel = compressionLevel;
  cctxParams->useRowMatchFinder =
    resolveRowMatchFinderMode(cctxParams->useRowMatchFinder, &params->cParams);
  cctxParams->postBlockSplitter =
    resolveBlockSplitterMode(cctxParams->postBlockSplitter, &params->cParams);
  cctxParams->ldmParams.enableLdm =
    ZSTD_resolveEnableLdm(cctxParams->ldmParams.enableLdm, &params->cParams);
  cctxParams->validateSequences = ZSTD_resolveExtSeqCheck(cctxParams->validateSequences);
  cctxParams->maxBlockSize = ZSTD_resolveMaxBlockSize(cctxParams->maxBlockSize);
  cctxParams->searchForExternalRepcodes =
    ZSTD_resolveExtRepSrch(cctxParams->searchForExternalRepcodes, compressionLevel);
  DEBUGLOG(
    4, "ZSTD_CCtxParams_init_impl: useRowMatchFinder=%d, useBlockSplitter=%d ldm=%d",
    cctxParams->useRowMatchFinder, cctxParams->postBlockSplitter,
    cctxParams->ldmParams.enableLdm);
}

#define BOUNDCHECK(cParam, val) \
  do { \
    RETURN_ERROR_IF( \
      !ZSTD_cParam_withinBounds(cParam, val), paramRange, "Param out of bounds"); \
  } while (0)

static ZSTD_compressionParameters
ZSTD_dictSrch_getCParams(int const compressionLevel, size_t const dictSize);
static int ZSTD_dictSrch_isSupported(const ZSTD_compressionParameters *cParams);
static void ZSTD_dictSrch_revertCParams(ZSTD_compressionParameters *cParams);

/** ZSTD_cycleLog() :
 *  condition for correct operation : hashLog > 1 */
U32 ZSTD_cycleLog(U32 hashLog, ZSTD_strategy strat)
{
  U32 const btScale = ((U32)strat >= (U32)ZSTD_btlazy2);
  return hashLog - btScale;
}

/** ZSTD_dictAndWindowLog() :
 * Returns an adjusted window log that is large enough to fit the source and the dictionary.
 * The zstd format says that the entire dictionary is valid if one byte of the dictionary
 * is within the window. So the hashLog and chainLog should be large enough to reference both
 * the dictionary and the window. So we must use this adjusted dictAndWindowLog when downsizing
 * the hashLog and windowLog.
 * NOTE: srcSize must not be ZSTD_CONTENTSIZE_UNKNOWN.
 */
static U32 ZSTD_dictAndWindowLog(U32 windowLog, U64 srcSize, U64 dictSize)
{
  const U64 maxWindowSize = 1ULL << ZSTD_WINDOWLOG_MAX;
  /* No dictionary ==> No change */
  if (dictSize == 0) { return windowLog; }
  assert(windowLog <= ZSTD_WINDOWLOG_MAX);
  assert(srcSize != ZSTD_CONTENTSIZE_UNKNOWN); /* Handled in ZSTD_adjustCParams_internal() */
  {
    U64 const windowSize = 1ULL << windowLog;
    U64 const dictAndWindowSize = dictSize + windowSize;
    /* If the window size is already large enough to fit both the source and the dictionary
     * then just use the window size. Otherwise adjust so that it fits the dictionary and
     * the window.
     */
    if (windowSize >= dictSize + srcSize) {
      return windowLog; /* Window size large enough already */
    } else if (dictAndWindowSize >= maxWindowSize) {
      return ZSTD_WINDOWLOG_MAX; /* Larger than max window log */
    } else {
      return ZSTD_highbit32((U32)dictAndWindowSize - 1) + 1;
    }
  }
}

/** ZSTD_adjustCParams_internal() :
 *  optimize `cPar` for a specified input (`srcSize` and `dictSize`).
 *  mostly downsize to reduce memory consumption and initialization latency.
 * `srcSize` can be ZSTD_CONTENTSIZE_UNKNOWN when not known.
 * `mode` is the mode for parameter adjustment. See docs for `ZSTD_CParamMode_e`.
 *  note : `srcSize==0` means 0!
 *  condition : cPar is presumed validated (can be checked using ZSTD_checkCParams()). */
static ZSTD_compressionParameters ZSTD_adjustCParams_internal(
  ZSTD_compressionParameters cPar, unsigned long long srcSize, size_t dictSize,
  ZSTD_CParamMode_e mode, ZSTD_ParamSwitch_e useRowMatchFinder)
{
  const U64 minSrcSize = 513; /* (1<<9) + 1 */
  const U64 maxWindowResize = 1ULL << (ZSTD_WINDOWLOG_MAX - 1);
  assert(ZSTD_checkCParams(cPar) == 0);

  /* Cascade the selected strategy down to the next-highest one built into
   * this binary. */
#ifdef ZSTD_EXCLUDE_BTULTRA_BLOCK_COMPRESSOR
  if (cPar.strategy == ZSTD_btultra2) { cPar.strategy = ZSTD_btultra; }
  if (cPar.strategy == ZSTD_btultra) { cPar.strategy = ZSTD_btopt; }
#endif
#ifdef ZSTD_EXCLUDE_BTOPT_BLOCK_COMPRESSOR
  if (cPar.strategy == ZSTD_btopt) { cPar.strategy = ZSTD_btlazy2; }
#endif
#ifdef ZSTD_EXCLUDE_BTLAZY2_BLOCK_COMPRESSOR
  if (cPar.strategy == ZSTD_btlazy2) { cPar.strategy = ZSTD_lazy2; }
#endif
#ifdef ZSTD_EXCLUDE_LAZY2_BLOCK_COMPRESSOR
  if (cPar.strategy == ZSTD_lazy2) { cPar.strategy = ZSTD_lazy; }
#endif
#ifdef ZSTD_EXCLUDE_LAZY_BLOCK_COMPRESSOR
  if (cPar.strategy == ZSTD_lazy) { cPar.strategy = ZSTD_greedy; }
#endif
#ifdef ZSTD_EXCLUDE_GREEDY_BLOCK_COMPRESSOR
  if (cPar.strategy == ZSTD_greedy) { cPar.strategy = ZSTD_dfast; }
#endif
#ifdef ZSTD_EXCLUDE_DFAST_BLOCK_COMPRESSOR
  if (cPar.strategy == ZSTD_dfast) {
    cPar.strategy = ZSTD_fast;
    cPar.targetLength = 0;
  }
#endif

  switch (mode) {
  case ZSTD_cpm_unknown:
  case ZSTD_cpm_noAttachDict:
    /* If we don't know the source size, don't make any
     * assumptions about it. We will already have selected
     * smaller parameters if a dictionary is in use.
     */
    break;
  case ZSTD_cpm_createCDict:
    /* Assume a small source size when creating a dictionary
     * with an unknown source size.
     */
    if (dictSize && srcSize == ZSTD_CONTENTSIZE_UNKNOWN) srcSize = minSrcSize;
    break;
  case ZSTD_cpm_attachDict:
    /* Dictionary has its own dedicated parameters which have
     * already been selected. We are selecting parameters
     * for only the source.
     */
    dictSize = 0;
    break;
  default:
    assert(0);
    break;
  }

  /* resize windowLog if input is small enough, to use less memory */
  if ((srcSize <= maxWindowResize) && (dictSize <= maxWindowResize)) {
    U32 const	     tSize = (U32)(srcSize + dictSize);
    static U32 const hashSizeMin = 1 << ZSTD_HASHLOG_MIN;
    U32 const srcLog = (tSize < hashSizeMin) ? ZSTD_HASHLOG_MIN : ZSTD_highbit32(tSize - 1) + 1;
    if (cPar.windowLog > srcLog) cPar.windowLog = srcLog;
  }
  if (srcSize != ZSTD_CONTENTSIZE_UNKNOWN) {
    U32 const dictAndWindowLog =
      ZSTD_dictAndWindowLog(cPar.windowLog, (U64)srcSize, (U64)dictSize);
    U32 const cycleLog = ZSTD_cycleLog(cPar.chainLog, cPar.strategy);
    if (cPar.hashLog > dictAndWindowLog + 1) cPar.hashLog = dictAndWindowLog + 1;
    if (cycleLog > dictAndWindowLog) cPar.chainLog -= (cycleLog - dictAndWindowLog);
  }

  if (cPar.windowLog < ZSTD_WINDOWLOG_ABSOLUTEMIN)
    cPar.windowLog = ZSTD_WINDOWLOG_ABSOLUTEMIN; /* minimum wlog required for valid frame header
						  */

  /* We can't use more than 32 bits of hash in total, so that means that we require:
   * (hashLog + 8) <= 32 && (chainLog + 8) <= 32
   */
  if (mode == ZSTD_cpm_createCDict && ZSTD_CDictIndicesAreTagged(&cPar)) {
    U32 const maxShortCacheHashLog = 32 - ZSTD_SHORT_CACHE_TAG_BITS;
    if (cPar.hashLog > maxShortCacheHashLog) { cPar.hashLog = maxShortCacheHashLog; }
    if (cPar.chainLog > maxShortCacheHashLog) { cPar.chainLog = maxShortCacheHashLog; }
  }

  (void)useRowMatchFinder;
  return cPar;
}

static ZSTD_compressionParameters ZSTD_getCParams_internal(
  int compressionLevel, unsigned long long srcSizeHint, size_t dictSize,
  ZSTD_CParamMode_e mode);
static ZSTD_parameters ZSTD_getParams_internal(
  int compressionLevel, unsigned long long srcSizeHint, size_t dictSize,
  ZSTD_CParamMode_e mode);

static void ZSTD_overrideCParams(
  ZSTD_compressionParameters *cParams, const ZSTD_compressionParameters *overrides)
{
  if (overrides->windowLog) cParams->windowLog = overrides->windowLog;
  if (overrides->hashLog) cParams->hashLog = overrides->hashLog;
  if (overrides->chainLog) cParams->chainLog = overrides->chainLog;
  if (overrides->searchLog) cParams->searchLog = overrides->searchLog;
  if (overrides->minMatch) cParams->minMatch = overrides->minMatch;
  if (overrides->targetLength) cParams->targetLength = overrides->targetLength;
  if (overrides->strategy) cParams->strategy = overrides->strategy;
}

ZSTD_compressionParameters getCParamsFromCCtxParams(
  const ZSTD_CCtx_params *CCtxParams, U64 srcSizeHint, size_t dictSize, ZSTD_CParamMode_e mode)
{
  ZSTD_compressionParameters cParams;
  if (srcSizeHint == ZSTD_CONTENTSIZE_UNKNOWN && CCtxParams->srcSizeHint > 0) {
    assert(CCtxParams->srcSizeHint >= 0);
    srcSizeHint = (U64)CCtxParams->srcSizeHint;
  }
  cParams = ZSTD_getCParams_internal(CCtxParams->compressionLevel, srcSizeHint, dictSize, mode);
  ZSTD_overrideCParams(&cParams, &CCtxParams->cParams);
  assert(!ZSTD_checkCParams(cParams));
  /* srcSizeHint == 0 means 0 */
  return ZSTD_adjustCParams_internal(
    cParams, srcSizeHint, dictSize, mode, CCtxParams->useRowMatchFinder);
}

static size_t ZSTD_sizeof_matchState(
  const ZSTD_compressionParameters *const cParams, const ZSTD_ParamSwitch_e useRowMatchFinder,
  const int enableDedicatedDictSearch, const U32 forCCtx)
{
  /* chain table size should be 0 for fast or row-hash strategies */
  size_t const chainSize =
    ZSTD_allocateChainTable(
      cParams->strategy, useRowMatchFinder, enableDedicatedDictSearch && !forCCtx) ?
    ((size_t)1 << cParams->chainLog) :
    0;
  size_t const hSize = ((size_t)1) << cParams->hashLog;
  U32 const    hashLog3 =
    (forCCtx && cParams->minMatch == 3) ? MIN(ZSTD_HASHLOG3_MAX, cParams->windowLog) : 0;
  size_t const h3Size = hashLog3 ? ((size_t)1) << hashLog3 : 0;
  /* We don't use ZSTD_cwksp_alloc_size() here because the tables aren't
   * surrounded by redzones in ASAN. */
  size_t const tableSpace =
    chainSize * sizeof(U32) + hSize * sizeof(U32) + h3Size * sizeof(U32);
  size_t const optPotentialSpace = cwksp_aligned64_alloc_size((MaxML + 1) * sizeof(U32)) +
    cwksp_aligned64_alloc_size((MaxLL + 1) * sizeof(U32)) +
    cwksp_aligned64_alloc_size((MaxOff + 1) * sizeof(U32)) +
    cwksp_aligned64_alloc_size((1 << Litbits) * sizeof(U32)) +
    cwksp_aligned64_alloc_size(ZSTD_OPT_SIZE * sizeof(ZSTD_match_t)) +
    cwksp_aligned64_alloc_size(ZSTD_OPT_SIZE * sizeof(ZSTD_optimal_t));
  size_t const lazyAdditionalSpace =
    ZSTD_rowMatchFinderUsed(cParams->strategy, useRowMatchFinder) ?
    cwksp_aligned64_alloc_size(hSize) :
    0;
  size_t const optSpace = (forCCtx && (cParams->strategy >= ZSTD_btopt)) ? optPotentialSpace :
									   0;
  size_t const slackSpace = cwksp_slack_space_required();

  /* tables are guaranteed to be sized in multiples of 64 bytes (or 16 uint32_t) */
  ZSTD_STATIC_ASSERT(
    ZSTD_HASHLOG_MIN >= 4 && ZSTD_WINDOWLOG_MIN >= 4 && ZSTD_CHAINLOG_MIN >= 4);
  assert(useRowMatchFinder != ZSTD_ps_auto);

  DEBUGLOG(
    4, "chainSize: %u - hSize: %u - h3Size: %u", (U32)chainSize, (U32)hSize, (U32)h3Size);
  return tableSpace + optSpace + slackSpace + lazyAdditionalSpace;
}

/* Helper function for calculating memory requirements.
 * Gives a tighter bound than ZSTD_sequenceBound() by taking minMatch into account. */
static size_t ZSTD_maxNbSeq(size_t blockSize, unsigned minMatch, int useSequenceProducer)
{
  U32 const divider = (minMatch == 3 || useSequenceProducer) ? 3 : 4;
  return blockSize / divider;
}

static size_t ZSTD_estCCtxParamsSizeImpl(
  const ZSTD_compressionParameters *cParams, const ldmParams_t *, const int isStatic,
  const ZSTD_ParamSwitch_e useRowMatchFinder, const size_t buffInSize, const size_t buffOutSize,
  const U64 pledgedSrcSize, int useSequenceProducer, size_t maxBlockSize)
{
  size_t const windowSize = (size_t)BOUNDED(1ULL, 1ULL << cParams->windowLog, pledgedSrcSize);
  size_t const blockSize = MIN(ZSTD_resolveMaxBlockSize(maxBlockSize), windowSize);
  size_t const maxNbSeq = ZSTD_maxNbSeq(blockSize, cParams->minMatch, useSequenceProducer);
  size_t const tokenSpace = ZSTD_cwksp_alloc_size(WILDCOPY_OVERLENGTH + blockSize) +
    cwksp_aligned64_alloc_size(maxNbSeq * sizeof(SeqDef)) +
    3 * ZSTD_cwksp_alloc_size(maxNbSeq * sizeof(BYTE));
  size_t const tmpWorkSpace = ZSTD_cwksp_alloc_size(TMP_WORKSPACE_SIZE);
  size_t const blockStateSpace = 2 * ZSTD_cwksp_alloc_size(sizeof(ZSTD_compressedBlockState_t));
  size_t const matchStateSize = ZSTD_sizeof_matchState(
    cParams, useRowMatchFinder, /* enableDedicatedDictSearch */ 0, /* forCCtx */ 1);

  size_t const bufferSpace =
    ZSTD_cwksp_alloc_size(buffInSize) + ZSTD_cwksp_alloc_size(buffOutSize);

  size_t const cctxSpace = isStatic ? ZSTD_cwksp_alloc_size(sizeof(ZSTD_CCtx)) : 0;

  size_t const maxNbExternalSeq = ZSTD_sequenceBound(blockSize);
  size_t const externalSeqSpace = useSequenceProducer ?
    cwksp_aligned64_alloc_size(maxNbExternalSeq * sizeof(ZSTD_Sequence)) :
    0;

  size_t const neededSpace = cctxSpace + tmpWorkSpace + blockStateSpace + matchStateSize +
    tokenSpace + bufferSpace + externalSeqSpace;

  DEBUGLOG(5, "estimate workspace : %u", (U32)neededSpace);
  return neededSpace;
}

size_t ZSTD_estCCtxSize_byParams(const ZSTD_CCtx_params *params)
{
  ZSTD_compressionParameters const cParams =
    getCParamsFromCCtxParams(params, ZSTD_CONTENTSIZE_UNKNOWN, 0, ZSTD_cpm_noAttachDict);
  ZSTD_ParamSwitch_e const useRowMatchFinder =
    resolveRowMatchFinderMode(params->useRowMatchFinder, &cParams);

  RETURN_ERROR_IF(
    params->nbWorkers > 0, GENERIC,
    "Estimate CCtx size is supported for single-threaded compression only.");
  /* estimateCCtxSize is for one-shot compression. So no buffers should
   * be needed. However, we still allocate two 0-sized buffers, which can
   * take space under ASAN. */
  return ZSTD_estCCtxParamsSizeImpl(
    &cParams, &params->ldmParams, 1, useRowMatchFinder, 0, 0, ZSTD_CONTENTSIZE_UNKNOWN,
    ZSTD_hasExtSeqProd(params), params->maxBlockSize);
}

size_t ZSTD_estCCtxSize_useCParams(ZSTD_compressionParameters cParams)
{
  ZSTD_CCtx_params initialParams = makeCCtxParamsFromCParams(cParams);
  if (ZSTD_rowMatchFinderSupported(cParams.strategy)) {
    /* Pick bigger of not using and using row-based matchfinder for greedy and lazy strategies
     */
    size_t noRowCCtxSize;
    size_t rowCCtxSize;
    initialParams.useRowMatchFinder = ZSTD_ps_disable;
    noRowCCtxSize = ZSTD_estCCtxSize_byParams(&initialParams);
    initialParams.useRowMatchFinder = ZSTD_ps_enable;
    rowCCtxSize = ZSTD_estCCtxSize_byParams(&initialParams);
    return MAX(noRowCCtxSize, rowCCtxSize);
  } else {
    return ZSTD_estCCtxSize_byParams(&initialParams);
  }
}

static size_t ZSTD_estCCtxSize_impl(int compressionLevel)
{
  int				  tier = 0;
  size_t			  largestSize = 0;
  static const unsigned long long srcSizeTiers[4] = {
    16 KB, 128 KB, 256 KB, ZSTD_CONTENTSIZE_UNKNOWN};
  for (; tier < 4; ++tier) {
    /* Choose the set of cParams for a given level across all srcSizes that give the largest
     * cctxSize */
    ZSTD_compressionParameters const cParams =
      ZSTD_getCParams_internal(compressionLevel, srcSizeTiers[tier], 0, ZSTD_cpm_noAttachDict);
    largestSize = MAX(ZSTD_estCCtxSize_useCParams(cParams), largestSize);
  }
  return largestSize;
}

size_t ZSTD_estimateCCtxSize(int compressionLevel)
{
  int	 level;
  size_t memBudget = 0;
  for (level = MIN(compressionLevel, 1); level <= compressionLevel; level++) {
    /* Ensure monotonically increasing memory usage as compression level increases */
    size_t const newMB = ZSTD_estCCtxSize_impl(level);
    if (newMB > memBudget) memBudget = newMB;
  }
  return memBudget;
}

static void ZSTD_assertEqualCParams(
  ZSTD_compressionParameters cParams1, ZSTD_compressionParameters cParams2)
{
  (void)cParams1;
  (void)cParams2;
  assert(cParams1.windowLog == cParams2.windowLog);
  assert(cParams1.chainLog == cParams2.chainLog);
  assert(cParams1.hashLog == cParams2.hashLog);
  assert(cParams1.searchLog == cParams2.searchLog);
  assert(cParams1.minMatch == cParams2.minMatch);
  assert(cParams1.targetLength == cParams2.targetLength);
  assert(cParams1.strategy == cParams2.strategy);
}

void ZSTD_reset_compedBlockState(ZSTD_compressedBlockState_t *bs)
{
  int i;
  for (i = 0; i < ZSTD_REP_NUM; ++i) bs->rep[i] = repStartValue[i];
  bs->entropy.huf.repeatMode = HUF_repeat_none;
  bs->entropy.fse.offcode_repeatMode = FSE_repeat_none;
  bs->entropy.fse.matchlength_repeatMode = FSE_repeat_none;
  bs->entropy.fse.litlength_repeatMode = FSE_repeat_none;
}

/*! ZSTD_invalidateMatchState()
 *  Invalidate all the matches in the match finder tables.
 *  Requires nextSrc and base to be set (can be NULL).
 */
static void ZSTD_invalidateMatchState(ZSTD_MatchState_t *ms)
{
  ZSTD_window_clear(&ms->window);

  ms->nextToUpdate = ms->window.dictLimit;
  ms->loadedDictEnd = 0;
  ms->opt.litLengthSum = 0; /* force reset of btopt stats */
  ms->dictMatchState = NULL;
}

/**
 * Controls, for this matchState reset, whether the tables need to be cleared /
 * prepared for the coming compression (ZSTDcrp_makeClean), or whether the
 * tables can be left unclean (ZSTDcrp_leaveDirty), because we know that a
 * subsequent operation will overwrite the table space anyways (e.g., copying
 * the matchState contents in from a CDict).
 */
typedef enum { ZSTDcrp_makeClean, ZSTDcrp_leaveDirty } ZSTD_compResetPolicy_e;

/**
 * Controls, for this matchState reset, whether indexing can continue where it
 * left off (ZSTDirp_continue), or whether it needs to be restarted from zero
 * (ZSTDirp_reset).
 */
typedef enum { ZSTDirp_continue, ZSTDirp_reset } ZSTD_indexResetPolicy_e;

typedef enum { ZSTD_resetTarget_CDict, ZSTD_resetTarget_CCtx } ZSTD_resetTarget_e;

/* Mixes bits in a 64 bits in a value, based on XXH3_rrmxmx */
static U64 ZSTD_bitmix(U64 val, U64 len)
{
  val ^= ZSTD_rotateRight_U64(val, 49) ^ ZSTD_rotateRight_U64(val, 24);
  val *= 0x9FB21C651E98DF25ULL;
  val ^= (val >> 35) + len;
  val *= 0x9FB21C651E98DF25ULL;
  return val ^ (val >> 28);
}

/* Mixes in the hashSalt and hashSaltEntropy to create a new hashSalt */
static void ZSTD_advanceHashSalt(ZSTD_MatchState_t *ms)
{ ms->hashSalt = ZSTD_bitmix(ms->hashSalt, 8) ^ ZSTD_bitmix((U64)ms->hashSaltEntropy, 4); }

static size_t ZSTD_reset_matchState(
  ZSTD_MatchState_t *ms, ZSTD_cwksp *ws, const ZSTD_compressionParameters *cParams,
  const ZSTD_ParamSwitch_e useRowMatchFinder, const ZSTD_compResetPolicy_e crp,
  const ZSTD_indexResetPolicy_e forceResetIndex, const ZSTD_resetTarget_e forWho)
{
  /* disable chain table allocation for fast or row-based strategies */
  size_t const chainSize = ZSTD_allocateChainTable(
			     cParams->strategy, useRowMatchFinder,
			     ms->dedicatedDictSearch && (forWho == ZSTD_resetTarget_CDict)) ?
    ((size_t)1 << cParams->chainLog) :
    0;
  size_t const hSize = ((size_t)1) << cParams->hashLog;
  U32 const    hashLog3 = ((forWho == ZSTD_resetTarget_CCtx) && cParams->minMatch == 3) ?
    MIN(ZSTD_HASHLOG3_MAX, cParams->windowLog) :
    0;
  size_t const h3Size = hashLog3 ? ((size_t)1) << hashLog3 : 0;

  DEBUGLOG(4, "reset indices : %u", forceResetIndex == ZSTDirp_reset);
  assert(useRowMatchFinder != ZSTD_ps_auto);
  if (forceResetIndex == ZSTDirp_reset) {
    ZSTD_window_init(&ms->window);
    ZSTD_cwksp_mark_tables_dirty(ws);
  }

  ms->hashLog3 = hashLog3;
  ms->lazySkipping = 0;

  ZSTD_invalidateMatchState(ms);

  assert(!ZSTD_cwksp_reserve_failed(ws)); /* check that allocation hasn't already failed */

  ZSTD_cwksp_clear_tables(ws);

  DEBUGLOG(5, "reserving table space");
  /* table Space */
  ms->hashTable = (U32 *)ZSTD_cwksp_reserve_table(ws, hSize * sizeof(U32));
  ms->chainTable = (U32 *)ZSTD_cwksp_reserve_table(ws, chainSize * sizeof(U32));
  ms->hashTable3 = (U32 *)ZSTD_cwksp_reserve_table(ws, h3Size * sizeof(U32));
  RETURN_ERROR_IF(
    ZSTD_cwksp_reserve_failed(ws), memory_allocation,
    "failed a workspace allocation in ZSTD_reset_matchState");

  DEBUGLOG(4, "reset table : %u", crp != ZSTDcrp_leaveDirty);
  if (crp != ZSTDcrp_leaveDirty) {
    /* reset tables only */
    ZSTD_cwksp_clean_tables(ws);
  }

  if (ZSTD_rowMatchFinderUsed(cParams->strategy, useRowMatchFinder)) {
    /* Row match finder needs an additional table of hashes ("tags") */
    size_t const tagTableSize = hSize;
    /* We want to generate a new salt in case we reset a Cctx, but we always want to use
     * 0 when we reset a Cdict */
    if (forWho == ZSTD_resetTarget_CCtx) {
      ms->tagTable = (BYTE *)ZSTD_cwksp_resInitAligned(ws, tagTableSize);
      ZSTD_advanceHashSalt(ms);
    } else {
      /* When we are not salting we want to always memset the memory */
      ms->tagTable = (BYTE *)ZSTD_cwksp_reserve_aligned64(ws, tagTableSize);
      ZSTD_memset(ms->tagTable, 0, tagTableSize);
      ms->hashSalt = 0;
    }
    { /* Switch to 32-entry rows if searchLog is 5 (or more) */
      U32 const rowLog = BOUNDED(4, cParams->searchLog, 6);
      assert(cParams->hashLog >= rowLog);
      ms->rowHashLog = cParams->hashLog - rowLog;
    }
  }

  /* opt parser space */
  if ((forWho == ZSTD_resetTarget_CCtx) && (cParams->strategy >= ZSTD_btopt)) {
    DEBUGLOG(4, "reserving optimal parser space");
    ms->opt.litFreq =
      (unsigned *)ZSTD_cwksp_reserve_aligned64(ws, (1 << Litbits) * sizeof(unsigned));
    ms->opt.litLengthFreq =
      (unsigned *)ZSTD_cwksp_reserve_aligned64(ws, (MaxLL + 1) * sizeof(unsigned));
    ms->opt.matchLengthFreq =
      (unsigned *)ZSTD_cwksp_reserve_aligned64(ws, (MaxML + 1) * sizeof(unsigned));
    ms->opt.offCodeFreq =
      (unsigned *)ZSTD_cwksp_reserve_aligned64(ws, (MaxOff + 1) * sizeof(unsigned));
    ms->opt.matchTable =
      (ZSTD_match_t *)ZSTD_cwksp_reserve_aligned64(ws, ZSTD_OPT_SIZE * sizeof(ZSTD_match_t));
    ms->opt.priceTable = (ZSTD_optimal_t *)ZSTD_cwksp_reserve_aligned64(
      ws, ZSTD_OPT_SIZE * sizeof(ZSTD_optimal_t));
  }

  ms->cParams = *cParams;

  RETURN_ERROR_IF(
    ZSTD_cwksp_reserve_failed(ws), memory_allocation,
    "failed a workspace allocation in ZSTD_reset_matchState");
  return 0;
}

/* ZSTD_indexTooCloseToMax() :
 * minor optimization : prefer memset() rather than reduceIndex()
 * which is measurably slow in some circumstances (reported for Visual Studio).
 * Works when re-using a context for a lot of smallish inputs :
 * if all inputs are smaller than ZSTD_INDEXOVERFLOW_MARGIN,
 * memset() will be triggered before reduceIndex().
 */
#define ZSTD_INDEXOVERFLOW_MARGIN (16 MB)
static int ZSTD_indexTooCloseToMax(ZSTD_window_t w)
{ return (size_t)(w.nextSrc - w.base) > (ZSTD_CURRENT_MAX - ZSTD_INDEXOVERFLOW_MARGIN); }

/** ZSTD_dictTooBig():
 * When dictionaries are larger than ZSTD_CHUNKSIZE_MAX they can't be loaded in
 * one go generically. So we ensure that in that case we reset the tables to zero,
 * so that we can load as much of the dictionary as possible.
 */
static int ZSTD_dictTooBig(size_t const loadedDictSize)
{ return loadedDictSize > ZSTD_CHUNKSIZE_MAX; }

/*! ZSTD_resetCCtx_internal() :
 * @param loadedDictSize The size of the dictionary to be loaded
 * into the context, if any. If no dictionary is used, or the
 * dictionary is being attached / copied, then pass 0.
 * note : `params` are assumed fully validated at this stage.
 */
static size_t ZSTD_resetCCtx_internal(
  ZSTD_CCtx *zc, ZSTD_CCtx_params const *params, U64 const pledgedSrcSize,
  size_t const loadedDictSize, ZSTD_compResetPolicy_e const crp,
  ZSTD_buffered_policy_e const zbuff)
{
  ZSTD_cwksp *const ws = &zc->workspace;
  DEBUGLOG(
    4,
    "ZSTD_resetCCtx_internal: pledgedSrcSize=%u, wlog=%u, useRowMatchFinder=%d "
    "useBlockSplitter=%d",
    (U32)pledgedSrcSize, params->cParams.windowLog, (int)params->useRowMatchFinder,
    (int)params->postBlockSplitter);
  assert(!ZSTD_isError(ZSTD_checkCParams(params->cParams)));

  zc->isFirstBlock = 1;

  /* Set applied params early so we can modify them for LDM,
   * and point params at the applied params.
   */
  zc->appliedParams = *params;
  params = &zc->appliedParams;

  assert(params->useRowMatchFinder != ZSTD_ps_auto);
  assert(params->postBlockSplitter != ZSTD_ps_auto);
  assert(params->ldmParams.enableLdm != ZSTD_ps_auto);
  assert(params->maxBlockSize != 0);
  {
    size_t const windowSize =
      MAX(1, (size_t)MIN(((U64)1 << params->cParams.windowLog), pledgedSrcSize));
    size_t const blockSize = MIN(params->maxBlockSize, windowSize);
    size_t const maxNbSeq =
      ZSTD_maxNbSeq(blockSize, params->cParams.minMatch, ZSTD_hasExtSeqProd(params));
    size_t const buffOutSize =
      (zbuff == ZSTDb_buffered && params->outBufferMode == ZSTD_bm_buffered) ?
      ZSTD_compressLen(blockSize) + 1 :
      0;
    size_t const buffInSize =
      (zbuff == ZSTDb_buffered && params->inBufferMode == ZSTD_bm_buffered) ?
      windowSize + blockSize :
      0;

    int const indexTooClose = ZSTD_indexTooCloseToMax(zc->blockState.matchState.window);
    int const dictTooBig = ZSTD_dictTooBig(loadedDictSize);
    ZSTD_indexResetPolicy_e needsIndexReset =
      (indexTooClose || dictTooBig || !zc->initialized) ? ZSTDirp_reset : ZSTDirp_continue;

    size_t const neededSpace = ZSTD_estCCtxParamsSizeImpl(
      &params->cParams, &params->ldmParams, zc->staticSize != 0, params->useRowMatchFinder,
      buffInSize, buffOutSize, pledgedSrcSize, ZSTD_hasExtSeqProd(params),
      params->maxBlockSize);

    FORWARD_IF_ERROR(neededSpace, "cctx size estimate failed!");

    RETURN_ERROR_IF(
      ZSTD_cwksp_sizeof(ws) < neededSpace, memory_allocation, "static cctx : no resize");

    ZSTD_cwksp_clear(ws);

    /* init params */
    zc->blockState.matchState.cParams = params->cParams;
    zc->blockState.matchState.prefetchCDictTables =
      params->prefetchCDictTables == ZSTD_ps_enable;
    zc->pledgedSrcSizePlusOne = pledgedSrcSize + 1;
    zc->consumedSrcSize = 0;
    zc->producedCSize = 0;
    if (pledgedSrcSize == ZSTD_CONTENTSIZE_UNKNOWN)
      zc->appliedParams.fParams.contentSizeFlag = 0;
    DEBUGLOG(
      4, "pledged content size : %u ; flag : %u", (unsigned)pledgedSrcSize,
      zc->appliedParams.fParams.contentSizeFlag);
    zc->blockSizeMax = blockSize;

    XXH64_reset(&zc->xxhState, 0);
    zc->stage = ZSTDcs_init;
    zc->dictID = 0;
    zc->dictContentSize = 0;

    ZSTD_reset_compedBlockState(zc->blockState.prevCBlock);

    FORWARD_IF_ERROR(
      ZSTD_reset_matchState(
	&zc->blockState.matchState, ws, &params->cParams, params->useRowMatchFinder, crp,
	needsIndexReset, ZSTD_resetTarget_CCtx),
      "");

    zc->seqStore.sequencesStart =
      (SeqDef *)ZSTD_cwksp_reserve_aligned64(ws, maxNbSeq * sizeof(SeqDef));

    /* buffers */

    /* ZSTD_wildcopy() is used to copy into the literals buffer,
     * so we have to oversize the buffer by WILDCOPY_OVERLENGTH bytes.
     */
    zc->seqStore.litStart = ZSTD_cwksp_reserve_buffer(ws, blockSize + WILDCOPY_OVERLENGTH);
    zc->seqStore.maxNbLit = blockSize;

    zc->bufferedPolicy = zbuff;
    zc->inBuffSize = buffInSize;
    zc->inBuff = (char *)ZSTD_cwksp_reserve_buffer(ws, buffInSize);
    zc->outBuffSize = buffOutSize;
    zc->outBuff = (char *)ZSTD_cwksp_reserve_buffer(ws, buffOutSize);

    /* sequences storage */
    ZSTD_refExtSeqs(zc, NULL, 0);
    zc->seqStore.maxNbSeq = maxNbSeq;
    zc->seqStore.llCode = ZSTD_cwksp_reserve_buffer(ws, maxNbSeq * sizeof(BYTE));
    zc->seqStore.mlCode = ZSTD_cwksp_reserve_buffer(ws, maxNbSeq * sizeof(BYTE));
    zc->seqStore.ofCode = ZSTD_cwksp_reserve_buffer(ws, maxNbSeq * sizeof(BYTE));

    DEBUGLOG(
      3, "wksp: finished allocating, %zd bytes remain available",
      ZSTD_cwksp_available_space(ws));
    assert(ZSTD_cwksp_estSpaceFits(ws, neededSpace));

    zc->initialized = 1;

    return 0;
  }
}

#define ZSTD_ROWSIZE 16
/*! ZSTD_reduceTable() :
 *  reduce table indexes by `reducerValue`, or squash to zero.
 *  PreserveMark preserves "unsorted mark" for btlazy2 strategy.
 *  It must be set to a clear 0/1 value, to remove branch during inlining.
 *  Presume table size is a multiple of ZSTD_ROWSIZE
 *  to help auto-vectorization */
FORCE_INLINE_TEMPLATE void ZSTD_reduceTable_internal(
  U32 *const table, U32 const size, U32 const reducerValue, int const preserveMark)
{
  int const nbRows = (int)size / ZSTD_ROWSIZE;
  int	    cellNb = 0;
  int	    rowNb;
  /* Protect special index values < ZSTD_WINDOW_START_INDEX. */
  U32 const reducerThreshold = reducerValue + ZSTD_WINDOW_START_INDEX;
  assert((size & (ZSTD_ROWSIZE - 1)) == 0); /* multiple of ZSTD_ROWSIZE */
  assert(size < (1U << 31));		    /* can be cast to int */

#if ZSTD_MEMORY_SANITIZER && !defined(ZSTD_MSAN_NO_POISON_WKSP)
  /* To validate that the table reuse logic is sound, and that we don't
   * access table space that we haven't cleaned, we re-"poison" the table
   * space every time we mark it dirty.
   *
   * This function however is intended to operate on those dirty tables and
   * re-clean them. So when this function is used correctly, we can unpoison
   * the memory it operated on. This introduces a blind spot though, since
   * if we now try to operate on __actually__ poisoned memory, we will not
   * detect that. */
  __msan_unpoison(table, size * sizeof(U32));
#endif

  for (rowNb = 0; rowNb < nbRows; rowNb++) {
    int column;
    for (column = 0; column < ZSTD_ROWSIZE; column++) {
      U32 newVal;
      if (preserveMark && table[cellNb] == ZSTD_DUBT_UNSORTED_MARK) {
	/* This write is pointless, but is required(?) for the compiler
	 * to auto-vectorize the loop. */
	newVal = ZSTD_DUBT_UNSORTED_MARK;
      } else if (table[cellNb] < reducerThreshold) {
	newVal = 0;
      } else {
	newVal = table[cellNb] - reducerValue;
      }
      table[cellNb] = newVal;
      cellNb++;
    }
  }
}

static void ZSTD_reduceTable(U32 *const table, U32 const size, U32 const reducerValue)
{ ZSTD_reduceTable_internal(table, size, reducerValue, 0); }

static void ZSTD_reduceTable_btlazy2(U32 *const table, U32 const size, U32 const reducerValue)
{ ZSTD_reduceTable_internal(table, size, reducerValue, 1); }

/*! ZSTD_reduceIndex() :
 *   rescale all indexes to avoid future overflow (indexes are U32) */
static void
ZSTD_reduceIndex(ZSTD_MatchState_t *ms, ZSTD_CCtx_params const *params, const U32 reducerValue)
{
  {
    U32 const hSize = (U32)1 << params->cParams.hashLog;
    ZSTD_reduceTable(ms->hashTable, hSize, reducerValue);
  }

  if (ZSTD_allocateChainTable(
	params->cParams.strategy, params->useRowMatchFinder, (U32)ms->dedicatedDictSearch)) {
    U32 const chainSize = (U32)1 << params->cParams.chainLog;
    if (params->cParams.strategy == ZSTD_btlazy2)
      ZSTD_reduceTable_btlazy2(ms->chainTable, chainSize, reducerValue);
    else
      ZSTD_reduceTable(ms->chainTable, chainSize, reducerValue);
  }

  if (ms->hashLog3) {
    U32 const h3Size = (U32)1 << ms->hashLog3;
    ZSTD_reduceTable(ms->hashTable3, h3Size, reducerValue);
  }
}

/*-*******************************************************
 *  Block entropic compression
 *********************************************************/

/* See doc/zstd_compression_format.md for detailed format description */

int ZSTD_seqToCodes(const SeqStore_t *seqStorePtr)
{
  const SeqDef *const sequences = seqStorePtr->sequencesStart;
  BYTE *const	      llCodeTable = seqStorePtr->llCode;
  BYTE *const	      ofCodeTable = seqStorePtr->ofCode;
  BYTE *const	      mlCodeTable = seqStorePtr->mlCode;
  U32 const	      nbSeq = (U32)(seqStorePtr->sequences - seqStorePtr->sequencesStart);
  U32		      u;
  int		      longOffsets = 0;
  assert(nbSeq <= seqStorePtr->maxNbSeq);
  for (u = 0; u < nbSeq; u++) {
    U32 const llv = sequences[u].litLength;
    U32 const ofCode = ZSTD_highbit32(sequences[u].offBase);
    U32 const mlv = sequences[u].mlBase;
    llCodeTable[u] = (BYTE)ZSTD_LLcode(llv);
    ofCodeTable[u] = (BYTE)ofCode;
    mlCodeTable[u] = (BYTE)ZSTD_MLcode(mlv);
    assert(!(MEM_64bits() && ofCode >= STREAM_ACCUMULATOR_MIN));
    if (MEM_32bits() && ofCode >= STREAM_ACCUMULATOR_MIN) longOffsets = 1;
  }
  if (seqStorePtr->longLengthType == ZSTD_llt_literalLength)
    llCodeTable[seqStorePtr->longLengthPos] = MaxLL;
  if (seqStorePtr->longLengthType == ZSTD_llt_matchLength)
    mlCodeTable[seqStorePtr->longLengthPos] = MaxML;
  return longOffsets;
}

/* ZSTD_useTargetCBlockSize():
 * Returns if target compressed block size param is being used.
 * If used, compression will do best effort to make a compressed block size to be around
 * targetCBlockSize. Returns 1 if true, 0 otherwise. */
static int ZSTD_useTargetCBlockSize(const ZSTD_CCtx_params *cctxParams)
{
  DEBUGLOG(5, "ZSTD_useTargetCBlockSize (targetCBlockSize=%zu)", cctxParams->targetCBlockSize);
  return (cctxParams->targetCBlockSize != 0);
}

/* ZSTD_blockSplitterEnabled():
 * Returns if block splitting param is being used
 * If used, compression will do best effort to split a block in order to improve compression
 * ratio. At the time this function is called, the parameter must be finalized. Returns 1 if
 * true, 0 otherwise. */
static int ZSTD_blockSplitterEnabled(ZSTD_CCtx_params *cctxParams)
{
  DEBUGLOG(
    5, "ZSTD_blockSplitterEnabled (postBlockSplitter=%d)", cctxParams->postBlockSplitter);
  assert(cctxParams->postBlockSplitter != ZSTD_ps_auto);
  return (cctxParams->postBlockSplitter == ZSTD_ps_enable);
}

/* Type returned by ZSTD_mkSeqsStats containing finalized symbol encoding types
 * and size of the sequences statistics
 */
typedef struct {
  U32		LLtype;
  U32		Offtype;
  U32		MLtype;
  size_t	size;
  // Accounts for the decoder behavior in 1.3.4. See entropyCompSeqStore_impl().
  size_t	lastCountSize;
  int		longOffsets;
} ZSTD_symEncTypeStats_t;

// Builds encoder tables in nextEntropy and reports a byte count or an error.
static ZSTD_symEncTypeStats_t ZSTD_mkSeqsStats(
  const SeqStore_t *seqStorePtr, size_t nbSeq,
  const ZSTD_fseCTables_t *prevEntropy, ZSTD_fseCTables_t *nextEntropy,
  BYTE *dst, const BYTE *const dstEnd, ZSTD_strategy strategy,
  unsigned *countWorkspace, void *entropyWorkspace, size_t entropyWkspSize)
{
  BYTE *const		ostart = dst;
  const BYTE *const	oend = dstEnd;
  BYTE			*op = ostart;
  FSE_CTable		*CTable_LitLength = nextEntropy->litlengthCTable;
  FSE_CTable		*CTable_OffsetBits = nextEntropy->offcodeCTable;
  FSE_CTable		*CTable_MatchLength = nextEntropy->matchlengthCTable;
  const BYTE		*ofCodeTable = seqStorePtr->ofCode;
  const BYTE		*llCodeTable = seqStorePtr->llCode;
  const BYTE		*mlCodeTable = seqStorePtr->mlCode;
  ZSTD_symEncTypeStats_t	stats;

  stats.lastCountSize = 0;
  stats.longOffsets = ZSTD_seqToCodes(seqStorePtr);
  assert(op <= oend);
  assert(nbSeq != 0); /* ZSTD_selectEncodingType() divides by nbSeq */
  /* build CTable for Literal Lengths */
  {
    unsigned	 max = MaxLL;
    size_t const mostFrequent = HIST_countFast_wksp(
      countWorkspace, &max, llCodeTable, nbSeq, entropyWorkspace, entropyWkspSize); /* can't
										       fail */
    DEBUGLOG(5, "Building LL table");
    nextEntropy->litlength_repeatMode = prevEntropy->litlength_repeatMode;
    stats.LLtype = ZSTD_selectEncodingType(
      &nextEntropy->litlength_repeatMode, countWorkspace, max, mostFrequent, nbSeq, LLFSELog,
      prevEntropy->litlengthCTable, LL_defaultNorm, LL_defaultNormLog, ZSTD_defaultAllowed,
      strategy);
    assert(set_basic < set_compressed && set_rle < set_compressed);
    assert(
      !(stats.LLtype < set_compressed &&
	nextEntropy->litlength_repeatMode != FSE_repeat_none)); /* We don't copy tables */
    {
      size_t const countSize = ZSTD_buildCTable(
	op, (size_t)(oend - op), CTable_LitLength, LLFSELog, (SymbolEncodingType_e)stats.LLtype,
	countWorkspace, max, llCodeTable, nbSeq, LL_defaultNorm, LL_defaultNormLog, MaxLL,
	prevEntropy->litlengthCTable, sizeof(prevEntropy->litlengthCTable), entropyWorkspace,
	entropyWkspSize);
      if (ZSTD_isError(countSize)) {
	DEBUGLOG(3, "ZSTD_buildCTable for LitLens failed");
	stats.size = countSize;
	return stats;
      }
      if (stats.LLtype == set_compressed) stats.lastCountSize = countSize;
      op += countSize;
      assert(op <= oend);
    }
  }
  /* build CTable for Offsets */
  {
    unsigned	 max = MaxOff;
    size_t const mostFrequent = HIST_countFast_wksp(
      countWorkspace, &max, ofCodeTable, nbSeq, entropyWorkspace, entropyWkspSize); /* can't
										       fail */
    /* We can only use the basic table if max <= DefaultMaxOff, otherwise the offsets are too
     * large */
    ZSTD_DefaultPolicy_e const defaultPolicy = (max <= DefaultMaxOff) ? ZSTD_defaultAllowed :
									ZSTD_defaultDisallowed;
    DEBUGLOG(5, "Building OF table");
    nextEntropy->offcode_repeatMode = prevEntropy->offcode_repeatMode;
    stats.Offtype = ZSTD_selectEncodingType(
      &nextEntropy->offcode_repeatMode, countWorkspace, max, mostFrequent, nbSeq, OffFSELog,
      prevEntropy->offcodeCTable, OF_defaultNorm, OF_defaultNormLog, defaultPolicy, strategy);
    assert(
      !(stats.Offtype < set_compressed &&
	nextEntropy->offcode_repeatMode != FSE_repeat_none)); /* We don't copy tables */
    {
      size_t const countSize = ZSTD_buildCTable(
	op, (size_t)(oend - op), CTable_OffsetBits, OffFSELog,
	(SymbolEncodingType_e)stats.Offtype, countWorkspace, max, ofCodeTable, nbSeq,
	OF_defaultNorm, OF_defaultNormLog, DefaultMaxOff, prevEntropy->offcodeCTable,
	sizeof(prevEntropy->offcodeCTable), entropyWorkspace, entropyWkspSize);
      if (ZSTD_isError(countSize)) {
	DEBUGLOG(3, "ZSTD_buildCTable for Offsets failed");
	stats.size = countSize;
	return stats;
      }
      if (stats.Offtype == set_compressed) stats.lastCountSize = countSize;
      op += countSize;
      assert(op <= oend);
    }
  }
  /* build CTable for MatchLengths */
  {
    unsigned	 max = MaxML;
    size_t const mostFrequent = HIST_countFast_wksp(
      countWorkspace, &max, mlCodeTable, nbSeq, entropyWorkspace, entropyWkspSize); /* can't
										       fail */
    DEBUGLOG(5, "Building ML table (remaining space : %i)", (int)(oend - op));
    nextEntropy->matchlength_repeatMode = prevEntropy->matchlength_repeatMode;
    stats.MLtype = ZSTD_selectEncodingType(
      &nextEntropy->matchlength_repeatMode, countWorkspace, max, mostFrequent, nbSeq, MLFSELog,
      prevEntropy->matchlengthCTable, ML_defaultNorm, ML_defaultNormLog, ZSTD_defaultAllowed,
      strategy);
    assert(
      !(stats.MLtype < set_compressed &&
	nextEntropy->matchlength_repeatMode != FSE_repeat_none)); /* We don't copy tables */
    {
      size_t const countSize = ZSTD_buildCTable(
	op, (size_t)(oend - op), CTable_MatchLength, MLFSELog,
	(SymbolEncodingType_e)stats.MLtype, countWorkspace, max, mlCodeTable, nbSeq,
	ML_defaultNorm, ML_defaultNormLog, MaxML, prevEntropy->matchlengthCTable,
	sizeof(prevEntropy->matchlengthCTable), entropyWorkspace, entropyWkspSize);
      if (ZSTD_isError(countSize)) {
	DEBUGLOG(3, "ZSTD_buildCTable for MatchLengths failed");
	stats.size = countSize;
	return stats;
      }
      if (stats.MLtype == set_compressed) stats.lastCountSize = countSize;
      op += countSize;
      assert(op <= oend);
    }
  }
  stats.size = (size_t)(op - ostart);
  return stats;
}

/* entropyCompSeqStore_impl():
 * compresses both literals and sequences
 * Returns compressed size of block, or a zstd error.
 */
#define SUSPECT_INCOMP_LITERAL_RATIO 20
MEM_STATIC size_t entropyCompSeqStore_impl(
  void *dst, size_t dstCapacity, const void *literals, size_t litSize,
  const SeqStore_t *seqStorePtr, const ZSTD_entropyCTables_t *prevEntropy,
  ZSTD_entropyCTables_t *nextEntropy, const ZSTD_CCtx_params *cctxParams,
  void *entropyWorkspace, size_t entropyWkspSize, const int bmi2)
{
  ZSTD_strategy const strategy = cctxParams->cParams.strategy;
  unsigned	     *count = (unsigned *)entropyWorkspace;
  FSE_CTable	     *CTable_LitLength = nextEntropy->fse.litlengthCTable;
  FSE_CTable	     *CTable_OffsetBits = nextEntropy->fse.offcodeCTable;
  FSE_CTable	     *CTable_MatchLength = nextEntropy->fse.matchlengthCTable;
  const SeqDef *const sequences = seqStorePtr->sequencesStart;
  const size_t	      nbSeq = (size_t)(seqStorePtr->sequences - seqStorePtr->sequencesStart);
  const BYTE *const   ofCodeTable = seqStorePtr->ofCode;
  const BYTE *const   llCodeTable = seqStorePtr->llCode;
  const BYTE *const   mlCodeTable = seqStorePtr->mlCode;
  BYTE *const	      ostart = (BYTE *)dst;
  BYTE *const	      oend = ostart + dstCapacity;
  BYTE		     *op = ostart;
  size_t	      lastCountSize;
  int		      longOffsets = 0;

  entropyWorkspace = count + (MaxSeq + 1);
  entropyWkspSize -= (MaxSeq + 1) * sizeof(*count);

  DEBUGLOG(5, "entropyCompSeqStore_impl (nbSeq=%zu, dstCapacity=%zu)", nbSeq, dstCapacity);
  ZSTD_STATIC_ASSERT(HUF_WORKSPACE_SIZE >= (1 << MAX(MLFSELog, LLFSELog)));
  assert(entropyWkspSize >= HUF_WORKSPACE_SIZE);

  /* Compress literals */
  {
    size_t const numSequences = (size_t)(seqStorePtr->sequences - seqStorePtr->sequencesStart);
    /* Base suspicion of uncompressibility on ratio of literals to sequences */
    int const suspectUncompressible =
      (numSequences == 0) || (litSize / numSequences >= SUSPECT_INCOMP_LITERAL_RATIO);

    size_t const cSize = ZSTD_compressLiterals(
      op, dstCapacity, literals, litSize, entropyWorkspace, entropyWkspSize, &prevEntropy->huf,
      &nextEntropy->huf, cctxParams->cParams.strategy, ZSTD_litsCompIsDisabled(cctxParams),
      suspectUncompressible, bmi2);
    FORWARD_IF_ERROR(cSize, "ZSTD_compressLiterals failed");
    assert(cSize <= dstCapacity);
    op += cSize;
  }

  /* Sequences Header */
  RETURN_ERROR_IF(
    (oend - op) < 3 /*max nbSeq Size*/ + 1 /*seqHead*/, dstSize_tooSmall,
    "Can't fit seq hdr in output buf!");
  if (nbSeq < 128) {
    *op++ = (BYTE)nbSeq;
  } else if (nbSeq < LONGNBSEQ) {
    op[0] = (BYTE)((nbSeq >> 8) + 0x80);
    op[1] = (BYTE)nbSeq;
    op += 2;
  } else {
    op[0] = 0xFF;
    MEM_writeLE16(op + 1, (U16)(nbSeq - LONGNBSEQ));
    op += 3;
  }
  assert(op <= oend);
  if (nbSeq == 0) {
    /* Copy the old tables over as if we repeated them */
    ZSTD_memcpy(&nextEntropy->fse, &prevEntropy->fse, sizeof(prevEntropy->fse));
    return (size_t)(op - ostart);
  }
  {
    BYTE *const seqHead = op++;
    /* build stats for sequences */
    const ZSTD_symEncTypeStats_t stats = ZSTD_mkSeqsStats(
      seqStorePtr, nbSeq, &prevEntropy->fse, &nextEntropy->fse, op, oend, strategy, count,
      entropyWorkspace, entropyWkspSize);
    FORWARD_IF_ERROR(stats.size, "ZSTD_mkSeqsStats failed!");
    *seqHead = (BYTE)((stats.LLtype << 6) + (stats.Offtype << 4) + (stats.MLtype << 2));
    lastCountSize = stats.lastCountSize;
    op += stats.size;
    longOffsets = stats.longOffsets;
  }

  {
    size_t const bitstreamSize = ZSTD_encodeSequences(
      op, (size_t)(oend - op), CTable_MatchLength, mlCodeTable, CTable_OffsetBits, ofCodeTable,
      CTable_LitLength, llCodeTable, sequences, nbSeq, longOffsets, bmi2);
    FORWARD_IF_ERROR(bitstreamSize, "ZSTD_encodeSequences failed");
    op += bitstreamSize;
    assert(op <= oend);
    /* zstd versions <= 1.3.4 mistakenly report corruption when
     * FSE_readNCount() receives a buffer < 4 bytes.
     * Fixed by https://github.com/facebook/zstd/pull/1146.
     * This can happen when the last set_compressed table present is 2
     * bytes and the bitstream is only one byte.
     * In this exceedingly rare case, we will simply emit an uncompressed
     * block, since it isn't worth optimizing.
     */
    if (lastCountSize && (lastCountSize + bitstreamSize) < 4) {
      /* lastCountSize >= 2 && bitstreamSize > 0 ==> lastCountSize == 3 */
      assert(lastCountSize + bitstreamSize == 3);
      DEBUGLOG(
	5,
	"Avoiding bug in zstd decoder in versions <= 1.3.4 by "
	"emitting an uncompressed block.");
      return 0;
    }
  }

  DEBUGLOG(5, "compressed block size : %u", (unsigned)(op - ostart));
  return (size_t)(op - ostart);
}

static size_t ZSTD_entCompSeqs_extLitBuf(
  void *dst, size_t dstCapacity, const void *literals, size_t litSize, size_t blockSize,
  const SeqStore_t *seqStorePtr, const ZSTD_entropyCTables_t *prevEntropy,
  ZSTD_entropyCTables_t *nextEntropy, const ZSTD_CCtx_params *cctxParams,
  void *entropyWorkspace, size_t entropyWkspSize, int bmi2)
{
  size_t const cSize = entropyCompSeqStore_impl(
    dst, dstCapacity, literals, litSize, seqStorePtr, prevEntropy, nextEntropy, cctxParams,
    entropyWorkspace, entropyWkspSize, bmi2);
  if (cSize == 0) return 0;
  /* When srcSize <= dstCapacity, there is enough space to write a raw uncompressed block.
   * Since we ran out of space, block must be not compressible, so fall back to raw uncompressed
   * block.
   */
  if ((cSize == ERROR(dstSize_tooSmall)) & (blockSize <= dstCapacity)) {
    DEBUGLOG(
      4, "not enough dstCapacity (%zu) for entropyCompSeqStore_impl()=> do not compress block",
      dstCapacity);
    return 0; /* block not compressed */
  }
  FORWARD_IF_ERROR(cSize, "entropyCompSeqStore_impl failed");

  /* Check compressibility */
  {
    size_t const maxCSize = blockSize - ZSTD_minGain(blockSize, cctxParams->cParams.strategy);
    if (cSize >= maxCSize) return 0; /* block not compressed */
  }
  DEBUGLOG(5, "ZSTD_entropyCompressSeqStore() cSize: %zu", cSize);
  /* libzstd decoder before  > v1.5.4 is not compatible with compressed blocks of size
   * ZSTD_BLOCKSIZE_MAX exactly. This restriction is indirectly already fulfilled by respecting
   * ZSTD_minGain() condition above.
   */
  assert(cSize < ZSTD_BLOCKSIZE_MAX);
  return cSize;
}

static size_t ZSTD_entropyCompressSeqStore(
  const SeqStore_t *seqStorePtr, const ZSTD_entropyCTables_t *prevEntropy,
  ZSTD_entropyCTables_t *nextEntropy, const ZSTD_CCtx_params *cctxParams, void *dst,
  size_t dstCapacity, size_t srcSize, void *entropyWorkspace, size_t entropyWkspSize, int bmi2)
{
  return ZSTD_entCompSeqs_extLitBuf(
    dst, dstCapacity, seqStorePtr->litStart, (size_t)(seqStorePtr->lit - seqStorePtr->litStart),
    srcSize, seqStorePtr, prevEntropy, nextEntropy, cctxParams, entropyWorkspace,
    entropyWkspSize, bmi2);
}

static void
ZSTD_storeLastLiterals(SeqStore_t *seqStorePtr, const BYTE *anchor, size_t lastLLSize)
{
  ZSTD_memcpy(seqStorePtr->lit, anchor, lastLLSize);
  seqStorePtr->lit += lastLLSize;
}

void ZSTD_resetSeqStore(SeqStore_t *ssPtr)
{
  ssPtr->lit = ssPtr->litStart;
  ssPtr->sequences = ssPtr->sequencesStart;
  ssPtr->longLengthType = ZSTD_llt_none;
}

/* postProcessSeqProdResult() :
 * Validates and post-processes sequences obtained through the external matchfinder API:
 *   - Checks whether nbExternalSeqs represents an error condition.
 *   - Appends a block delimiter to outSeqs if one is not already present.
 *     See zstd.h for context regarding block delimiters.
 * Returns the number of sequences after post-processing, or an error code. */
static size_t postProcessSeqProdResult(
  ZSTD_Sequence *outSeqs, size_t nbExternalSeqs, size_t outSeqsCapacity, size_t srcSize)
{
  RETURN_ERROR_IF(
    nbExternalSeqs > outSeqsCapacity, seqProd_failed,
    "External sequence producer returned error code %lu", (unsigned long)nbExternalSeqs);

  RETURN_ERROR_IF(
    nbExternalSeqs == 0 && srcSize > 0, seqProd_failed,
    "Got zero sequences from external sequence producer for a non-empty src buffer!");

  if (srcSize == 0) {
    ZSTD_memset(&outSeqs[0], 0, sizeof(ZSTD_Sequence));
    return 1;
  }

  {
    ZSTD_Sequence const lastSeq = outSeqs[nbExternalSeqs - 1];

    /* We can return early if lastSeq is already a block delimiter. */
    if (lastSeq.offset == 0 && lastSeq.matchLength == 0) { return nbExternalSeqs; }

    /* This error condition is only possible if the external matchfinder
     * produced an invalid parse, by definition of ZSTD_sequenceBound(). */
    RETURN_ERROR_IF(
      nbExternalSeqs == outSeqsCapacity, seqProd_failed,
      "nbExternalSeqs == outSeqsCapacity but lastSeq is not a block delimiter!");

    /* lastSeq is not a block delimiter, so we need to append one. */
    ZSTD_memset(&outSeqs[nbExternalSeqs], 0, sizeof(ZSTD_Sequence));
    return nbExternalSeqs + 1;
  }
}

/* ZSTD_fastSequenceLengthSum() :
 * Returns sum(litLen) + sum(matchLen) + lastLits for *seqBuf*.
 * Similar to another function in zstd_compress.c (determine_blockSize),
 * except it doesn't check for a block delimiter to end summation.
 * Removing the early exit allows the compiler to auto-vectorize
 * (https://godbolt.org/z/cY1cajz9P). This function can be deleted and replaced by
 * determine_blockSize after we resolve issue #3456. */
static size_t ZSTD_fastSequenceLengthSum(ZSTD_Sequence const *seqBuf, size_t seqBufSize)
{
  size_t matchLenSum, litLenSum, i;
  matchLenSum = 0;
  litLenSum = 0;
  for (i = 0; i < seqBufSize; i++) {
    litLenSum += seqBuf[i].litLength;
    matchLenSum += seqBuf[i].matchLength;
  }
  return litLenSum + matchLenSum;
}

/**
 * Function to validate sequences produced by a block compressor.
 */
static void
ZSTD_validateSeqStore(const SeqStore_t *seqStore, const ZSTD_compressionParameters *cParams)
{
#if DEBUGLEVEL >= 1
  const SeqDef	     *seq = seqStore->sequencesStart;
  const SeqDef *const seqEnd = seqStore->sequences;
  size_t const	      matchLenLowerBound = cParams->minMatch == 3 ? 3 : 4;
  for (; seq < seqEnd; ++seq) {
    const ZSTD_SequenceLength seqLength = ZSTD_getSequenceLength(seqStore, seq);
    assert(seqLength.matchLength >= matchLenLowerBound);
    (void)seqLength;
    (void)matchLenLowerBound;
  }
#else
  (void)seqStore;
  (void)cParams;
#endif
}

static size_t transferSeqs_wBlockDelim(
  ZSTD_CCtx *cctx, ZSTD_SequencePosition *seqPos, const ZSTD_Sequence *const inSeqs,
  size_t inSeqsSize, const void *src, size_t blockSize, ZSTD_ParamSwitch_e externalRepSearch);

typedef enum { ZSTDbss_compress, ZSTDbss_noCompress } ZSTD_BuildSeqStore_e;

static size_t ZSTD_buildSeqStore(ZSTD_CCtx *zc, const void *src, size_t srcSize)
{
  ZSTD_MatchState_t *const ms = &zc->blockState.matchState;
  DEBUGLOG(5, "ZSTD_buildSeqStore (srcSize=%zu)", srcSize);
  assert(srcSize <= ZSTD_BLOCKSIZE_MAX);
  /* Assert that we have correctly flushed the ctx params into the ms's copy */
  ZSTD_assertEqualCParams(zc->appliedParams.cParams, ms->cParams);
  /* TODO: See 3090. We reduced MIN_CBLOCK_SIZE from 3 to 2 so to compensate we are adding
   * additional 1. We need to revisit and change this logic to be more consistent */
  if (srcSize < MIN_CBLOCK_SIZE + ZSTD_blockHeaderSize + 1 + 1) {
    return ZSTDbss_noCompress; /* don't even attempt compression below a certain srcSize */
  }
  ZSTD_resetSeqStore(&(zc->seqStore));
  /* limited update after a very long match */
  {
    const BYTE *const base = ms->window.base;
    const BYTE *const istart = (const BYTE *)src;
    const U32	      curr = (U32)(istart - base);
    if (sizeof(ptrdiff_t) == 8)
      assert(istart - base < (ptrdiff_t)(U32)(-1)); /* ensure no overflow */
    if (curr > ms->nextToUpdate + 384)
      ms->nextToUpdate = curr - MIN(192, (U32)(curr - ms->nextToUpdate - 384));
  }

  ZSTD_memcpy(
    zc->blockState.nextCBlock->rep, zc->blockState.prevCBlock->rep,
    sizeof(zc->blockState.nextCBlock->rep));
  size_t const lastLLSize =
    ZSTD_COMPBLOCK_DFAST(ms, &zc->seqStore, zc->blockState.nextCBlock->rep, src, srcSize);
  ZSTD_storeLastLiterals(&zc->seqStore, (const BYTE *)src + srcSize - lastLLSize, lastLLSize);
  ZSTD_validateSeqStore(&zc->seqStore, &zc->appliedParams.cParams);
  return ZSTDbss_compress;
}

static size_t ZSTD_copyBlockSequences(
  SeqCollector *seqCollector, const SeqStore_t *seqStore, const U32 prevRepcodes[ZSTD_REP_NUM])
{
  const SeqDef *inSeqs = seqStore->sequencesStart;
  const size_t	nbInSequences = (size_t)(seqStore->sequences - inSeqs);
  const size_t	nbInLiterals = (size_t)(seqStore->lit - seqStore->litStart);

  ZSTD_Sequence *outSeqs = seqCollector->seqIndex == 0 ?
    seqCollector->seqStart :
    seqCollector->seqStart + seqCollector->seqIndex;
  const size_t	 nbOutSequences = nbInSequences + 1;
  size_t	 nbOutLiterals = 0;
  Repcodes_t	 repcodes;
  size_t	 i;

  /* Bounds check that we have enough space for every input sequence
   * and the block delimiter
   */
  assert(seqCollector->seqIndex <= seqCollector->maxSequences);
  RETURN_ERROR_IF(
    nbOutSequences > (size_t)(seqCollector->maxSequences - seqCollector->seqIndex),
    dstSize_tooSmall, "Not enough space to copy sequences");

  ZSTD_memcpy(&repcodes, prevRepcodes, sizeof(repcodes));
  for (i = 0; i < nbInSequences; ++i) {
    U32 rawOffset;
    outSeqs[i].litLength = inSeqs[i].litLength;
    outSeqs[i].matchLength = inSeqs[i].mlBase + MINMATCH;
    outSeqs[i].rep = 0;

    /* Handle the possible single length >= 64K
     * There can only be one because we add MINMATCH to every match length,
     * and blocks are at most 128K.
     */
    if (i == seqStore->longLengthPos) {
      if (seqStore->longLengthType == ZSTD_llt_literalLength) {
	outSeqs[i].litLength += 0x10000;
      } else if (seqStore->longLengthType == ZSTD_llt_matchLength) {
	outSeqs[i].matchLength += 0x10000;
      }
    }

    /* Determine the raw offset given the offBase, which may be a repcode. */
    if (OFFBASE_IS_REPCODE(inSeqs[i].offBase)) {
      const U32 repcode = OFFBASE_TO_REPCODE(inSeqs[i].offBase);
      assert(repcode > 0);
      outSeqs[i].rep = repcode;
      if (outSeqs[i].litLength != 0) {
	rawOffset = repcodes.rep[repcode - 1];
      } else {
	if (repcode == 3) {
	  assert(repcodes.rep[0] > 1);
	  rawOffset = repcodes.rep[0] - 1;
	} else {
	  rawOffset = repcodes.rep[repcode];
	}
      }
    } else {
      rawOffset = OFFBASE_TO_OFFSET(inSeqs[i].offBase);
    }
    outSeqs[i].offset = rawOffset;

    /* Update repcode history for the sequence */
    ZSTD_updateRep(repcodes.rep, inSeqs[i].offBase, inSeqs[i].litLength == 0);

    nbOutLiterals += outSeqs[i].litLength;
  }
  /* Insert last literals (if any exist) in the block as a sequence with ml == off == 0.
   * If there are no last literals, then we'll emit (of: 0, ml: 0, ll: 0), which is a marker
   * for the block boundary, according to the API.
   */
  assert(nbInLiterals >= nbOutLiterals);
  {
    const size_t lastLLSize = nbInLiterals - nbOutLiterals;
    outSeqs[nbInSequences].litLength = (U32)lastLLSize;
    outSeqs[nbInSequences].matchLength = 0;
    outSeqs[nbInSequences].offset = 0;
    assert(nbOutSequences == nbInSequences + 1);
  }
  seqCollector->seqIndex += nbOutSequences;
  assert(seqCollector->seqIndex <= seqCollector->maxSequences);

  return 0;
}

size_t ZSTD_sequenceBound(size_t srcSize)
{
  const size_t maxNbSeq = (srcSize / ZSTD_MINMATCH_MIN) + 1;
  const size_t maxNbDelims = (srcSize / ZSTD_BLOCKSIZE_MAX_MIN) + 1;
  return maxNbSeq + maxNbDelims;
}

/* Unrolled loop to read four size_ts of input at a time. Returns 1 if is RLE, 0 if not. */
static int ZSTD_isRLE(const BYTE *src, size_t length)
{
  const BYTE  *ip = src;
  const BYTE   value = ip[0];
  const size_t valueST = (size_t)((U64)value * 0x0101010101010101ULL);
  const size_t unrollSize = sizeof(size_t) * 4;
  const size_t unrollMask = unrollSize - 1;
  const size_t prefixLength = length & unrollMask;
  size_t       i;
  if (length == 1) return 1;
  /* Check if prefix is RLE first before using unrolled loop */
  if (prefixLength && ZSTD_count(ip + 1, ip, ip + prefixLength) != prefixLength - 1) {
    return 0;
  }
  for (i = prefixLength; i != length; i += unrollSize) {
    size_t u;
    for (u = 0; u < unrollSize; u += sizeof(size_t)) {
      if (MEM_readST(ip + i + u) != valueST) { return 0; }
    }
  }
  return 1;
}

/* Returns true if the given block may be RLE.
 * This is just a heuristic based on the compressibility.
 * It may return both false positives and false negatives.
 */
static int ZSTD_maybeRLE(SeqStore_t const *seqStore)
{
  size_t const nbSeqs = (size_t)(seqStore->sequences - seqStore->sequencesStart);
  size_t const nbLits = (size_t)(seqStore->lit - seqStore->litStart);

  return nbSeqs < 4 && nbLits < 10;
}

static void ZSTD_commitBlockState(ZSTD_blockState_t *const bs)
{
  ZSTD_compressedBlockState_t *const tmp = bs->prevCBlock;
  bs->prevCBlock = bs->nextCBlock;
  bs->nextCBlock = tmp;
}

/* Writes the block header */
static void writeBlockHeader(void *op, size_t cSize, size_t blockSize, U32 lastBlock)
{
  U32 const cBlockHeader = cSize == 1 ?
    lastBlock + (((U32)bt_rle) << 1) + (U32)(blockSize << 3) :
    lastBlock + (((U32)bt_compressed) << 1) + (U32)(cSize << 3);
  MEM_writeLE24(op, cBlockHeader);
  DEBUGLOG(
    5, "writeBlockHeader: cSize: %zu blockSize: %zu lastBlock: %u", cSize, blockSize,
    lastBlock);
}

/** ZSTD_mkBlockEntStats_lits() :
 *  Builds entropy for the literals.
 *  Stores literals block type (raw, rle, compressed, repeat) and
 *  huffman description table to hufMetadata.
 *  Requires ENTROPY_WORKSPACE_SIZE workspace
 * @return : size of huffman description table, or an error code
 */
static size_t ZSTD_mkBlockEntStats_lits(
  void *const src, size_t srcSize, const ZSTD_hufCTables_t *prevHuf, ZSTD_hufCTables_t *nextHuf,
  ZSTD_hufCTablesMetadata_t *hufMetadata, const int litsCompIsDisabled, void *workspace,
  size_t wkspSize, int hufFlags)
{
  BYTE *const	  wkspStart = (BYTE *)workspace;
  BYTE *const	  wkspEnd = wkspStart + wkspSize;
  BYTE *const	  countWkspStart = wkspStart;
  unsigned *const countWksp = (unsigned *)workspace;
  const size_t	  countWkspSize = (HUF_SYMBOLVALUE_MAX + 1) * sizeof(unsigned);
  BYTE *const	  nodeWksp = countWkspStart + countWkspSize;
  const size_t	  nodeWkspSize = (size_t)(wkspEnd - nodeWksp);
  unsigned	  maxSymbolValue = HUF_SYMBOLVALUE_MAX;
  unsigned	  huffLog = LitHufLog;
  HUF_repeat	  repeat = prevHuf->repeatMode;
  DEBUGLOG(5, "ZSTD_mkBlockEntStats_lits (srcSize=%zu)", srcSize);

  /* Prepare nextEntropy assuming reusing the existing table */
  ZSTD_memcpy(nextHuf, prevHuf, sizeof(*prevHuf));

  if (litsCompIsDisabled) {
    DEBUGLOG(5, "set_basic - disabled");
    hufMetadata->hType = set_basic;
    return 0;
  }

  /* small ? don't even attempt compression (speed opt) */
#ifndef COMPRESS_LITERALS_SIZE_MIN
#define COMPRESS_LITERALS_SIZE_MIN 63 /* heuristic */
#endif
  {
    size_t const minLitSize =
      (prevHuf->repeatMode == HUF_repeat_valid) ? 6 : COMPRESS_LITERALS_SIZE_MIN;
    if (srcSize <= minLitSize) {
      DEBUGLOG(5, "set_basic - too small");
      hufMetadata->hType = set_basic;
      return 0;
    }
  }

  /* Scan input and build symbol stats */
  {
    size_t const largest = HIST_count_wksp(
      countWksp, &maxSymbolValue, (const BYTE *)src, srcSize, workspace, wkspSize);
    FORWARD_IF_ERROR(largest, "HIST_count_wksp failed");
    if (largest == srcSize) {
      /* only one literal symbol */
      DEBUGLOG(5, "set_rle");
      hufMetadata->hType = set_rle;
      return 0;
    }
    if (largest <= (srcSize >> 7) + 4) {
      /* heuristic: likely not compressible */
      DEBUGLOG(5, "set_basic - no gain");
      hufMetadata->hType = set_basic;
      return 0;
    }
  }

  /* Validate the previous Huffman table */
  if (repeat == HUF_repeat_check &&
    !HUF_validateCTable((HUF_CElt const *)prevHuf->CTable, countWksp, maxSymbolValue)) {
    repeat = HUF_repeat_none;
  }

  /* Build Huffman Tree */
  ZSTD_memset(nextHuf->CTable, 0, sizeof(nextHuf->CTable));
  huffLog = HUF_optimalTableLog(
    huffLog, srcSize, maxSymbolValue, nodeWksp, nodeWkspSize, nextHuf->CTable, countWksp,
    hufFlags);
  assert(huffLog <= LitHufLog);
  {
    size_t const maxBits = HUF_buildCTable_wksp(
      (HUF_CElt *)nextHuf->CTable, countWksp, maxSymbolValue, huffLog, nodeWksp, nodeWkspSize);
    FORWARD_IF_ERROR(maxBits, "HUF_buildCTable_wksp");
    huffLog = (U32)maxBits;
  }
  { /* Build and write the CTable */
    size_t const newCSize =
      HUF_estimateCompressedSize((HUF_CElt *)nextHuf->CTable, countWksp, maxSymbolValue);
    size_t const hSize = HUF_writeCTable_wksp(
      hufMetadata->hufDesBuffer, sizeof(hufMetadata->hufDesBuffer), (HUF_CElt *)nextHuf->CTable,
      maxSymbolValue, huffLog, nodeWksp, nodeWkspSize);
    /* Check against repeating the previous CTable */
    if (repeat != HUF_repeat_none) {
      size_t const oldCSize = HUF_estimateCompressedSize(
	(HUF_CElt const *)prevHuf->CTable, countWksp, maxSymbolValue);
      if (oldCSize < srcSize && (oldCSize <= hSize + newCSize || hSize + 12 >= srcSize)) {
	DEBUGLOG(5, "set_repeat - smaller");
	ZSTD_memcpy(nextHuf, prevHuf, sizeof(*prevHuf));
	hufMetadata->hType = set_repeat;
	return 0;
      }
    }
    if (newCSize + hSize >= srcSize) {
      DEBUGLOG(5, "set_basic - no gains");
      ZSTD_memcpy(nextHuf, prevHuf, sizeof(*prevHuf));
      hufMetadata->hType = set_basic;
      return 0;
    }
    DEBUGLOG(5, "set_compressed (hSize=%u)", (U32)hSize);
    hufMetadata->hType = set_compressed;
    nextHuf->repeatMode = HUF_repeat_check;
    return hSize;
  }
}

/* ZSTD_mkDummySeqsStats():
 * Returns a ZSTD_symEncTypeStats_t with all encoding types as set_basic,
 * and updates nextEntropy to the appropriate repeatMode.
 */
static ZSTD_symEncTypeStats_t ZSTD_mkDummySeqsStats(ZSTD_fseCTables_t *nextEntropy)
{
  ZSTD_symEncTypeStats_t stats = {set_basic, set_basic, set_basic, 0, 0, 0};
  nextEntropy->litlength_repeatMode = FSE_repeat_none;
  nextEntropy->offcode_repeatMode = FSE_repeat_none;
  nextEntropy->matchlength_repeatMode = FSE_repeat_none;
  return stats;
}

/** ZSTD_mkBlockEntStats_seqs() :
 *  Builds entropy for the sequences.
 *  Stores symbol compression modes and fse table to fseMetadata.
 *  Requires ENTROPY_WORKSPACE_SIZE wksp.
 * @return : size of fse tables or error code */
static size_t ZSTD_mkBlockEntStats_seqs(
  const SeqStore_t *seqStorePtr, const ZSTD_fseCTables_t *prevEntropy,
  ZSTD_fseCTables_t *nextEntropy, const ZSTD_CCtx_params *cctxParams,
  ZSTD_fseCTablesMetadata_t *fseMetadata, void *workspace, size_t wkspSize)
{
  ZSTD_strategy const strategy = cctxParams->cParams.strategy;
  size_t const	      nbSeq = (size_t)(seqStorePtr->sequences - seqStorePtr->sequencesStart);
  BYTE *const	      ostart = fseMetadata->fseTablesBuffer;
  BYTE *const	      oend = ostart + sizeof(fseMetadata->fseTablesBuffer);
  BYTE		     *op = ostart;
  unsigned	     *countWorkspace = (unsigned *)workspace;
  unsigned	     *entropyWorkspace = countWorkspace + (MaxSeq + 1);
  size_t	      entropyWorkspaceSize = wkspSize - (MaxSeq + 1) * sizeof(*countWorkspace);
  ZSTD_symEncTypeStats_t stats;

  DEBUGLOG(5, "ZSTD_mkBlockEntStats_seqs (nbSeq=%zu)", nbSeq);
  stats = nbSeq != 0 ? ZSTD_mkSeqsStats(
			 seqStorePtr, nbSeq, prevEntropy, nextEntropy, op, oend, strategy,
			 countWorkspace, entropyWorkspace, entropyWorkspaceSize) :
		       ZSTD_mkDummySeqsStats(nextEntropy);
  FORWARD_IF_ERROR(stats.size, "ZSTD_mkSeqsStats failed!");
  fseMetadata->llType = (SymbolEncodingType_e)stats.LLtype;
  fseMetadata->ofType = (SymbolEncodingType_e)stats.Offtype;
  fseMetadata->mlType = (SymbolEncodingType_e)stats.MLtype;
  fseMetadata->lastCountSize = stats.lastCountSize;
  return stats.size;
}

/** ZSTD_buildBlockEntropyStats() :
 *  Builds entropy for the block.
 *  Requires workspace size ENTROPY_WORKSPACE_SIZE
 * @return : 0 on success, or an error code
 *  Note : also employed in superblock
 */
size_t ZSTD_buildBlockEntropyStats(
  const SeqStore_t *seqStorePtr, const ZSTD_entropyCTables_t *prevEntropy,
  ZSTD_entropyCTables_t *nextEntropy, const ZSTD_CCtx_params *cctxParams,
  ZSTD_entropyCTablesMeta_t *entropyMetadata, void *workspace, size_t wkspSize)
{
  size_t const litSize = (size_t)(seqStorePtr->lit - seqStorePtr->litStart);
  int const    huf_useOptDepth = (cctxParams->cParams.strategy >= HUF_OPTIMAL_DEPTH_THRESHOLD);
  int const    hufFlags = huf_useOptDepth ? HUF_flags_optimalDepth : 0;

  entropyMetadata->hufMetadata.hufDesSize = ZSTD_mkBlockEntStats_lits(
    seqStorePtr->litStart, litSize, &prevEntropy->huf, &nextEntropy->huf,
    &entropyMetadata->hufMetadata, ZSTD_litsCompIsDisabled(cctxParams), workspace, wkspSize,
    hufFlags);

  FORWARD_IF_ERROR(entropyMetadata->hufMetadata.hufDesSize, "ZSTD_mkBlockEntStats_lits failed");
  entropyMetadata->fseMetadata.fseTablesSize = ZSTD_mkBlockEntStats_seqs(
    seqStorePtr, &prevEntropy->fse, &nextEntropy->fse, cctxParams,
    &entropyMetadata->fseMetadata, workspace, wkspSize);
  FORWARD_IF_ERROR(
    entropyMetadata->fseMetadata.fseTablesSize, "ZSTD_mkBlockEntStats_seqs failed");
  return 0;
}

/* Returns the size estimate for the literals section (header + content) of a block */
static size_t ZSTD_estBlockSize_lit(
  const BYTE *literals, size_t litSize, const ZSTD_hufCTables_t *huf,
  const ZSTD_hufCTablesMetadata_t *hufMetadata, void *workspace, size_t wkspSize,
  int writeEntropy)
{
  unsigned *const countWksp = (unsigned *)workspace;
  unsigned	  maxSymbolValue = HUF_SYMBOLVALUE_MAX;
  size_t	  literalSectionHeaderSize = 3 + (litSize >= 1 KB) + (litSize >= 16 KB);
  U32		  singleStream = litSize < 256;

  if (hufMetadata->hType == set_basic)
    return litSize;
  else if (hufMetadata->hType == set_rle)
    return 1;
  else if (hufMetadata->hType == set_compressed || hufMetadata->hType == set_repeat) {
    size_t const largest = HIST_count_wksp(
      countWksp, &maxSymbolValue, (const BYTE *)literals, litSize, workspace, wkspSize);
    if (ZSTD_isError(largest)) return litSize;
    {
      size_t cLitSizeEstimate =
	HUF_estimateCompressedSize((const HUF_CElt *)huf->CTable, countWksp, maxSymbolValue);
      if (writeEntropy) cLitSizeEstimate += hufMetadata->hufDesSize;
      if (!singleStream)
	cLitSizeEstimate += 6; /* multi-stream huffman uses 6-byte jump table */
      return cLitSizeEstimate + literalSectionHeaderSize;
    }
  }
  assert(0); /* impossible */
  return 0;
}

/* Returns the size estimate for the FSE-compressed symbols (of, ml, ll) of a block */
static size_t ZSTD_estBlockSize_symType(
  SymbolEncodingType_e type, const BYTE *codeTable, size_t nbSeq, unsigned maxCode,
  const FSE_CTable *fseCTable, const U8 *additionalBits, short const *defaultNorm,
  U32 defaultNormLog, U32 defaultMax, void *workspace, size_t wkspSize)
{
  unsigned *const   countWksp = (unsigned *)workspace;
  const BYTE	   *ctp = codeTable;
  const BYTE *const ctStart = ctp;
  const BYTE *const ctEnd = ctStart + nbSeq;
  size_t	    cSymTypeSizeEstimateInBits = 0;
  unsigned	    max = maxCode;

  HIST_countFast_wksp(countWksp, &max, codeTable, nbSeq, workspace, wkspSize); /* can't fail */
  if (type == set_basic) {
    /* We selected this encoding type, so it must be valid. */
    assert(max <= defaultMax);
    (void)defaultMax;
    cSymTypeSizeEstimateInBits =
      ZSTD_crossEntropyCost(defaultNorm, defaultNormLog, countWksp, max);
  } else if (type == set_rle) {
    cSymTypeSizeEstimateInBits = 0;
  } else if (type == set_compressed || type == set_repeat) {
    cSymTypeSizeEstimateInBits = ZSTD_fseBitCost(fseCTable, countWksp, max);
  }
  if (ZSTD_isError(cSymTypeSizeEstimateInBits)) { return nbSeq * 10; }
  while (ctp < ctEnd) {
    if (additionalBits)
      cSymTypeSizeEstimateInBits += additionalBits[*ctp];
    else
      cSymTypeSizeEstimateInBits += *ctp; /* for offset, offset code is also the number of
					     additional bits */
    ctp++;
  }
  return cSymTypeSizeEstimateInBits >> 3;
}

/* Returns the size estimate for the sequences section (header + content) of a block */
static size_t ZSTD_estBlockSize_seqs(
  const BYTE *ofCodeTable, const BYTE *llCodeTable, const BYTE *mlCodeTable, size_t nbSeq,
  const ZSTD_fseCTables_t *fseTables, const ZSTD_fseCTablesMetadata_t *fseMetadata,
  void *workspace, size_t wkspSize, int writeEntropy)
{
  size_t sequencesSectionHeaderSize =
    1 /* seqHead */ + 1 /* min seqSize size */ + (nbSeq >= 128) + (nbSeq >= LONGNBSEQ);
  size_t cSeqSizeEstimate = 0;
  cSeqSizeEstimate += ZSTD_estBlockSize_symType(
    fseMetadata->ofType, ofCodeTable, nbSeq, MaxOff, fseTables->offcodeCTable, NULL,
    OF_defaultNorm, OF_defaultNormLog, DefaultMaxOff, workspace, wkspSize);
  cSeqSizeEstimate += ZSTD_estBlockSize_symType(
    fseMetadata->llType, llCodeTable, nbSeq, MaxLL, fseTables->litlengthCTable, LL_bits,
    LL_defaultNorm, LL_defaultNormLog, MaxLL, workspace, wkspSize);
  cSeqSizeEstimate += ZSTD_estBlockSize_symType(
    fseMetadata->mlType, mlCodeTable, nbSeq, MaxML, fseTables->matchlengthCTable, ML_bits,
    ML_defaultNorm, ML_defaultNormLog, MaxML, workspace, wkspSize);
  if (writeEntropy) cSeqSizeEstimate += fseMetadata->fseTablesSize;
  return cSeqSizeEstimate + sequencesSectionHeaderSize;
}

/* Returns the size estimate for a given stream of literals, of, ll, ml */
static size_t ZSTD_estimateBlockSize(
  const BYTE *literals, size_t litSize, const BYTE *ofCodeTable, const BYTE *llCodeTable,
  const BYTE *mlCodeTable, size_t nbSeq, const ZSTD_entropyCTables_t *entropy,
  const ZSTD_entropyCTablesMeta_t *entropyMetadata, void *workspace, size_t wkspSize,
  int writeLitEntropy, int writeSeqEntropy)
{
  size_t const literalsSize = ZSTD_estBlockSize_lit(
    literals, litSize, &entropy->huf, &entropyMetadata->hufMetadata, workspace, wkspSize,
    writeLitEntropy);
  size_t const seqSize = ZSTD_estBlockSize_seqs(
    ofCodeTable, llCodeTable, mlCodeTable, nbSeq, &entropy->fse, &entropyMetadata->fseMetadata,
    workspace, wkspSize, writeSeqEntropy);
  return seqSize + literalsSize + ZSTD_blockHeaderSize;
}

/* Builds entropy statistics and uses them for blocksize estimation.
 *
 * @return: estimated compressed size of the seqStore, or a zstd error.
 */
static size_t ZSTD_estEntSubBlockSize(SeqStore_t *seqStore, ZSTD_CCtx *zc)
{
  ZSTD_entropyCTablesMeta_t *const entropyMetadata = &zc->blockSplitCtx.entropyMetadata;
  DEBUGLOG(6, "ZSTD_estEntSubBlockSize()");
  FORWARD_IF_ERROR(
    ZSTD_buildBlockEntropyStats(
      seqStore, &zc->blockState.prevCBlock->entropy, &zc->blockState.nextCBlock->entropy,
      &zc->appliedParams, entropyMetadata, zc->tmpWorkspace, zc->tmpWkspSize),
    "");
  return ZSTD_estimateBlockSize(
    seqStore->litStart, (size_t)(seqStore->lit - seqStore->litStart), seqStore->ofCode,
    seqStore->llCode, seqStore->mlCode,
    (size_t)(seqStore->sequences - seqStore->sequencesStart),
    &zc->blockState.nextCBlock->entropy, entropyMetadata, zc->tmpWorkspace, zc->tmpWkspSize,
    (int)(entropyMetadata->hufMetadata.hType == set_compressed), 1);
}

/* Returns literals bytes represented in a seqStore */
static size_t ZSTD_countSeqStoreLitsBytes(const SeqStore_t *const seqStore)
{
  size_t       literalsBytes = 0;
  size_t const nbSeqs = (size_t)(seqStore->sequences - seqStore->sequencesStart);
  size_t       i;
  for (i = 0; i < nbSeqs; ++i) {
    SeqDef const seq = seqStore->sequencesStart[i];
    literalsBytes += seq.litLength;
    if (i == seqStore->longLengthPos && seqStore->longLengthType == ZSTD_llt_literalLength) {
      literalsBytes += 0x10000;
    }
  }
  return literalsBytes;
}

/* Returns match bytes represented in a seqStore */
static size_t ZSTD_countSeqStoreMatchBytes(const SeqStore_t *const seqStore)
{
  size_t       matchBytes = 0;
  size_t const nbSeqs = (size_t)(seqStore->sequences - seqStore->sequencesStart);
  size_t       i;
  for (i = 0; i < nbSeqs; ++i) {
    SeqDef seq = seqStore->sequencesStart[i];
    matchBytes += seq.mlBase + MINMATCH;
    if (i == seqStore->longLengthPos && seqStore->longLengthType == ZSTD_llt_matchLength) {
      matchBytes += 0x10000;
    }
  }
  return matchBytes;
}

/* Derives the seqStore that is a chunk of the originalSeqStore from [startIdx, endIdx).
 * Stores the result in resultSeqStore.
 */
static void ZSTD_deriveSeqStoreChunk(
  SeqStore_t *resultSeqStore, const SeqStore_t *originalSeqStore, size_t startIdx,
  size_t endIdx)
{
  *resultSeqStore = *originalSeqStore;
  if (startIdx > 0) {
    resultSeqStore->sequences = originalSeqStore->sequencesStart + startIdx;
    resultSeqStore->litStart += ZSTD_countSeqStoreLitsBytes(resultSeqStore);
  }

  /* Move longLengthPos into the correct position if necessary */
  if (originalSeqStore->longLengthType != ZSTD_llt_none) {
    if (
      originalSeqStore->longLengthPos < startIdx || originalSeqStore->longLengthPos > endIdx) {
      resultSeqStore->longLengthType = ZSTD_llt_none;
    } else {
      resultSeqStore->longLengthPos -= (U32)startIdx;
    }
  }
  resultSeqStore->sequencesStart = originalSeqStore->sequencesStart + startIdx;
  resultSeqStore->sequences = originalSeqStore->sequencesStart + endIdx;
  if (endIdx == (size_t)(originalSeqStore->sequences - originalSeqStore->sequencesStart)) {
    /* This accounts for possible last literals if the derived chunk reaches the end of the
     * block */
    assert(resultSeqStore->lit == originalSeqStore->lit);
  } else {
    size_t const literalsBytes = ZSTD_countSeqStoreLitsBytes(resultSeqStore);
    resultSeqStore->lit = resultSeqStore->litStart + literalsBytes;
  }
  resultSeqStore->llCode += startIdx;
  resultSeqStore->mlCode += startIdx;
  resultSeqStore->ofCode += startIdx;
}

/**
 * Returns the raw offset represented by the combination of offBase, ll0, and repcode history.
 * offBase must represent a repcode in the numeric representation of ZSTD_storeSeq().
 */
static U32
ZSTD_resolveRepToRawOff(const U32 rep[ZSTD_REP_NUM], const U32 offBase, const U32 ll0)
{
  U32 const adjustedRepCode = OFFBASE_TO_REPCODE(offBase) - 1 + ll0; /* [ 0 - 3 ] */
  assert(OFFBASE_IS_REPCODE(offBase));
  if (adjustedRepCode == ZSTD_REP_NUM) {
    assert(ll0);
    /* litlength == 0 and offCode == 2 implies selection of first repcode - 1
     * This is only valid if it results in a valid offset value, aka > 0.
     * Note : it may happen that `rep[0]==1` in exceptional circumstances.
     * In which case this function will return 0, which is an invalid offset.
     * It's not an issue though, since this value will be
     * compared and discarded within seqStore_resolveOffCodes().
     */
    return rep[0] - 1;
  }
  return rep[adjustedRepCode];
}

/**
 * seqStore_resolveOffCodes() reconciles any possible divergences in offset history that may
 * arise due to emission of RLE/raw blocks that disturb the offset history, and replaces any
 * repcodes within the seqStore that may be invalid.
 *
 * dRepcodes are updated as would be on the decompression side.
 * cRepcodes are updated exactly in accordance with the seqStore.
 *
 * Note : this function assumes seq->offBase respects the following numbering scheme :
 *        0 : invalid
 *        1-3 : repcode 1-3
 *        4+ : real_offset+3
 */
static void seqStore_resolveOffCodes(
  Repcodes_t *const dRepcodes, Repcodes_t *const cRepcodes, const SeqStore_t *const seqStore,
  U32 const nbSeq)
{
  U32	    idx = 0;
  U32 const longLitLenIdx =
    seqStore->longLengthType == ZSTD_llt_literalLength ? seqStore->longLengthPos : nbSeq;
  for (; idx < nbSeq; ++idx) {
    SeqDef *const seq = seqStore->sequencesStart + idx;
    U32 const	  ll0 = (seq->litLength == 0) && (idx != longLitLenIdx);
    U32 const	  offBase = seq->offBase;
    assert(offBase > 0);
    if (OFFBASE_IS_REPCODE(offBase)) {
      U32 const dRawOffset = ZSTD_resolveRepToRawOff(dRepcodes->rep, offBase, ll0);
      U32 const cRawOffset = ZSTD_resolveRepToRawOff(cRepcodes->rep, offBase, ll0);
      /* Adjust simulated decompression repcode history if we come across a mismatch. Replace
       * the repcode with the offset it actually references, determined by the compression
       * repcode history.
       */
      if (dRawOffset != cRawOffset) { seq->offBase = OFFSET_TO_OFFBASE(cRawOffset); }
    }
    /* Compression repcode history is always updated with values directly from the unmodified
     * seqStore. Decompression repcode history may use modified seq->offset value taken from
     * compression repcode history.
     */
    ZSTD_updateRep(dRepcodes->rep, seq->offBase, ll0);
    ZSTD_updateRep(cRepcodes->rep, offBase, ll0);
  }
}

/* compSeqStore_singleBlock():
 * Compresses a seqStore into a block with a block header, into the buffer dst.
 *
 * Returns the total size of that block (including header) or a ZSTD error code.
 */
static size_t compSeqStore_singleBlock(
  ZSTD_CCtx *zc, const SeqStore_t *const seqStore, Repcodes_t *const dRep,
  Repcodes_t *const cRep, void *dst, size_t dstCapacity, const void *src, size_t srcSize,
  U32 lastBlock, U32 isPartition)
{
  const U32   rleMaxLength = 25;
  BYTE	     *op = (BYTE *)dst;
  const BYTE *ip = (const BYTE *)src;
  size_t      cSize;
  size_t      cSeqsSize;

  /* In case of an RLE or raw block, the simulated decompression repcode history must be reset
   */
  Repcodes_t const dRepOriginal = *dRep;
  DEBUGLOG(5, "compSeqStore_singleBlock");
  if (isPartition)
    seqStore_resolveOffCodes(
      dRep, cRep, seqStore, (U32)(seqStore->sequences - seqStore->sequencesStart));

  RETURN_ERROR_IF(
    dstCapacity < ZSTD_blockHeaderSize, dstSize_tooSmall, "Block header doesn't fit");
  cSeqsSize = ZSTD_entropyCompressSeqStore(
    seqStore, &zc->blockState.prevCBlock->entropy, &zc->blockState.nextCBlock->entropy,
    &zc->appliedParams, op + ZSTD_blockHeaderSize, dstCapacity - ZSTD_blockHeaderSize, srcSize,
    zc->tmpWorkspace, zc->tmpWkspSize /* statically allocated in resetCCtx */, zc->bmi2);
  FORWARD_IF_ERROR(cSeqsSize, "ZSTD_entropyCompressSeqStore failed!");

  if (!zc->isFirstBlock && cSeqsSize < rleMaxLength && ZSTD_isRLE((BYTE const *)src, srcSize)) {
    /* We don't want to emit our first block as a RLE even if it qualifies because
     * doing so will cause the decoder (cli only) to throw a "should consume all input error."
     * This is only an issue for zstd <= v1.4.3
     */
    cSeqsSize = 1;
  }

  /* Sequence collection not supported when block splitting */
  if (zc->seqCollector.collectSequences) {
    FORWARD_IF_ERROR(
      ZSTD_copyBlockSequences(&zc->seqCollector, seqStore, dRepOriginal.rep),
      "copyBlockSequences failed");
    ZSTD_commitBlockState(&zc->blockState);
    return 0;
  }

  if (cSeqsSize == 0) {
    cSize = ZSTD_noCompressBlock(op, dstCapacity, ip, srcSize, lastBlock);
    FORWARD_IF_ERROR(cSize, "Nocompress block failed");
    DEBUGLOG(5, "Writing out nocompress block, size: %zu", cSize);
    *dRep = dRepOriginal; /* reset simulated decompression repcode history */
  } else if (cSeqsSize == 1) {
    cSize = ZSTD_rleCompressBlock(op, dstCapacity, *ip, srcSize, lastBlock);
    FORWARD_IF_ERROR(cSize, "RLE compress block failed");
    DEBUGLOG(5, "Writing out RLE block, size: %zu", cSize);
    *dRep = dRepOriginal; /* reset simulated decompression repcode history */
  } else {
    ZSTD_commitBlockState(&zc->blockState);
    writeBlockHeader(op, cSeqsSize, srcSize, lastBlock);
    cSize = ZSTD_blockHeaderSize + cSeqsSize;
    DEBUGLOG(5, "Writing out compressed block, size: %zu", cSize);
  }

  if (zc->blockState.prevCBlock->entropy.fse.offcode_repeatMode == FSE_repeat_valid)
    zc->blockState.prevCBlock->entropy.fse.offcode_repeatMode = FSE_repeat_check;

  return cSize;
}

/* Struct to keep track of where we are in our recursive calls. */
typedef struct {
  U32		*splitLocations; /* Array of split indices */
  size_t	idx;		 /* The current index within splitLocations being worked on */
} seqStoreSplits;

#define MIN_SEQS_BLOCK_SPLIT 300

/* Helper function to perform the recursive search for block splits.
 * Estimates the cost of seqStore prior to split, and estimates the cost of splitting the
 * sequences in half. If advantageous to split, then we recurse down the two sub-blocks. If not,
 * or if an error occurred in estimation, then we do not recurse.
 *
 * Note: The recursion depth is capped by a heuristic minimum number of sequences,
 * defined by MIN_SEQS_BLOCK_SPLIT.
 * In theory, this means the absolute largest recursion depth is 10 ==
 * log2(maxNbSeqInBlock/MIN_SEQS_BLOCK_SPLIT). In practice, recursion depth usually doesn't go
 * beyond 4.
 *
 * Furthermore, the number of splits is capped by ZSTD_MAX_NB_BLOCK_SPLITS.
 * At ZSTD_MAX_NB_BLOCK_SPLITS == 196 with the current existing blockSize
 * maximum of 128 KB, this value is actually impossible to reach.
 */
static void ZSTD_deriveBlockSplitsHelper(
  seqStoreSplits *splits, size_t startIdx, size_t endIdx, ZSTD_CCtx *zc,
  const SeqStore_t *origSeqStore)
{
  SeqStore_t *const fullSeqStoreChunk = &zc->blockSplitCtx.fullSeqStoreChunk;
  SeqStore_t *const firstHalfSeqStore = &zc->blockSplitCtx.firstHalfSeqStore;
  SeqStore_t *const secondHalfSeqStore = &zc->blockSplitCtx.secondHalfSeqStore;
  size_t	    estimatedOriginalSize;
  size_t	    estimatedFirstHalfSize;
  size_t	    estimatedSecondHalfSize;
  size_t	    midIdx = (startIdx + endIdx) / 2;

  DEBUGLOG(5, "ZSTD_deriveBlockSplitsHelper: startIdx=%zu endIdx=%zu", startIdx, endIdx);
  assert(endIdx >= startIdx);
  if (endIdx - startIdx < MIN_SEQS_BLOCK_SPLIT || splits->idx >= ZSTD_MAX_NB_BLOCK_SPLITS) {
    DEBUGLOG(6, "ZSTD_deriveBlockSplitsHelper: Too few sequences (%zu)", endIdx - startIdx);
    return;
  }
  ZSTD_deriveSeqStoreChunk(fullSeqStoreChunk, origSeqStore, startIdx, endIdx);
  ZSTD_deriveSeqStoreChunk(firstHalfSeqStore, origSeqStore, startIdx, midIdx);
  ZSTD_deriveSeqStoreChunk(secondHalfSeqStore, origSeqStore, midIdx, endIdx);
  estimatedOriginalSize = ZSTD_estEntSubBlockSize(fullSeqStoreChunk, zc);
  estimatedFirstHalfSize = ZSTD_estEntSubBlockSize(firstHalfSeqStore, zc);
  estimatedSecondHalfSize = ZSTD_estEntSubBlockSize(secondHalfSeqStore, zc);
  DEBUGLOG(
    5, "Estimated original block size: %zu -- First half split: %zu -- Second half split: %zu",
    estimatedOriginalSize, estimatedFirstHalfSize, estimatedSecondHalfSize);
  if (ZSTD_isError(estimatedOriginalSize) || ZSTD_isError(estimatedFirstHalfSize) ||
    ZSTD_isError(estimatedSecondHalfSize)) {
    return;
  }
  if (estimatedFirstHalfSize + estimatedSecondHalfSize < estimatedOriginalSize) {
    DEBUGLOG(5, "split decided at seqNb:%zu", midIdx);
    ZSTD_deriveBlockSplitsHelper(splits, startIdx, midIdx, zc, origSeqStore);
    splits->splitLocations[splits->idx] = (U32)midIdx;
    splits->idx++;
    ZSTD_deriveBlockSplitsHelper(splits, midIdx, endIdx, zc, origSeqStore);
  }
}

/* Base recursive function.
 * Populates a table with intra-block partition indices that can improve compression ratio.
 *
 * @return: number of splits made (which equals the size of the partition table - 1).
 */
static size_t ZSTD_deriveBlockSplits(ZSTD_CCtx *zc, U32 partitions[], U32 nbSeq)
{
  seqStoreSplits splits;
  splits.splitLocations = partitions;
  splits.idx = 0;
  if (nbSeq <= 4) {
    DEBUGLOG(5, "ZSTD_deriveBlockSplits: Too few sequences to split (%u <= 4)", nbSeq);
    /* Refuse to try and split anything with less than 4 sequences */
    return 0;
  }
  ZSTD_deriveBlockSplitsHelper(&splits, 0, nbSeq, zc, &zc->seqStore);
  splits.splitLocations[splits.idx] = nbSeq;
  DEBUGLOG(5, "ZSTD_deriveBlockSplits: final nb partitions: %zu", splits.idx + 1);
  return splits.idx;
}

/* ZSTD_compBlock_splitBlock():
 * Attempts to split a given block into multiple blocks to improve compression ratio.
 *
 * Returns combined size of all blocks (which includes headers), or a ZSTD error code.
 */
static size_t ZSTD_splitCompBlock_impl(
  ZSTD_CCtx *zc, void *dst, size_t dstCapacity, const void *src, size_t blockSize,
  U32 lastBlock, U32 nbSeq)
{
  size_t      cSize = 0;
  const BYTE *ip = (const BYTE *)src;
  BYTE	     *op = (BYTE *)dst;
  size_t      i = 0;
  size_t      srcBytesTotal = 0;
  U32 *const  partitions = zc->blockSplitCtx.partitions; /* size == ZSTD_MAX_NB_BLOCK_SPLITS */
  SeqStore_t *const nextSeqStore = &zc->blockSplitCtx.nextSeqStore;
  SeqStore_t *const currSeqStore = &zc->blockSplitCtx.currSeqStore;
  size_t const	    numSplits = ZSTD_deriveBlockSplits(zc, partitions, nbSeq);

  /* If a block is split and some partitions are emitted as RLE/uncompressed, then repcode
   * history may become invalid. In order to reconcile potentially invalid repcodes, we keep
   * track of two separate repcode histories that simulate repcode history on compression and
   * decompression side, and use the histories to determine whether we must replace a particular
   * repcode with its raw offset.
   *
   * 1) cRep gets updated for each partition, regardless of whether the block was emitted as
   * uncompressed or RLE. This allows us to retrieve the offset value that an invalid repcode
   * references within a nocompress/RLE block. 2) dRep gets updated only for compressed
   * partitions, and when a repcode gets replaced, will use the replacement offset value rather
   * than the original repcode to update the repcode history. dRep also will be the final
   * repcode history sent to the next block.
   *
   * See seqStore_resolveOffCodes() for more details.
   */
  Repcodes_t dRep;
  Repcodes_t cRep;
  ZSTD_memcpy(dRep.rep, zc->blockState.prevCBlock->rep, sizeof(Repcodes_t));
  ZSTD_memcpy(cRep.rep, zc->blockState.prevCBlock->rep, sizeof(Repcodes_t));
  ZSTD_memset(nextSeqStore, 0, sizeof(SeqStore_t));

  DEBUGLOG(
    5, "ZSTD_splitCompBlock_impl (dstCapacity=%u, dictLimit=%u, nextToUpdate=%u)",
    (unsigned)dstCapacity, (unsigned)zc->blockState.matchState.window.dictLimit,
    (unsigned)zc->blockState.matchState.nextToUpdate);

  if (numSplits == 0) {
    size_t cSizeSingleBlock = compSeqStore_singleBlock(
      zc, &zc->seqStore, &dRep, &cRep, op, dstCapacity, ip, blockSize, lastBlock,
      0 /* isPartition */);
    FORWARD_IF_ERROR(
      cSizeSingleBlock, "Compressing single block from splitBlock_internal() failed!");
    DEBUGLOG(5, "ZSTD_splitCompBlock_impl: No splits");
    assert(zc->blockSizeMax <= ZSTD_BLOCKSIZE_MAX);
    assert(cSizeSingleBlock <= zc->blockSizeMax + ZSTD_blockHeaderSize);
    return cSizeSingleBlock;
  }

  ZSTD_deriveSeqStoreChunk(currSeqStore, &zc->seqStore, 0, partitions[0]);
  for (i = 0; i <= numSplits; ++i) {
    size_t    cSizeChunk;
    U32 const lastPartition = (i == numSplits);
    U32	      lastBlockEntireSrc = 0;

    size_t srcBytes =
      ZSTD_countSeqStoreLitsBytes(currSeqStore) + ZSTD_countSeqStoreMatchBytes(currSeqStore);
    srcBytesTotal += srcBytes;
    if (lastPartition) {
      /* This is the final partition, need to account for possible last literals */
      srcBytes += blockSize - srcBytesTotal;
      lastBlockEntireSrc = lastBlock;
    } else {
      ZSTD_deriveSeqStoreChunk(nextSeqStore, &zc->seqStore, partitions[i], partitions[i + 1]);
    }

    cSizeChunk = compSeqStore_singleBlock(
      zc, currSeqStore, &dRep, &cRep, op, dstCapacity, ip, srcBytes, lastBlockEntireSrc,
      1 /* isPartition */);
    DEBUGLOG(
      5, "Estimated size: %zu vs %zu : actual size", ZSTD_estEntSubBlockSize(currSeqStore, zc),
      cSizeChunk);
    FORWARD_IF_ERROR(cSizeChunk, "Compressing chunk failed!");

    ip += srcBytes;
    op += cSizeChunk;
    dstCapacity -= cSizeChunk;
    cSize += cSizeChunk;
    *currSeqStore = *nextSeqStore;
    assert(cSizeChunk <= zc->blockSizeMax + ZSTD_blockHeaderSize);
  }
  /* cRep and dRep may have diverged during the compression.
   * If so, we use the dRep repcodes for the next block.
   */
  ZSTD_memcpy(zc->blockState.prevCBlock->rep, dRep.rep, sizeof(Repcodes_t));
  return cSize;
}

static size_t ZSTD_compBlock_splitBlock(
  ZSTD_CCtx *zc, void *dst, size_t dstCapacity, const void *src, size_t srcSize, U32 lastBlock)
{
  U32	 nbSeq;
  size_t cSize;
  DEBUGLOG(5, "ZSTD_compBlock_splitBlock");
  assert(zc->appliedParams.postBlockSplitter == ZSTD_ps_enable);

  {
    const size_t bss = ZSTD_buildSeqStore(zc, src, srcSize);
    FORWARD_IF_ERROR(bss, "ZSTD_buildSeqStore failed");
    if (bss == ZSTDbss_noCompress) {
      if (zc->blockState.prevCBlock->entropy.fse.offcode_repeatMode == FSE_repeat_valid)
	zc->blockState.prevCBlock->entropy.fse.offcode_repeatMode = FSE_repeat_check;
      RETURN_ERROR_IF(
	zc->seqCollector.collectSequences, seqProd_failed, "Uncompressible block");
      cSize = ZSTD_noCompressBlock(dst, dstCapacity, src, srcSize, lastBlock);
      FORWARD_IF_ERROR(cSize, "ZSTD_noCompressBlock failed");
      DEBUGLOG(5, "ZSTD_compBlock_splitBlock: Nocompress block");
      return cSize;
    }
    nbSeq = (U32)(zc->seqStore.sequences - zc->seqStore.sequencesStart);
  }

  cSize = ZSTD_splitCompBlock_impl(zc, dst, dstCapacity, src, srcSize, lastBlock, nbSeq);
  FORWARD_IF_ERROR(cSize, "Splitting blocks failed!");
  return cSize;
}

static size_t ZSTD_compressBlock_internal(
  ZSTD_CCtx *zc, void *dst, size_t dstCapacity, const void *src, size_t srcSize, U32 frame)
{
  /* This is an estimated upper bound for the length of an rle block.
   * This isn't the actual upper bound.
   * Finding the real threshold needs further investigation.
   */
  const U32   rleMaxLength = 25;
  size_t      cSize;
  const BYTE *ip = (const BYTE *)src;
  BYTE	     *op = (BYTE *)dst;
  DEBUGLOG(
    5, "ZSTD_compressBlock_internal (dstCapacity=%u, dictLimit=%u, nextToUpdate=%u)",
    (unsigned)dstCapacity, (unsigned)zc->blockState.matchState.window.dictLimit,
    (unsigned)zc->blockState.matchState.nextToUpdate);

  {
    const size_t bss = ZSTD_buildSeqStore(zc, src, srcSize);
    FORWARD_IF_ERROR(bss, "ZSTD_buildSeqStore failed");
    if (bss == ZSTDbss_noCompress) {
      RETURN_ERROR_IF(
	zc->seqCollector.collectSequences, seqProd_failed, "Uncompressible block");
      cSize = 0;
      goto out;
    }
  }

  if (zc->seqCollector.collectSequences) {
    FORWARD_IF_ERROR(
      ZSTD_copyBlockSequences(
	&zc->seqCollector, ZSTD_getSeqStore(zc), zc->blockState.prevCBlock->rep),
      "copyBlockSequences failed");
    ZSTD_commitBlockState(&zc->blockState);
    return 0;
  }

  /* encode sequences and literals */
  cSize = ZSTD_entropyCompressSeqStore(
    &zc->seqStore, &zc->blockState.prevCBlock->entropy, &zc->blockState.nextCBlock->entropy,
    &zc->appliedParams, dst, dstCapacity, srcSize, zc->tmpWorkspace,
    zc->tmpWkspSize /* statically allocated in resetCCtx */, zc->bmi2);

  if (frame &&
    /* We don't want to emit our first block as a RLE even if it qualifies because
     * doing so will cause the decoder (cli only) to throw a "should consume all input error."
     * This is only an issue for zstd <= v1.4.3
     */
    !zc->isFirstBlock && cSize < rleMaxLength && ZSTD_isRLE(ip, srcSize)) {
    cSize = 1;
    op[0] = ip[0];
  }

out:
  if (!ZSTD_isError(cSize) && cSize > 1) { ZSTD_commitBlockState(&zc->blockState); }
  /* We check that dictionaries have offset codes available for the first
   * block. After the first block, the offcode table might not have large
   * enough codes to represent the offsets in the data.
   */
  if (zc->blockState.prevCBlock->entropy.fse.offcode_repeatMode == FSE_repeat_valid)
    zc->blockState.prevCBlock->entropy.fse.offcode_repeatMode = FSE_repeat_check;

  return cSize;
}

static size_t ZSTD_compBlockTarget_body(
  ZSTD_CCtx *zc, void *dst, size_t dstCapacity, const void *src, size_t srcSize,
  const size_t bss, U32 lastBlock)
{
  DEBUGLOG(6, "Attempting ZSTD_compressSuperBlock()");
  if (bss == ZSTDbss_compress) {
    if (/* We don't want to emit our first block as a RLE even if it qualifies because
	 * doing so will cause the decoder (cli only) to throw a "should consume all input
	 * error." This is only an issue for zstd <= v1.4.3
	 */
      !zc->isFirstBlock && ZSTD_maybeRLE(&zc->seqStore) &&
      ZSTD_isRLE((BYTE const *)src, srcSize)) {
      return ZSTD_rleCompressBlock(dst, dstCapacity, *(BYTE const *)src, srcSize, lastBlock);
    }
    /* Attempt superblock compression.
     *
     * Note that compressed size of ZSTD_compressSuperBlock() is not bound by the
     * standard ZSTD_compressLen(). This is a problem, because even if we have
     * space now, taking an extra byte now could cause us to run out of space later
     * and violate ZSTD_compressLen().
     *
     * Define blockBound(blockSize) = blockSize + ZSTD_blockHeaderSize.
     *
     * In order to respect ZSTD_compressLen() we must attempt to emit a raw
     * uncompressed block in these cases:
     *   * cSize == 0: Return code for an uncompressed block.
     *   * cSize == dstSize_tooSmall: We may have expanded beyond blockBound(srcSize).
     *     ZSTD_noCompressBlock() will return dstSize_tooSmall if we are really out of
     *     output space.
     *   * cSize >= blockBound(srcSize): We have expanded the block too much so
     *     emit an uncompressed block.
     */
    {
      size_t const cSize =
	ZSTD_compressSuperBlock(zc, dst, dstCapacity, src, srcSize, lastBlock);
      if (cSize != ERROR(dstSize_tooSmall)) {
	size_t const maxCSize =
	  srcSize - ZSTD_minGain(srcSize, zc->appliedParams.cParams.strategy);
	FORWARD_IF_ERROR(cSize, "ZSTD_compressSuperBlock failed");
	if (cSize != 0 && cSize < maxCSize + ZSTD_blockHeaderSize) {
	  ZSTD_commitBlockState(&zc->blockState);
	  return cSize;
	}
      }
    }
  } /* if (bss == ZSTDbss_compress)*/

  DEBUGLOG(6, "Resorting to ZSTD_noCompressBlock()");
  /* Superblock compression failed, attempt to emit a single no compress block.
   * The decoder will be able to stream this block since it is uncompressed.
   */
  return ZSTD_noCompressBlock(dst, dstCapacity, src, srcSize, lastBlock);
}

static size_t ZSTD_compBlockTargetSize(
  ZSTD_CCtx *zc, void *dst, size_t dstCapacity, const void *src, size_t srcSize, U32 lastBlock)
{
  size_t       cSize = 0;
  const size_t bss = ZSTD_buildSeqStore(zc, src, srcSize);
  DEBUGLOG(
    5, "ZSTD_compBlockTargetSize (dstCapacity=%u, dictLimit=%u, nextToUpdate=%u, srcSize=%zu)",
    (unsigned)dstCapacity, (unsigned)zc->blockState.matchState.window.dictLimit,
    (unsigned)zc->blockState.matchState.nextToUpdate, srcSize);
  FORWARD_IF_ERROR(bss, "ZSTD_buildSeqStore failed");

  cSize = ZSTD_compBlockTarget_body(zc, dst, dstCapacity, src, srcSize, bss, lastBlock);
  FORWARD_IF_ERROR(cSize, "ZSTD_compBlockTarget_body failed");

  if (zc->blockState.prevCBlock->entropy.fse.offcode_repeatMode == FSE_repeat_valid)
    zc->blockState.prevCBlock->entropy.fse.offcode_repeatMode = FSE_repeat_check;

  return cSize;
}

static void ZSTD_overflowCorrectIfNeeded(
  ZSTD_MatchState_t *ms, ZSTD_cwksp *ws, ZSTD_CCtx_params const *params, void const *ip,
  void const *iend)
{
  U32 const cycleLog = ZSTD_cycleLog(params->cParams.chainLog, params->cParams.strategy);
  U32 const maxDist = (U32)1 << params->cParams.windowLog;
  if (window_needOvfCorrection(ms->window, cycleLog, maxDist, ms->loadedDictEnd, ip, iend)) {
    U32 const correction = ZSTD_window_correctOverflow(&ms->window, cycleLog, maxDist, ip);
    ZSTD_STATIC_ASSERT(ZSTD_CHAINLOG_MAX <= 30);
    ZSTD_STATIC_ASSERT(ZSTD_WINDOWLOG_MAX_32 <= 30);
    ZSTD_STATIC_ASSERT(ZSTD_WINDOWLOG_MAX <= 31);
    ZSTD_cwksp_mark_tables_dirty(ws);
    ZSTD_reduceIndex(ms, params, correction);
    ZSTD_cwksp_mark_tables_clean(ws);
    if (ms->nextToUpdate < correction)
      ms->nextToUpdate = 0;
    else
      ms->nextToUpdate -= correction;
    /* invalidate dictionaries on overflow correction */
    ms->loadedDictEnd = 0;
    ms->dictMatchState = NULL;
  }
}

#include "ZcompZsPreSplit.hh"

static size_t ZSTD_optimalBlockSize(
  ZSTD_CCtx *cctx, const void *src, size_t srcSize, size_t blockSizeMax, int splitLevel,
  ZSTD_strategy strat, S64 savings)
{
  /* split level based on compression strategy, from `fast` to `btultra2` */
  static const int splitLevels[] = {0, 0, 1, 2, 2, 3, 3, 4, 4, 4};
  /* note: conservatively only split full blocks (128 KB) currently.
   * While it's possible to go lower, let's keep it simple for a first implementation.
   * Besides, benefits of splitting are reduced when blocks are already small.
   */
  if (srcSize < 128 KB || blockSizeMax < 128 KB) return MIN(srcSize, blockSizeMax);
  /* do not split incompressible data though:
   * require verified savings to allow pre-splitting.
   * Note: as a consequence, the first full block is not split.
   */
  if (savings < 3) {
    DEBUGLOG(6, "don't attempt splitting: savings (%i) too low", (int)savings);
    return 128 KB;
  }
  /* apply @splitLevel, or use default value (which depends on @strat).
   * note that splitting heuristic is still conditioned by @savings >= 3,
   * so the first block will not reach this code path */
  if (splitLevel == 1) return 128 KB;
  if (splitLevel == 0) {
    assert(ZSTD_fast <= strat && strat <= ZSTD_btultra2);
    splitLevel = splitLevels[strat];
  } else {
    assert(2 <= splitLevel && splitLevel <= 6);
    splitLevel -= 2;
  }
  return ZSTD_splitBlock(src, blockSizeMax, splitLevel, cctx->tmpWorkspace, cctx->tmpWkspSize);
}

/*! ZSTD_compress_frameChunk() :
 *   Compress a chunk of data into one or multiple blocks.
 *   All blocks will be terminated, all input will be consumed.
 *   Function will issue an error if there is not enough `dstCapacity` to hold the compressed
 * content. Frame is supposed already started (header already produced)
 *  @return : compressed size, or an error code
 */
static size_t ZSTD_compress_frameChunk(
  ZSTD_CCtx *cctx, void *dst, size_t dstCapacity, const void *src, size_t srcSize,
  U32 lastFrameChunk)
{
  size_t      blockSizeMax = cctx->blockSizeMax;
  size_t      remaining = srcSize;
  const BYTE *ip = (const BYTE *)src;
  BYTE *const ostart = (BYTE *)dst;
  BYTE	     *op = ostart;
  U32 const   maxDist = (U32)1 << cctx->appliedParams.cParams.windowLog;
  S64	      savings = (S64)cctx->consumedSrcSize - (S64)cctx->producedCSize;

  assert(cctx->appliedParams.cParams.windowLog <= ZSTD_WINDOWLOG_MAX);

  DEBUGLOG(
    5, "ZSTD_compress_frameChunk (srcSize=%u, blockSizeMax=%u)", (unsigned)srcSize,
    (unsigned)blockSizeMax);
  if (cctx->appliedParams.fParams.checksumFlag && srcSize)
    XXH64_update(&cctx->xxhState, src, srcSize);

  while (remaining) {
    ZSTD_MatchState_t *const ms = &cctx->blockState.matchState;
    size_t const	     blockSize = ZSTD_optimalBlockSize(
      cctx, ip, remaining, blockSizeMax, cctx->appliedParams.preBlockSplitter_level,
      cctx->appliedParams.cParams.strategy, savings);
    U32 const lastBlock = lastFrameChunk & (blockSize == remaining);
    assert(blockSize <= remaining);

    /* TODO: See 3090. We reduced MIN_CBLOCK_SIZE from 3 to 2 so to compensate we are adding
     * additional 1. We need to revisit and change this logic to be more consistent */
    RETURN_ERROR_IF(
      dstCapacity < ZSTD_blockHeaderSize + MIN_CBLOCK_SIZE + 1, dstSize_tooSmall,
      "not enough space to store compressed block");

    ZSTD_overflowCorrectIfNeeded(
      ms, &cctx->workspace, &cctx->appliedParams, ip, ip + blockSize);
    ZSTD_checkDictValidity(
      &ms->window, ip + blockSize, maxDist, &ms->loadedDictEnd, &ms->dictMatchState);
    ZSTD_window_enforceMaxDist(
      &ms->window, ip, maxDist, &ms->loadedDictEnd, &ms->dictMatchState);

    /* Ensure hash/chain table insertion resumes no sooner than lowlimit */
    if (ms->nextToUpdate < ms->window.lowLimit) ms->nextToUpdate = ms->window.lowLimit;

    {
      size_t cSize;
      if (ZSTD_useTargetCBlockSize(&cctx->appliedParams)) {
	cSize = ZSTD_compBlockTargetSize(cctx, op, dstCapacity, ip, blockSize, lastBlock);
	FORWARD_IF_ERROR(cSize, "ZSTD_compBlockTargetSize failed");
	assert(cSize > 0);
	assert(cSize <= blockSize + ZSTD_blockHeaderSize);
      } else if (ZSTD_blockSplitterEnabled(&cctx->appliedParams)) {
	cSize = ZSTD_compBlock_splitBlock(cctx, op, dstCapacity, ip, blockSize, lastBlock);
	FORWARD_IF_ERROR(cSize, "ZSTD_compBlock_splitBlock failed");
	assert(cSize > 0 || cctx->seqCollector.collectSequences == 1);
      } else {
	cSize = ZSTD_compressBlock_internal(
	  cctx, op + ZSTD_blockHeaderSize, dstCapacity - ZSTD_blockHeaderSize, ip, blockSize,
	  1 /* frame */);
	FORWARD_IF_ERROR(cSize, "ZSTD_compressBlock_internal failed");

	if (cSize == 0) { /* block is not compressible */
	  cSize = ZSTD_noCompressBlock(op, dstCapacity, ip, blockSize, lastBlock);
	  FORWARD_IF_ERROR(cSize, "ZSTD_noCompressBlock failed");
	} else {
	  U32 const cBlockHeader = cSize == 1 ?
	    lastBlock + (((U32)bt_rle) << 1) + (U32)(blockSize << 3) :
	    lastBlock + (((U32)bt_compressed) << 1) + (U32)(cSize << 3);
	  MEM_writeLE24(op, cBlockHeader);
	  cSize += ZSTD_blockHeaderSize;
	}
      } /* if (ZSTD_useTargetCBlockSize(&cctx->appliedParams))*/

      /* @savings is employed to ensure that splitting doesn't worsen expansion of
       * incompressible data. Without splitting, the maximum expansion is 3 bytes per full
       * block. An adversarial input could attempt to fudge the split detector, and make it
       * split incompressible data, resulting in more block headers. Note that, since
       * ZSTD_COMPRESSLEN() assumes a worst case scenario of 1KB per block, and the splitter
       * never creates blocks that small (current lower limit is 8 KB), there is already no risk
       * to expand beyond ZSTD_COMPRESSLEN() limit. But if the goal is to not expand by more
       * than 3-bytes per 128 KB full block, then yes, it becomes possible to make the block
       * splitter oversplit incompressible data. Using @savings, we enforce an even more
       * conservative condition, requiring the presence of enough savings (at least 3 bytes) to
       * authorize splitting, otherwise only full blocks are used. But being conservative is
       * fine, since splitting barely compressible blocks is not fruitful anyway */
      savings += (S64)blockSize - (S64)cSize;

      ip += blockSize;
      assert(remaining >= blockSize);
      remaining -= blockSize;
      op += cSize;
      assert(dstCapacity >= cSize);
      dstCapacity -= cSize;
      cctx->isFirstBlock = 0;
      DEBUGLOG(5, "ZSTD_compress_frameChunk: adding a block of size %u", (unsigned)cSize);
    }
  }

  if (lastFrameChunk && (op > ostart)) cctx->stage = ZSTDcs_ending;
  return (size_t)(op - ostart);
}

static size_t ZSTD_writeFrameHeader(
  void *dst, size_t dstCapacity, const ZSTD_CCtx_params *params, U64 pledgedSrcSize, U32 dictID)
{
  BYTE *const op = (BYTE *)dst;
  U32 const dictIDSizeCodeLength = (dictID > 0) + (dictID >= 256) + (dictID >= 65536); /* 0-3 */
  U32 const dictIDSizeCode = params->fParams.noDictIDFlag ? 0 : dictIDSizeCodeLength;  /* 0-3 */
  U32 const checksumFlag = params->fParams.checksumFlag > 0;
  U32 const windowSize = (U32)1 << params->cParams.windowLog;
  U32 const singleSegment = params->fParams.contentSizeFlag && (windowSize >= pledgedSrcSize);
  BYTE const windowLogByte =
    (BYTE)((params->cParams.windowLog - ZSTD_WINDOWLOG_ABSOLUTEMIN) << 3);
  U32 const  fcsCode = params->fParams.contentSizeFlag ? (pledgedSrcSize >= 256) +
      (pledgedSrcSize >= 65536 + 256) + (pledgedSrcSize >= 0xFFFFFFFFU) :
							0; /* 0-3 */
  BYTE const frameHeaderDescriptionByte =
    (BYTE)(dictIDSizeCode + (checksumFlag << 2) + (singleSegment << 5) + (fcsCode << 6));
  size_t pos = 0;

  assert(!(params->fParams.contentSizeFlag && pledgedSrcSize == ZSTD_CONTENTSIZE_UNKNOWN));
  RETURN_ERROR_IF(
    dstCapacity < ZSTD_FRAMEHEADERSIZE_MAX, dstSize_tooSmall,
    "dst buf is too small to fit worst-case frame header size.");
  DEBUGLOG(
    4, "ZSTD_writeFrameHeader : dictIDFlag : %u ; dictID : %u ; dictIDSizeCode : %u",
    !params->fParams.noDictIDFlag, (unsigned)dictID, (unsigned)dictIDSizeCode);
  if (params->format == ZSTD_f_zstd1) {
    MEM_writeLE32(dst, ZSTD_MAGICNUMBER);
    pos = 4;
  }
  op[pos++] = frameHeaderDescriptionByte;
  if (!singleSegment) op[pos++] = windowLogByte;
  switch (dictIDSizeCode) {
  default:
    assert(0); /* impossible */
    ZSTD_FALLTHROUGH;
  case 0:
    break;
  case 1:
    op[pos] = (BYTE)(dictID);
    pos++;
    break;
  case 2:
    MEM_writeLE16(op + pos, (U16)dictID);
    pos += 2;
    break;
  case 3:
    MEM_writeLE32(op + pos, dictID);
    pos += 4;
    break;
  }
  switch (fcsCode) {
  default:
    assert(0); /* impossible */
    ZSTD_FALLTHROUGH;
  case 0:
    if (singleSegment) op[pos++] = (BYTE)(pledgedSrcSize);
    break;
  case 1:
    MEM_writeLE16(op + pos, (U16)(pledgedSrcSize - 256));
    pos += 2;
    break;
  case 2:
    MEM_writeLE32(op + pos, (U32)(pledgedSrcSize));
    pos += 4;
    break;
  case 3:
    MEM_writeLE64(op + pos, (U64)(pledgedSrcSize));
    pos += 8;
    break;
  }
  return pos;
}

void ZSTD_refExtSeqs(ZSTD_CCtx *cctx, rawSeq *seq, size_t nbSeq)
{
  assert(cctx->stage == ZSTDcs_init);
  assert(nbSeq == 0 || cctx->appliedParams.ldmParams.enableLdm != ZSTD_ps_enable);
  cctx->externSeqStore.seq = seq;
  cctx->externSeqStore.size = nbSeq;
  cctx->externSeqStore.capacity = nbSeq;
  cctx->externSeqStore.pos = 0;
  cctx->externSeqStore.posInSequence = 0;
}

static size_t ZSTD_compContinue_impl(
  ZSTD_CCtx *cctx, void *dst, size_t dstCapacity, const void *src, size_t srcSize, U32 frame,
  U32 lastFrameChunk)
{
  ZSTD_MatchState_t *const ms = &cctx->blockState.matchState;
  size_t		   fhSize = 0;

  DEBUGLOG(5, "ZSTD_compContinue_impl, stage: %u, srcSize: %u", cctx->stage, (unsigned)srcSize);
  RETURN_ERROR_IF(
    cctx->stage == ZSTDcs_created, stage_wrong, "missing init (ZSTD_compressBegin)");

  if (frame && (cctx->stage == ZSTDcs_init)) {
    fhSize = ZSTD_writeFrameHeader(
      dst, dstCapacity, &cctx->appliedParams, cctx->pledgedSrcSizePlusOne - 1, cctx->dictID);
    FORWARD_IF_ERROR(fhSize, "ZSTD_writeFrameHeader failed");
    assert(fhSize <= dstCapacity);
    dstCapacity -= fhSize;
    dst = (char *)dst + fhSize;
    cctx->stage = ZSTDcs_ongoing;
  }

  if (!srcSize) return fhSize; /* do not generate an empty block if no input */

  if (!ZSTD_window_update(&ms->window, src, srcSize, ms->forceNonContiguous)) {
    ms->forceNonContiguous = 0;
    ms->nextToUpdate = ms->window.dictLimit;
  }
  if (cctx->appliedParams.ldmParams.enableLdm == ZSTD_ps_enable) {
    ZSTD_window_update(&cctx->ldmState.window, src, srcSize, /* forceNonContiguous */ 0);
  }

  if (!frame) {
    /* overflow check and correction for block mode */
    ZSTD_overflowCorrectIfNeeded(
      ms, &cctx->workspace, &cctx->appliedParams, src, (BYTE const *)src + srcSize);
  }

  DEBUGLOG(5, "ZSTD_compContinue_impl (blockSize=%u)", (unsigned)cctx->blockSizeMax);
  {
    size_t const cSize = frame ?
      ZSTD_compress_frameChunk(cctx, dst, dstCapacity, src, srcSize, lastFrameChunk) :
      ZSTD_compressBlock_internal(cctx, dst, dstCapacity, src, srcSize, 0 /* frame */);
    FORWARD_IF_ERROR(
      cSize, "%s",
      frame ? "ZSTD_compress_frameChunk failed" : "ZSTD_compressBlock_internal failed");
    cctx->consumedSrcSize += srcSize;
    cctx->producedCSize += (cSize + fhSize);
    assert(!(cctx->appliedParams.fParams.contentSizeFlag && cctx->pledgedSrcSizePlusOne == 0));
    if (cctx->pledgedSrcSizePlusOne != 0) { /* control src size */
      ZSTD_STATIC_ASSERT(ZSTD_CONTENTSIZE_UNKNOWN == (unsigned long long)-1);
      RETURN_ERROR_IF(
	cctx->consumedSrcSize + 1 > cctx->pledgedSrcSizePlusOne, srcSize_wrong,
	"error : pledgedSrcSize = %u, while realSrcSize >= %u",
	(unsigned)cctx->pledgedSrcSizePlusOne - 1, (unsigned)cctx->consumedSrcSize);
    }
    return cSize + fhSize;
  }
}

/* Dictionary format :
 * See :
 * https://github.com/facebook/zstd/blob/release/doc/zstd_compression_format.md#dictionary-format
 */
#define ZSTD_USE_CDICT_SRC_CUTOFF (128 KB)
#define ZSTD_USE_CDICT_SIZE_MULT (6ULL)

/*! ZSTD_writeEpilogue() :
 *   Ends a frame.
 *   @return : nb of bytes written into dst (or an error code) */
static size_t ZSTD_writeEpilogue(ZSTD_CCtx *cctx, void *dst, size_t dstCapacity)
{
  BYTE *const ostart = (BYTE *)dst;
  BYTE	     *op = ostart;

  DEBUGLOG(4, "ZSTD_writeEpilogue");
  RETURN_ERROR_IF(cctx->stage == ZSTDcs_created, stage_wrong, "init missing");

  /* special case : empty frame */
  if (cctx->stage == ZSTDcs_init) {
    size_t fhSize = ZSTD_writeFrameHeader(dst, dstCapacity, &cctx->appliedParams, 0, 0);
    FORWARD_IF_ERROR(fhSize, "ZSTD_writeFrameHeader failed");
    dstCapacity -= fhSize;
    op += fhSize;
    cctx->stage = ZSTDcs_ongoing;
  }

  if (cctx->stage != ZSTDcs_ending) {
    /* write one last empty block, make it the "last" block */
    U32 const cBlockHeader24 = 1 /* last block */ + (((U32)bt_raw) << 1) + 0;
    ZSTD_STATIC_ASSERT(ZSTD_BLOCKHEADERSIZE == 3);
    RETURN_ERROR_IF(dstCapacity < 3, dstSize_tooSmall, "no room for epilogue");
    MEM_writeLE24(op, cBlockHeader24);
    op += ZSTD_blockHeaderSize;
    dstCapacity -= ZSTD_blockHeaderSize;
  }

  if (cctx->appliedParams.fParams.checksumFlag) {
    U32 const checksum = (U32)XXH64_digest(&cctx->xxhState);
    RETURN_ERROR_IF(dstCapacity < 4, dstSize_tooSmall, "no room for checksum");
    DEBUGLOG(4, "ZSTD_writeEpilogue: write checksum : %08X", (unsigned)checksum);
    MEM_writeLE32(op, checksum);
    op += 4;
  }

  cctx->stage = ZSTDcs_created; /* return to "created but no init" status */
  return (size_t)(op - ostart);
}

void ZSTD_CCtx_trace(ZSTD_CCtx *cctx, size_t extraCSize)
{
#if ZSTD_TRACE
  if (cctx->traceCtx && ZSTD_trace_compress_end != NULL) {
    int const streaming =
      cctx->inBuffSize > 0 || cctx->outBuffSize > 0 || cctx->appliedParams.nbWorkers > 0;
    ZSTD_Trace trace;
    ZSTD_memset(&trace, 0, sizeof(trace));
    trace.version = ZSTD_VERSION_NUMBER;
    trace.streaming = streaming;
    trace.dictionaryID = cctx->dictID;
    trace.dictionarySize = cctx->dictContentSize;
    trace.uncompressedSize = cctx->consumedSrcSize;
    trace.compressedSize = cctx->producedCSize + extraCSize;
    trace.params = &cctx->appliedParams;
    trace.cctx = cctx;
    ZSTD_trace_compress_end(cctx->traceCtx, &trace);
  }
  cctx->traceCtx = 0;
#else
  (void)cctx;
  (void)extraCSize;
#endif
}

size_t ZSTD_compressEnd_public(
  ZSTD_CCtx *cctx, void *dst, size_t dstCapacity, const void *src, size_t srcSize)
{
  size_t       endResult;
  size_t const cSize = ZSTD_compContinue_impl(
    cctx, dst, dstCapacity, src, srcSize, 1 /* frame mode */, 1 /* last chunk */);
  FORWARD_IF_ERROR(cSize, "ZSTD_compContinue_impl failed");
  endResult = ZSTD_writeEpilogue(cctx, (char *)dst + cSize, dstCapacity - cSize);
  FORWARD_IF_ERROR(endResult, "ZSTD_writeEpilogue failed");
  assert(!(cctx->appliedParams.fParams.contentSizeFlag && cctx->pledgedSrcSizePlusOne == 0));
  if (cctx->pledgedSrcSizePlusOne != 0) { /* control src size */
    ZSTD_STATIC_ASSERT(ZSTD_CONTENTSIZE_UNKNOWN == (unsigned long long)-1);
    DEBUGLOG(4, "end of frame : controlling src size");
    RETURN_ERROR_IF(
      cctx->pledgedSrcSizePlusOne != cctx->consumedSrcSize + 1, srcSize_wrong,
      "error : pledgedSrcSize = %u, while realSrcSize = %u",
      (unsigned)cctx->pledgedSrcSizePlusOne - 1, (unsigned)cctx->consumedSrcSize);
  }
  ZSTD_CCtx_trace(cctx, endResult);
  return cSize + endResult;
}

size_t ZSTD_compressCCtx(
  ZSTD_CCtx *cctx, void *dst, size_t dstCapacity, const void *src, size_t srcSize,
  int compressionLevel)
{
  ZSTD_parameters const params =
    ZSTD_getParams_internal(compressionLevel, srcSize, 0, ZSTD_cpm_noAttachDict);
  ZSTD_CCtxParams_init_impl(&cctx->simpleApiParams, &params, compressionLevel);
  FORWARD_IF_ERROR(
    ZSTD_resetCCtx_internal(
      cctx, &cctx->simpleApiParams, srcSize, 0, ZSTDcrp_makeClean, ZSTDb_not_buffered),
    "");
  return ZSTD_compressEnd_public(cctx, dst, dstCapacity, src, srcSize);
}

/*-=====  Pre-defined compression levels  =====-*/
#include "ZcompZsClevels.hh"

int ZSTD_maxCLevel(void) { return ZSTD_MAX_CLEVEL; }
int ZSTD_minCLevel(void) { return (int)-ZSTD_TARGETLENGTH_MAX; }
int ZSTD_defaultCLevel(void) { return ZSTD_CLEVEL_DEFAULT; }

static U64 ZSTD_getCParamRowSize(U64 srcSizeHint, size_t dictSize, ZSTD_CParamMode_e mode)
{
  switch (mode) {
  case ZSTD_cpm_unknown:
  case ZSTD_cpm_noAttachDict:
  case ZSTD_cpm_createCDict:
    break;
  case ZSTD_cpm_attachDict:
    dictSize = 0;
    break;
  default:
    assert(0);
    break;
  }
  {
    int const	 unknown = srcSizeHint == ZSTD_CONTENTSIZE_UNKNOWN;
    size_t const addedSize = unknown && dictSize > 0 ? 500 : 0;
    return unknown && dictSize == 0 ? ZSTD_CONTENTSIZE_UNKNOWN :
				      srcSizeHint + dictSize + addedSize;
  }
}

/*! ZSTD_getCParams_internal() :
 * @return ZSTD_compressionParameters structure for a selected compression level, srcSize and
 * dictSize. Note: srcSizeHint 0 means 0, use ZSTD_CONTENTSIZE_UNKNOWN for unknown. Use dictSize
 * == 0 for unknown or unused. Note: `mode` controls how we treat the `dictSize`. See docs for
 * `ZSTD_CParamMode_e`. */
static ZSTD_compressionParameters ZSTD_getCParams_internal(
  int compressionLevel, unsigned long long srcSizeHint, size_t dictSize, ZSTD_CParamMode_e mode)
{
  U64 const rSize = ZSTD_getCParamRowSize(srcSizeHint, dictSize, mode);
  U32 const tableID = (rSize <= 256 KB) + (rSize <= 128 KB) + (rSize <= 16 KB);
  int	    row;
  DEBUGLOG(5, "ZSTD_getCParams_internal (cLevel=%i)", compressionLevel);

  /* row */
  if (compressionLevel == 0)
    row = ZSTD_CLEVEL_DEFAULT; /* 0 == default */
  else if (compressionLevel < 0)
    row = 0; /* entry 0 is baseline for fast mode */
  else if (compressionLevel > ZSTD_MAX_CLEVEL)
    row = ZSTD_MAX_CLEVEL;
  else
    row = compressionLevel;

  {
    ZSTD_compressionParameters cp = ZSTD_defaultCParameters[tableID][row];
    DEBUGLOG(
      5, "ZSTD_getCParams_internal selected tableID: %u row: %u strat: %u", tableID, row,
      (U32)cp.strategy);
    /* acceleration factor */
    if (compressionLevel < 0) {
      int const clampedCompressionLevel = MAX(ZSTD_minCLevel(), compressionLevel);
      cp.targetLength = (unsigned)(-clampedCompressionLevel);
    }
    /* refine parameters based on srcSize & dictSize */
    return ZSTD_adjustCParams_internal(cp, srcSizeHint, dictSize, mode, ZSTD_ps_auto);
  }
}

/*! ZSTD_getCParams() :
 * @return ZSTD_compressionParameters structure for a selected compression level, srcSize and
 * dictSize. Size values are optional, provide 0 if not known or unused */
ZSTD_compressionParameters
ZSTD_getCParams(int compressionLevel, unsigned long long srcSizeHint, size_t dictSize)
{
  if (srcSizeHint == 0) srcSizeHint = ZSTD_CONTENTSIZE_UNKNOWN;
  return ZSTD_getCParams_internal(compressionLevel, srcSizeHint, dictSize, ZSTD_cpm_unknown);
}

/*! ZSTD_getParams() :
 *  same idea as ZSTD_getCParams()
 * @return a `ZSTD_parameters` structure (instead of `ZSTD_compressionParameters`).
 *  Fields of `ZSTD_frameParameters` are set to default values */
static ZSTD_parameters ZSTD_getParams_internal(
  int compressionLevel, unsigned long long srcSizeHint, size_t dictSize, ZSTD_CParamMode_e mode)
{
  ZSTD_parameters		   params;
  ZSTD_compressionParameters const cParams =
    ZSTD_getCParams_internal(compressionLevel, srcSizeHint, dictSize, mode);
  DEBUGLOG(5, "ZSTD_getParams (cLevel=%i)", compressionLevel);
  ZSTD_memset(&params, 0, sizeof(params));
  params.cParams = cParams;
  params.fParams.contentSizeFlag = 1;
  return params;
}

/*! ZSTD_getParams() :
 *  same idea as ZSTD_getCParams()
 * @return a `ZSTD_parameters` structure (instead of `ZSTD_compressionParameters`).
 *  Fields of `ZSTD_frameParameters` are set to default values */
ZSTD_parameters
ZSTD_getParams(int compressionLevel, unsigned long long srcSizeHint, size_t dictSize)
{
  if (srcSizeHint == 0) srcSizeHint = ZSTD_CONTENTSIZE_UNKNOWN;
  return ZSTD_getParams_internal(compressionLevel, srcSizeHint, dictSize, ZSTD_cpm_unknown);
}

void ZSTD_registerSeqProd(
  ZSTD_CCtx *zc, void *extSeqProdState, ZSTD_sequenceProducer_F extSeqProdFunc)
{
  assert(zc != NULL);
  ZSTD_CCtxParams_regSeqProd(&zc->requestedParams, extSeqProdState, extSeqProdFunc);
}

void ZSTD_CCtxParams_regSeqProd(
  ZSTD_CCtx_params *params, void *extSeqProdState, ZSTD_sequenceProducer_F extSeqProdFunc)
{
  assert(params != NULL);
  if (extSeqProdFunc != NULL) {
    params->extSeqProdFunc = extSeqProdFunc;
    params->extSeqProdState = extSeqProdState;
  } else {
    params->extSeqProdFunc = NULL;
    params->extSeqProdState = NULL;
  }
}

// Release caller references while preserving the static workspace bindings.
void ZcompZsResetCCtx(ZSTD_CCtx *cctx)
{
  ZSTD_window_init(&cctx->blockState.matchState.window);
  ZSTD_window_init(&cctx->ldmState.window);
  cctx->prefixDict = {};
  cctx->stage = ZSTDcs_created;
  cctx->initialized = 0;
}
