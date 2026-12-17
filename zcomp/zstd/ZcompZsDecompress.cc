/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 * All rights reserved.
 *
 * This source code is licensed under both the BSD-style license (found in the
 * LICENSE file in the root directory of this source tree) and the GPLv2 (found
 * in the COPYING file in the root directory of this source tree).
 * You may select, at your option, one of the above-listed licenses.
 */

/* ***************************************************************
 *  Tuning parameters
 *****************************************************************/
/*!
 * HEAPMODE :
 * Select how default decompression function ZSTD_decompress() allocates its context,
 * on stack (0), or into heap (1, default; requires malloc()).
 * Note that functions with explicit context such as ZSTD_decompressDCtx() are unaffected.
 */
#ifndef ZSTD_HEAPMODE
#define ZSTD_HEAPMODE 1
#endif

/*!
 *  LEGACY_SUPPORT :
 *  if set to 1+, ZSTD_decompress() can decode older formats (v0.1+)
 */
#ifndef ZSTD_LEGACY_SUPPORT
#define ZSTD_LEGACY_SUPPORT 0
#endif

/*!
 *  MAXWINDOWSIZE_DEFAULT :
 *  maximum window size accepted by DStream __by default__.
 *  Frames requiring more memory will be rejected.
 *  It's possible to set a different limit using ZSTD_DCtx_setMaxWindowSize().
 */
#ifndef ZSTD_MAXWINDOWSIZE_DEFAULT
#define ZSTD_MAXWINDOWSIZE_DEFAULT (((U32)1 << ZSTD_WINDOWLOG_LIMIT_DEFAULT) + 1)
#endif

/*!
 *  NO_FORWARD_PROGRESS_MAX :
 *  maximum allowed nb of calls to ZSTD_decompressStream()
 *  without any forward progress
 *  (defined as: no byte read from input, and no byte flushed to output)
 *  before triggering an error.
 */
#ifndef ZSTD_NO_FORWARD_PROGRESS_MAX
#define ZSTD_NO_FORWARD_PROGRESS_MAX 16
#endif

/*-*******************************************************
 *  Dependencies
 *********************************************************/
#include "ZcompZsDeps.hh" /* ZSTD_memcpy, ZSTD_memmove, ZSTD_memset */
#include "ZcompZsErrorPrivate.hh"
#include "ZcompZsCommon.hh" /* blockProperties_t */
#include "ZcompZsMem.hh"      /* low level memory routines */
#include "ZcompZsBits.hh"     /* ZSTD_highbit32 */
#include "ZcompZsFse.hh"
#include "ZcompZsHuf.hh"
#include "ZcompZsXxhash.hh"		/* XXH64_reset, XXH64_update, XXH64_digest, XXH64 */
#include "ZcompZsDecompressInternal.hh" /* ZSTD_DCtx */
#include "ZcompZsDecompressBlock.hh"	/* ZSTD_decompBlock_impl */

#if defined(ZSTD_LEGACY_SUPPORT) && (ZSTD_LEGACY_SUPPORT >= 1)
#include "../legacy/zstd_legacy.h"
#endif

/*************************************
 * Multiple DDicts Hashset internals *
 *************************************/

#define DDICT_SET_MAX_LOAD_CNT_MULT 4
#define DDICT_SET_MAX_LOAD_SIZE_MULT \
  3 /* These two constants represent SIZE_MULT/COUNT_MULT load factor without using a float. \
     * Currently, that means a 0.75 load factor. \
     * So, if count * COUNT_MULT / size * SIZE_MULT != 0, then we've exceeded \
     * the load factor of the ddict hash set. \
     */

#define DDICT_SET_BASE_SIZE 64
#define DDICT_HASHSET_RESIZE_FACTOR 2

size_t ZSTD_estimateDCtxSize(void) { return sizeof(ZSTD_DCtx); }

static size_t ZSTD_startingInputLength(ZSTD_format_e format)
{
  size_t const startingInputLength = ZSTD_FRAMEHEADERSIZE_PREFIX(format);
  /* only supports formats ZSTD_f_zstd1 and ZSTD_f_zstd1_magicless */
  assert((format == ZSTD_f_zstd1) || (format == ZSTD_f_zstd1_magicless));
  return startingInputLength;
}

static void ZSTD_DCtx_resetParameters(ZSTD_DCtx *dctx)
{
  assert(dctx->streamStage == zdss_init);
  dctx->format = ZSTD_f_zstd1;
  dctx->maxWindowSize = ZSTD_MAXWINDOWSIZE_DEFAULT;
  dctx->outBufferMode = ZSTD_bm_buffered;
  dctx->forceIgnoreChecksum = ZSTD_d_validateChecksum;
  dctx->refMultipleDDicts = ZSTD_rmd_refSingleDDict;
  dctx->disableHufAsm = 0;
  dctx->maxBlockSizeParam = 0;
}

static void ZSTD_initDCtx_internal(ZSTD_DCtx *dctx)
{
  dctx->staticSize = 0;
  dctx->ddict = NULL;
  dctx->ddictLocal = NULL;
  dctx->dictEnd = NULL;
  dctx->ddictIsCold = 0;
  dctx->dictUses = ZSTD_dont_use;
  dctx->inBuff = NULL;
  dctx->inBuffSize = 0;
  dctx->outBuffSize = 0;
  dctx->streamStage = zdss_init;
#if defined(ZSTD_LEGACY_SUPPORT) && (ZSTD_LEGACY_SUPPORT >= 1)
  dctx->legacyContext = NULL;
  dctx->previousLegacyVersion = 0;
#endif
  dctx->noForwardProgress = 0;
  dctx->oversizedDuration = 0;
  dctx->isFrameDecompression = 1;
#if DYNAMIC_BMI2
  dctx->bmi2 = ZSTD_cpuSupportsBmi2();
#endif
  dctx->ddictSet = NULL;
  ZSTD_DCtx_resetParameters(dctx);
#ifdef FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION
  dctx->dictContentEndForFuzzing = NULL;
#endif
}

ZSTD_DCtx *ZSTD_initStaticDCtx(void *workspace, size_t workspaceSize)
{
  ZSTD_DCtx *const dctx = (ZSTD_DCtx *)workspace;

  if ((size_t)workspace & 7) return NULL;	      /* 8-aligned */
  if (workspaceSize < sizeof(ZSTD_DCtx)) return NULL; /* minimum size */

  ZSTD_initDCtx_internal(dctx);
  dctx->staticSize = workspaceSize;
  dctx->inBuff = (char *)(dctx + 1);
  return dctx;
}

/*-*************************************************************
 *   Frame header decoding
 ***************************************************************/

/** ZSTD_frameHeaderSize_impl() :
 *  srcSize must be large enough to reach header size fields.
 *  note : only works for formats ZSTD_f_zstd1 and ZSTD_f_zstd1_magicless.
 * @return : size of the Frame Header
 *           or an error code, which can be tested with ZSTD_isError() */
static size_t ZSTD_frameHeaderSize_impl(const void *src, size_t srcSize, ZSTD_format_e format)
{
  size_t const minInputSize = ZSTD_startingInputLength(format);
  RETURN_ERROR_IF(srcSize < minInputSize, srcSize_wrong, "");

  {
    BYTE const fhd = ((const BYTE *)src)[minInputSize - 1];
    U32 const  dictID = fhd & 3;
    U32 const  singleSegment = (fhd >> 5) & 1;
    U32 const  fcsId = fhd >> 6;
    return minInputSize + !singleSegment + ZSTD_did_fieldSize[dictID] +
      ZSTD_fcs_fieldSize[fcsId] + (singleSegment && !fcsId);
  }
}

/** ZSTD_getFrameHeader_advanced() :
 *  decode Frame Header, or require larger `srcSize`.
 *  note : only works for formats ZSTD_f_zstd1 and ZSTD_f_zstd1_magicless
 * @return : 0, `zfhPtr` is correctly filled,
 *          >0, `srcSize` is too small, value is wanted `srcSize` amount,
 **           or an error code, which can be tested using ZSTD_isError() */
size_t ZSTD_getFrameHeader_advanced(
  ZSTD_FrameHeader *zfhPtr, const void *src, size_t srcSize, ZSTD_format_e format)
{
  const BYTE  *ip = (const BYTE *)src;
  size_t const minInputSize = ZSTD_startingInputLength(format);

  DEBUGLOG(
    5, "ZSTD_getFrameHeader_advanced: minInputSize = %zu, srcSize = %zu", minInputSize,
    srcSize);

  if (srcSize > 0) {
    /* note : technically could be considered an assert(), since it's an invalid entry */
    RETURN_ERROR_IF(src == NULL, GENERIC, "invalid parameter : src==NULL, but srcSize>0");
  }
  if (srcSize < minInputSize) {
    if (srcSize > 0 && format != ZSTD_f_zstd1_magicless) {
      /* when receiving less than @minInputSize bytes,
       * control these bytes at least correspond to a supported magic number
       * in order to error out early if they don't.
       **/
      size_t const  toCopy = MIN(4, srcSize);
      unsigned char hbuf[4];
      MEM_writeLE32(hbuf, ZSTD_MAGICNUMBER);
      assert(src != NULL);
      ZSTD_memcpy(hbuf, src, toCopy);
      if (MEM_readLE32(hbuf) != ZSTD_MAGICNUMBER) {
	/* not a zstd frame : let's check if it's a skippable frame */
	MEM_writeLE32(hbuf, ZSTD_MAGIC_SKIPPABLE_START);
	ZSTD_memcpy(hbuf, src, toCopy);
	if ((MEM_readLE32(hbuf) & ZSTD_MAGIC_SKIPPABLE_MASK) != ZSTD_MAGIC_SKIPPABLE_START) {
	  RETURN_ERROR(
	    prefix_unknown, "first bytes don't correspond to any supported magic number");
	}
      }
    }
    return minInputSize;
  }

  ZSTD_memset(zfhPtr, 0, sizeof(*zfhPtr)); /* not strictly necessary, but static analyzers may
					      not understand that zfhPtr will be read only if
					      return value is zero, since they are 2 different
					      signals */
  if ((format != ZSTD_f_zstd1_magicless) && (MEM_readLE32(src) != ZSTD_MAGICNUMBER)) {
    if ((MEM_readLE32(src) & ZSTD_MAGIC_SKIPPABLE_MASK) == ZSTD_MAGIC_SKIPPABLE_START) {
      /* skippable frame */
      if (srcSize < ZSTD_SKIPPABLEHEADERSIZE)
	return ZSTD_SKIPPABLEHEADERSIZE; /* magic number + frame length */
      ZSTD_memset(zfhPtr, 0, sizeof(*zfhPtr));
      zfhPtr->frameType = ZSTD_skippableFrame;
      zfhPtr->dictID = MEM_readLE32(src) - ZSTD_MAGIC_SKIPPABLE_START;
      zfhPtr->headerSize = ZSTD_SKIPPABLEHEADERSIZE;
      zfhPtr->frameContentSize = MEM_readLE32((const char *)src + ZSTD_FRAMEIDSIZE);
      return 0;
    }
    RETURN_ERROR(prefix_unknown, "");
  }

  /* ensure there is enough `srcSize` to fully read/decode frame header */
  {
    size_t const fhsize = ZSTD_frameHeaderSize_impl(src, srcSize, format);
    if (srcSize < fhsize) return fhsize;
    zfhPtr->headerSize = (U32)fhsize;
  }

  {
    BYTE const fhdByte = ip[minInputSize - 1];
    size_t     pos = minInputSize;
    U32 const  dictIDSizeCode = fhdByte & 3;
    U32 const  checksumFlag = (fhdByte >> 2) & 1;
    U32 const  singleSegment = (fhdByte >> 5) & 1;
    U32 const  fcsID = fhdByte >> 6;
    U64	       windowSize = 0;
    U32	       dictID = 0;
    U64	       frameContentSize = ZSTD_CONTENTSIZE_UNKNOWN;
    RETURN_ERROR_IF((fhdByte & 0x08) != 0, frameParam_unsup, "reserved bits, must be zero");

    if (!singleSegment) {
      BYTE const wlByte = ip[pos++];
      U32 const	 windowLog = (wlByte >> 3) + ZSTD_WINDOWLOG_ABSOLUTEMIN;
      RETURN_ERROR_IF(windowLog > ZSTD_WINDOWLOG_MAX, frameWindowTooBig, "");
      windowSize = (1ULL << windowLog);
      windowSize += (windowSize >> 3) * (wlByte & 7);
    }
    switch (dictIDSizeCode) {
    default:
      assert(0); /* impossible */
      ZSTD_FALLTHROUGH;
    case 0:
      break;
    case 1:
      dictID = ip[pos];
      pos++;
      break;
    case 2:
      dictID = MEM_readLE16(ip + pos);
      pos += 2;
      break;
    case 3:
      dictID = MEM_readLE32(ip + pos);
      pos += 4;
      break;
    }
    switch (fcsID) {
    default:
      assert(0); /* impossible */
      ZSTD_FALLTHROUGH;
    case 0:
      if (singleSegment) frameContentSize = ip[pos];
      break;
    case 1:
      frameContentSize = MEM_readLE16(ip + pos) + 256;
      break;
    case 2:
      frameContentSize = MEM_readLE32(ip + pos);
      break;
    case 3:
      frameContentSize = MEM_readLE64(ip + pos);
      break;
    }
    if (singleSegment) windowSize = frameContentSize;

    zfhPtr->frameType = ZSTD_frame;
    zfhPtr->frameContentSize = frameContentSize;
    zfhPtr->windowSize = windowSize;
    zfhPtr->blockSizeMax = (unsigned)MIN(windowSize, ZSTD_BLOCKSIZE_MAX);
    zfhPtr->dictID = dictID;
    zfhPtr->checksumFlag = checksumFlag;
  }
  return 0;
}

/** ZSTD_getFrameHeader() :
 *  decode Frame Header, or require larger `srcSize`.
 *  note : this function does not consume input, it only reads it.
 * @return : 0, `zfhPtr` is correctly filled,
 *          >0, `srcSize` is too small, value is wanted `srcSize` amount,
 *           or an error code, which can be tested using ZSTD_isError() */
size_t ZSTD_getFrameHeader(ZSTD_FrameHeader *zfhPtr, const void *src, size_t srcSize)
{ return ZSTD_getFrameHeader_advanced(zfhPtr, src, srcSize, ZSTD_f_zstd1); }

static size_t readSkippableFrameSize(void const *src, size_t srcSize)
{
  size_t const skippableHeaderSize = ZSTD_SKIPPABLEHEADERSIZE;
  U32	       sizeU32;

  RETURN_ERROR_IF(srcSize < ZSTD_SKIPPABLEHEADERSIZE, srcSize_wrong, "");

  sizeU32 = MEM_readLE32((BYTE const *)src + ZSTD_FRAMEIDSIZE);
  RETURN_ERROR_IF((U32)(sizeU32 + ZSTD_SKIPPABLEHEADERSIZE) < sizeU32, frameParam_unsup, "");
  {
    size_t const skippableSize = skippableHeaderSize + sizeU32;
    RETURN_ERROR_IF(skippableSize > srcSize, srcSize_wrong, "");
    return skippableSize;
  }
}

static ZSTD_frameSizeInfo ZSTD_errorFrameSizeInfo(size_t ret)
{
  ZSTD_frameSizeInfo frameSizeInfo;
  frameSizeInfo.compressedSize = ret;
  frameSizeInfo.decompressedBound = ZSTD_CONTENTSIZE_ERROR;
  return frameSizeInfo;
}

static ZSTD_frameSizeInfo
ZSTD_findFrameSizeInfo(const void *src, size_t srcSize, ZSTD_format_e format)
{
  ZSTD_frameSizeInfo frameSizeInfo;
  ZSTD_memset(&frameSizeInfo, 0, sizeof(ZSTD_frameSizeInfo));

#if defined(ZSTD_LEGACY_SUPPORT) && (ZSTD_LEGACY_SUPPORT >= 1)
  if (format == ZSTD_f_zstd1 && ZSTD_isLegacy(src, srcSize))
    return ZSTD_findFrameSizeInfoLegacy(src, srcSize);
#endif

  if (format == ZSTD_f_zstd1 && (srcSize >= ZSTD_SKIPPABLEHEADERSIZE) &&
    (MEM_readLE32(src) & ZSTD_MAGIC_SKIPPABLE_MASK) == ZSTD_MAGIC_SKIPPABLE_START) {
    frameSizeInfo.compressedSize = readSkippableFrameSize(src, srcSize);
    assert(
      ZSTD_isError(frameSizeInfo.compressedSize) || frameSizeInfo.compressedSize <= srcSize);
    return frameSizeInfo;
  } else {
    const BYTE	     *ip = (const BYTE *)src;
    const BYTE *const ipstart = ip;
    size_t	      remainingSize = srcSize;
    size_t	      nbBlocks = 0;
    ZSTD_FrameHeader  zfh;

    /* Extract Frame Header */
    {
      size_t const ret = ZSTD_getFrameHeader_advanced(&zfh, src, srcSize, format);
      if (ZSTD_isError(ret)) return ZSTD_errorFrameSizeInfo(ret);
      if (ret > 0) return ZSTD_errorFrameSizeInfo(ERROR(srcSize_wrong));
    }

    ip += zfh.headerSize;
    remainingSize -= zfh.headerSize;

    /* Iterate over each block */
    while (1) {
      blockProperties_t blockProperties;
      size_t const	cBlockSize = ZSTD_getcBlockSize(ip, remainingSize, &blockProperties);
      if (ZSTD_isError(cBlockSize)) return ZSTD_errorFrameSizeInfo(cBlockSize);

      if (ZSTD_blockHeaderSize + cBlockSize > remainingSize)
	return ZSTD_errorFrameSizeInfo(ERROR(srcSize_wrong));

      ip += ZSTD_blockHeaderSize + cBlockSize;
      remainingSize -= ZSTD_blockHeaderSize + cBlockSize;
      nbBlocks++;

      if (blockProperties.lastBlock) break;
    }

    /* Final frame content checksum */
    if (zfh.checksumFlag) {
      if (remainingSize < 4) return ZSTD_errorFrameSizeInfo(ERROR(srcSize_wrong));
      ip += 4;
    }

    frameSizeInfo.nbBlocks = nbBlocks;
    frameSizeInfo.compressedSize = (size_t)(ip - ipstart);
    frameSizeInfo.decompressedBound = (zfh.frameContentSize != ZSTD_CONTENTSIZE_UNKNOWN) ?
      zfh.frameContentSize :
      (unsigned long long)nbBlocks * zfh.blockSizeMax;
    return frameSizeInfo;
  }
}

/*-*************************************************************
 *   Frame decoding
 ***************************************************************/

static size_t ZSTD_copyRawBlock(void *dst, size_t dstCapacity, const void *src, size_t srcSize)
{
  DEBUGLOG(5, "ZSTD_copyRawBlock");
  RETURN_ERROR_IF(srcSize > dstCapacity, dstSize_tooSmall, "");
  if (dst == NULL) {
    if (srcSize == 0) return 0;
    RETURN_ERROR(dstBuffer_null, "");
  }
  ZSTD_memmove(dst, src, srcSize);
  return srcSize;
}

static size_t ZSTD_setRleBlock(void *dst, size_t dstCapacity, BYTE b, size_t regenSize)
{
  RETURN_ERROR_IF(regenSize > dstCapacity, dstSize_tooSmall, "");
  if (dst == NULL) {
    if (regenSize == 0) return 0;
    RETURN_ERROR(dstBuffer_null, "");
  }
  ZSTD_memset(dst, b, regenSize);
  return regenSize;
}

static void beginDecode(ZSTD_DCtx *dctx)
{
  assert(dctx != NULL);
#if ZSTD_TRACE
  dctx->traceCtx = (ZSTD_trace_decompress_begin != NULL) ? ZSTD_trace_decompress_begin(dctx) :
							   0;
#endif
  dctx->expected = ZSTD_startingInputLength(dctx->format); /* dctx->format must be properly set
							    */
  dctx->stage = ZSTDds_getFrameHeaderSize;
  dctx->processedCSize = 0;
  dctx->decodedSize = 0;
  dctx->previousDstEnd = NULL;
  dctx->prefixStart = NULL;
  dctx->virtualStart = NULL;
  dctx->dictEnd = NULL;
  dctx->entropy.hufTable[0] =
    (HUF_DTable)((ZSTD_HUFFDTABLE_CAPACITY_LOG) * 0x1000001); /* cover both little and big
								 endian */
  dctx->litEntropy = dctx->fseEntropy = 0;
  dctx->dictID = 0;
  dctx->bType = bt_reserved;
  dctx->isFrameDecompression = 1;
  ZSTD_STATIC_ASSERT(sizeof(dctx->entropy.rep) == sizeof(repStartValue));
  ZSTD_memcpy(dctx->entropy.rep, repStartValue, sizeof(repStartValue)); /* initial repcodes */
  dctx->LLTptr = dctx->entropy.LLTable;
  dctx->MLTptr = dctx->entropy.MLTable;
  dctx->OFTptr = dctx->entropy.OFTable;
  dctx->HUFptr = dctx->entropy.hufTable;
}

#define CHECK_DBOUNDS(p, v) \
  { \
    RETURN_ERROR_IF(!ZSTD_dParam_withinBounds(p, v), paramRange, ""); \
  }

// Decode exactly one frame. The adapter supplies the validated header and output limit.
size_t ZcompZsDecode(
  ZSTD_DCtx *dctx, void *dst, size_t dstCapacity, const void *src, size_t srcSize,
  const ZSTD_FrameHeader &header)
{
  beginDecode(dctx);
  dctx->previousDstEnd = dst;
  dctx->prefixStart = dst;
  dctx->virtualStart = dst;
  dctx->fParams = header;
  dctx->validateChecksum = header.checksumFlag != 0;
  if (dctx->validateChecksum) XXH64_reset(&dctx->xxhState, 0);

  const BYTE *ip = (const BYTE *)src + header.headerSize;
  size_t      remaining = srcSize - header.headerSize;
  BYTE	     *out = (BYTE *)dst;
  size_t      produced = 0;
  for (;;) {
    blockProperties_t properties;
    const size_t      size = ZSTD_getcBlockSize(ip, remaining, &properties);
    if (ZSTD_isError(size)) return size;
    ip += ZSTD_blockHeaderSize;
    remaining -= ZSTD_blockHeaderSize;
    RETURN_ERROR_IF(size > remaining, srcSize_wrong, "");
    RETURN_ERROR_IF(
      properties.origSize > header.blockSizeMax, corrupt, "block exceeds frame block size");

    size_t decoded;
    switch (properties.blockType) {
    case bt_compressed:
      decoded = ZSTD_decompBlock_impl(
	dctx, out + produced, dstCapacity - produced, ip, size, not_streaming);
      break;
    case bt_raw:
      decoded = ZSTD_copyRawBlock(out + produced, dstCapacity - produced, ip, size);
      break;
    case bt_rle:
      decoded =
	ZSTD_setRleBlock(out + produced, dstCapacity - produced, *ip, properties.origSize);
      break;
    default:
      RETURN_ERROR(corrupt, "");
    }
    if (ZSTD_isError(decoded)) return decoded;
    RETURN_ERROR_IF(decoded > header.blockSizeMax, corrupt, "");
    if (dctx->validateChecksum) XXH64_update(&dctx->xxhState, out + produced, decoded);
    produced += decoded;
    ip += size;
    remaining -= size;
    if (properties.lastBlock) break;
  }
  if (dctx->validateChecksum) {
    RETURN_ERROR_IF(remaining != 4, srcSize_wrong, "");
    RETURN_ERROR_IF((U32)XXH64_digest(&dctx->xxhState) != MEM_readLE32(ip), checksum_wrong, "");
  } else {
    RETURN_ERROR_IF(remaining != 0, srcSize_wrong, "");
  }
  return produced;
}

unsigned long long ZcompZsDecodeLen(const void *src, size_t srcSize)
{
  const ZSTD_frameSizeInfo info = ZSTD_findFrameSizeInfo(src, srcSize, ZSTD_f_zstd1);
  if (info.compressedSize != srcSize) return ZSTD_CONTENTSIZE_ERROR;
  return info.decompressedBound;
}

void ZcompZsResetDCtx(ZSTD_DCtx *dctx)
{
  dctx->previousDstEnd = NULL;
  dctx->prefixStart = NULL;
  dctx->virtualStart = NULL;
  dctx->dictEnd = NULL;
  dctx->litPtr = NULL;
  dctx->litBuffer = NULL;
  dctx->litBufferEnd = NULL;
}
