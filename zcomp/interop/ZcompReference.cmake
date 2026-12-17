if(TARGET ZcompReference)
  return()
endif()

include(FetchContent)
FetchContent_Declare(zcomp_peer_snappy
  URL https://codeload.github.com/zeevt/csnappy/tar.gz/21b8430e9b22bba68c2e2bb882d45fd80cfe4328
  URL_HASH SHA256=9d50baab1b09134dc9feaa91b9adacad8a8a64c22fd0a9c88f38c0d97f85c44c
  DOWNLOAD_EXTRACT_TIMESTAMP FALSE
  SOURCE_SUBDIR zcomp-unused)
FetchContent_Declare(zcomp_peer_lz4
  URL https://codeload.github.com/lz4/lz4/tar.gz/ebb370ca83af193212df4dcbadcc5d87bc0de2f0
  URL_HASH SHA256=eb1a93e934d4fd29df6e2061ba0bf447568561764d758f4a5662c0e29370ffa9
  DOWNLOAD_EXTRACT_TIMESTAMP FALSE
  SOURCE_SUBDIR zcomp-unused)
FetchContent_Declare(zcomp_peer_zstd
  URL https://codeload.github.com/facebook/zstd/tar.gz/f8745da6ff1ad1e7bab384bd1f9d742439278e99
  URL_HASH SHA256=4b0bd1f0cfb25e61b9103c35f27395530ff5b4c0d2513a00fd745849e85ea52c
  DOWNLOAD_EXTRACT_TIMESTAMP FALSE
  SOURCE_SUBDIR zcomp-unused)
FetchContent_MakeAvailable(zcomp_peer_snappy zcomp_peer_lz4 zcomp_peer_zstd)

set(snappy "${zcomp_peer_snappy_SOURCE_DIR}")
set(lz4 "${zcomp_peer_lz4_SOURCE_DIR}/lib")
set(zstd "${zcomp_peer_zstd_SOURCE_DIR}/lib")
file(GLOB zstd_sources "${zstd}/common/*.c" "${zstd}/compress/*.c" "${zstd}/decompress/*.c")
add_library(ZcompReference STATIC EXCLUDE_FROM_ALL
  "${CMAKE_CURRENT_LIST_DIR}/zcompreference.cc"
  "${snappy}/csnappy_compress.c" "${snappy}/csnappy_decompress.c"
  "${lz4}/lz4.c" "${lz4}/lz4frame.c" "${lz4}/lz4hc.c" "${lz4}/xxhash.c"
  ${zstd_sources})
target_compile_definitions(ZcompReference PRIVATE ZSTD_DISABLE_ASM)
target_include_directories(ZcompReference PRIVATE "${snappy}" "${lz4}" "${zstd}")
target_link_libraries(ZcompReference PUBLIC Zi)
z_target_build_options(ZcompReference)
