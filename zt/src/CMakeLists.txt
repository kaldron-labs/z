if(NOT Iconv_IS_BUILT_IN)
  set(z_iconv_pc_lib -liconv)
endif()
z_add_library(Zt
  EXPORTS ZT_EXPORTS
  PC_REQUIRES libpcre
  PC_LIBS ${z_iconv_pc_lib}
  SOURCES
    ZtLib.cc
    ZtRegex.cc
    ZtString.cc
    ZtHexDump.cc
    ZtTimeZone.cc
    ZtDemangle.cc
    ZtcRAGMap.cc
  HEADERS
    ZtArray.hh
    ZtScratch.hh
    ZtBuiltin.hh
    ZtBitWindow.hh
    ZtEnum.hh
    ZtIconv.hh
    ZtLib.hh
    ZtPlatform.hh
    ZtRegex.hh
    ZtString.hh
    ZtHexDump.hh
    ZtWindow.hh
    ZtBitmap.hh
    ZtFmt.hh
    ZtScanBool.hh
    ZtCase.hh
    ZtTimeZone.hh
    ZtQuote.hh
    ZtBytesFmt.hh
    ZtcRAGMap.hh
  PRIVATE_HEADERS
    ZtDemangle.hh
)
target_link_libraries(Zt PUBLIC PkgConfig::ZPCRE Iconv::Iconv)
