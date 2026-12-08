if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND (Z_COVERAGE OR Z_PROFILING))
  # LLD preserves Clang's associative COFF coverage sections across COMDATs.
  add_link_options(-fuse-ld=lld)
  if(Z_PROFILING AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64)$")
    enable_language(ASM)
    add_library(z_mingw_gprof OBJECT mingw/clang-gprof.S)
    link_libraries("$<BUILD_INTERFACE:$<TARGET_OBJECTS:z_mingw_gprof>>")
  endif()
endif()

if(Z_COVERAGE)
  set(clang_coverage_link -fprofile-instr-generate)
  if(MINGW AND Z_CLANG_PROFILE_LIBRARY)
    link_libraries("$<BUILD_INTERFACE:${Z_CLANG_PROFILE_LIBRARY}>")
    unset(clang_coverage_link)
  endif()
  foreach(lang IN ITEMS C CXX)
    add_compile_options(
      "$<$<COMPILE_LANG_AND_ID:${lang},Clang>:-fprofile-instr-generate;-fcoverage-mapping>"
      "$<$<COMPILE_LANG_AND_ID:${lang},GNU>:--coverage>")
    add_link_options(
      "$<$<LINK_LANG_AND_ID:${lang},Clang>:${clang_coverage_link}>"
      "$<$<LINK_LANG_AND_ID:${lang},GNU>:--coverage>")
  endforeach()
endif()
if(Z_PROFILING)
  add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-pg>")
  add_link_options("$<$<LINK_LANGUAGE:C,CXX>:-pg>")
endif()
