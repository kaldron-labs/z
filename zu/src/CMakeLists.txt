z_add_library(Zu
  EXPORTS ZU_EXPORTS
  PC_LIBS_PRIVATE -lm
  SOURCES
    ZuLib.cc
    ZuUTF.cc
    ZuTime.cc
    ZuDateTime.cc
    ZuTest.cc
    ZuDemangle.cc
    zu_decimal.cc
    zu_time.cc
    zu_bitmap.cc
  HEADERS
    ZuLib.hh
    ZuIntrin.hh
    ZuTL.hh
    ZuSeq.hh
    ZuString.hh
    ZuDeduce.hh
    ZuFixed.hh
    ZuArrayFn.hh
    ZuSpan.hh
    ZuArray.hh
    ZuAssert.hh
    ZuBox.hh
    ZuBitmap.hh
    ZuBitfield.hh
    ZuByteSwap.hh
    ZuCmp.hh
    ZuICmp.hh
    ZuFnName.hh
    ZuFmt.hh
    ZuFP.hh
    ZuFP_.hh
    ZuHash.hh
    ZuID.hh
    ZuInvoke.hh
    ZuInt.hh
    ZuLargest.hh
    ZuDemangle.hh
    ZuTime.hh
    ZuDateTime.hh
    ZuLambdaTraits.hh
    ZuReserved.hh
    ZuSemVer.hh
    ZuObjectTraits.hh
    ZuObject.hh
    ZuPolymorph.hh
    ZuPP.hh
    ZuPrint.hh
    ZuRef.hh
    ZuStdString.hh
    ZuStringFn.hh
    ZuTraits.hh
    ZuTuple.hh
    ZuUnion.hh
    ZuPercent.hh
    Zu_aton.hh
    Zu_ntoa.hh
    ZuDecimalFn.hh
    ZuUTF.hh
    ZuDecimal.hh
    ZuSwitch.hh
    ZuSort.hh
    ZuSearch.hh
    ZuPtr.hh
    ZuNorm.hh
    ZuEquiv.hh
    ZuStruct.hh
    ZuIOResult.hh
    ZuUnroll.hh
    ZuBitStream.hh
    ZuStream.hh
    ZuMostAligned.hh
    ZuVStream.hh
    ZuVArray.hh
    ZuMArray.hh
    ZuIter.hh
    ZuJoin.hh
    ZuBase32.hh
    ZuBase64.hh
    ZuBase64URL.hh
    ZuHex.hh
    ZuMatcher.hh
    ZuDerive.hh
    ZuAlt.hh
    ZuTest.hh
    ZuTestUtil.hh
    ZuElem.hh
    zu_lib.h
    zu_decimal.h
    zu_time.h
    zu_bitmap.h
  PRIVATE_HEADERS
    ZuTokenizer.hh
)
target_link_libraries(Zu PRIVATE m)

if(WIN32)
  if(CMAKE_HOST_WIN32 AND CMAKE_C_COMPILER_ID STREQUAL "Clang")
    get_filename_component(clang_bin "${CMAKE_C_COMPILER}" DIRECTORY)
    # LLVM's resource compiler handles paths with spaces in native Clang installations.
    find_program(Z_LLVM_WINDRES NAMES llvm-windres HINTS "${clang_bin}" REQUIRED)
    set(windres "${Z_LLVM_WINDRES}")
  else()
    find_program(Z_WINDRES NAMES windres REQUIRED)
    set(windres "${Z_WINDRES}")
  endif()
  set(resource_command "${windres}")
  set(resource_input -i "${CMAKE_CURRENT_SOURCE_DIR}/ZuUTF8.rc" -I "${CMAKE_CURRENT_SOURCE_DIR}")
  set(resource_directory "${CMAKE_CURRENT_BINARY_DIR}")
  if(CMAKE_HOST_WIN32 AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
    # GNU windres splits paths with spaces when it invokes the preprocessor.
    get_filename_component(gcc_directory "${CMAKE_C_COMPILER}" DIRECTORY)
    get_filename_component(gcc_name "${CMAKE_C_COMPILER}" NAME)
    list(PREPEND resource_command "${CMAKE_COMMAND}" -E env --modify
      "PATH=path_list_prepend:${gcc_directory}")
    set(resource_input "--preprocessor=${gcc_name}"
      --preprocessor-arg=-E --preprocessor-arg=-xc-header --preprocessor-arg=-DRC_INVOKED
      -i ZuUTF8.rc)
    set(resource_directory "${CMAKE_CURRENT_SOURCE_DIR}")
  endif()
  set(z_utf8_object "${CMAKE_CURRENT_BINARY_DIR}/ZuUTF8.o")
  add_custom_command(OUTPUT "${z_utf8_object}"
    COMMAND ${resource_command} ${resource_input} -O coff -o "${z_utf8_object}"
    DEPENDS ZuUTF8.rc ZuUTF8.manifest
    WORKING_DIRECTORY "${resource_directory}"
    VERBATIM)
  add_custom_target(zu-utf8-manifest ALL DEPENDS "${z_utf8_object}")
  add_dependencies(Zu zu-utf8-manifest)
  install(FILES "${z_utf8_object}" DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    COMPONENT development)
endif()
