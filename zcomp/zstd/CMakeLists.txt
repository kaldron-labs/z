z_add_comp_plugin(zstd
  ZcompZstd.cc
  ZcompZsCommon.cc
  ZcompZsCompress.cc
  ZcompZsCompressLiterals.cc
  ZcompZsCompressSequences.cc
  ZcompZsCompressSuperblock.cc
  ZcompZsDecompress.cc
  ZcompZsDecompressBlock.cc
  ZcompZsDoubleFast.cc
  ZcompZsEntropyCommon.cc
  ZcompZsFseCompress.cc
  ZcompZsFseDecompress.cc
  ZcompZsHist.cc
  ZcompZsHufCompress.cc
  ZcompZsHufDecompress.cc
  ZcompZsPreSplit.cc
  ZcompZsXxhash.cc
)
target_compile_definitions(Zcomp_zstd PRIVATE
  ZSTD_DISABLE_ASM=1 ZSTD_TRACE=0)
