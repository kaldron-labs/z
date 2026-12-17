function(z_target_build_options target)
  # Large C++ translation units can exhaust GCC's compiler heap on build hosts.
  set(gcc_options -fstrict-aliasing -Wno-class-memaccess -Wno-non-template-friend
    -Wno-enum-compare -Wno-deprecated-enum-enum-conversion -Wno-int-in-bool-context -Wno-unused-value
    --param=ggc-min-expand=30)
  set(clang_options -fconstexpr-steps=10000000 -Wno-unused-private-field
    -Wno-deprecated-enum-enum-conversion -Wno-deprecated-enum-compare
    -Wno-deprecated-anon-enum-enum-conversion -Wno-defaulted-function-deleted
    -Wno-unknown-warning-option -Wno-ignored-optimization-argument
    -Wno-int-in-bool-context -Wno-varargs
    -Wno-unneeded-internal-declaration)
  target_compile_options("${target}" PRIVATE
    -Wall -Wno-parentheses -Wno-sign-compare -Wno-unused-function
    -Wno-empty-body -Wno-misleading-indentation
    -fno-math-errno -fno-trapping-math -fno-rounding-math
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-invalid-offsetof>
    $<$<CXX_COMPILER_ID:GNU>:-fno-signaling-nans>
    "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:${gcc_options}>"
    $<$<AND:$<COMPILE_LANG_AND_ID:CXX,GNU>,$<VERSION_GREATER_EQUAL:$<CXX_COMPILER_VERSION>,16>>:-Wno-sfinae-incomplete>
    "$<$<COMPILE_LANG_AND_ID:CXX,Clang>:${clang_options}>"
    $<$<CONFIG:Release>:-g>
    $<$<COMPILE_LANGUAGE:CXX>:-ftemplate-backtrace-limit=0>)
  target_compile_definitions("${target}" PRIVATE _REENTRANT _GNU_SOURCE)
  if(ZBuildDebug)
    target_compile_definitions("${target}" PRIVATE ZDEBUG)
  endif()
  if(Z_CPU_BASELINE)
    target_compile_options("${target}" PRIVATE "-march=${Z_CPU_BASELINE}")
  endif()
  if(Z_ASAN)
    target_compile_options("${target}" PRIVATE -O1 -g -fsanitize=address -fno-omit-frame-pointer)
    target_link_options("${target}" PRIVATE -fsanitize=address)
  endif()
  if(WIN32)
    target_compile_definitions("${target}" PRIVATE UNICODE)
    target_link_options("${target}" PRIVATE LINKER:--enable-auto-import)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|i.86)$")
      target_compile_options("${target}" PRIVATE -mstackrealign)
    endif()
  else()
    set_target_properties("${target}" PROPERTIES C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden)
    target_link_options("${target}" PRIVATE LINKER:--compress-debug-sections=zstd)
  endif()
endfunction()

function(z_stage_header header)
  get_filename_component(source "${header}" ABSOLUTE)
  if(NOT EXISTS "${source}")
    message(FATAL_ERROR "Cannot stage missing header: ${source}")
  endif()
  get_filename_component(name "${source}" NAME)
  set(destination "${Z_BUILD_INCLUDE}/zof/${name}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}" "${destination}")
  if(IS_SYMLINK "${destination}")
    file(READ_SYMLINK "${destination}" linked_source)
    if(NOT CMAKE_HOST_WIN32 AND linked_source STREQUAL source)
      return()
    endif()
    file(REMOVE "${destination}")
  endif()
  if(EXISTS "${destination}")
    # Keep existing copies stable. A content change must invalidate dependents
    # even if the source was restored with an older timestamp.
    configure_file("${source}" "${destination}" COPYONLY)
    return()
  endif()
  # On Windows, Ninja can read the symlink's timestamp instead of its target's.
  if(NOT CMAKE_HOST_WIN32)
    file(CREATE_LINK "${source}" "${destination}" SYMBOLIC RESULT link_result)
    if(link_result STREQUAL "0")
      return()
    endif()
  endif()
  file(COPY "${source}" DESTINATION "${Z_BUILD_INCLUDE}/zof")
endfunction()

function(z_add_library target)
  cmake_parse_arguments(PARSE_ARGV 1 lib "" "EXPORTS"
    "SOURCES;HEADERS;PRIVATE_HEADERS;PC_REQUIRES;PC_REQUIRES_PRIVATE;PC_LIBS;PC_LIBS_PRIVATE")
  add_library("${target}" SHARED ${lib_SOURCES})
  add_library("Z::${Z_COMPONENT}" ALIAS "${target}")
  list(JOIN Z_PUBLIC_${Z_COMPONENT} "," public_components)
  set_property(GLOBAL APPEND PROPERTY Z_PACKAGE_LIBRARIES
    "${Z_COMPONENT}\t${target}\t${public_components}\n")
  set_target_properties("${target}" PROPERTIES EXPORT_NAME "${Z_COMPONENT}")
  z_target_build_options("${target}")
  target_compile_definitions("${target}" PRIVATE "${lib_EXPORTS}")
  target_compile_features("${target}" PUBLIC cxx_std_23)
  if(Z_COMPONENT STREQUAL "u")
    if(ZBuildDebug)
      target_compile_definitions("${target}" INTERFACE ZDEBUG)
    endif()
    if(Z_ASAN)
      target_link_options("${target}" INTERFACE -fsanitize=address)
    endif()
  endif()
  target_include_directories("${target}" PUBLIC
    "$<BUILD_INTERFACE:${Z_BUILD_INCLUDE}>" "$<BUILD_INTERFACE:${Z_BUILD_INCLUDE}/zof>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>" "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/zof>")
  if(WIN32)
    target_compile_definitions("${target}" PUBLIC UNICODE)
  else()
    set_target_properties("${target}" PROPERTIES
      OUTPUT_NAME "${target}-${PROJECT_VERSION}" INSTALL_RPATH "$ORIGIN")
  endif()
  foreach(dependency IN LISTS Z_PUBLIC_${Z_COMPONENT})
    target_link_libraries("${target}" PUBLIC "Z::${dependency}")
  endforeach()
  foreach(dependency IN LISTS Z_PRIVATE_${Z_COMPONENT})
    target_link_libraries("${target}" PRIVATE "Z::${dependency}")
  endforeach()
  foreach(header IN LISTS lib_HEADERS lib_PRIVATE_HEADERS)
    z_stage_header("${header}")
  endforeach()
  install(FILES ${lib_HEADERS} DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/zof"
    COMPONENT development)
  install(TARGETS "${target}" EXPORT zofTargets
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT "runtime-${Z_COMPONENT}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT "runtime-${Z_COMPONENT}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT development)
  if(NOT WIN32)
    install(CODE "
      set(libdir \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}\")
      file(MAKE_DIRECTORY \"\${libdir}\")
      file(CREATE_LINK \"$<TARGET_FILE_NAME:${target}>\" \"\${libdir}/lib${target}.so\" SYMBOLIC)
    " COMPONENT development)
  endif()
  z_install_pkg_config("${target}" "${lib_PC_REQUIRES}" "${lib_PC_REQUIRES_PRIVATE}"
    "${lib_PC_LIBS}" "${lib_PC_LIBS_PRIVATE}")
endfunction()

function(z_add_comp_plugin codec)
  set(target "Zcomp_${codec}")
  add_library("${target}" MODULE ${ARGN})
  z_target_build_options("${target}")
  target_link_libraries("${target}" PRIVATE Z::comp)
  if(WIN32)
    set_target_properties("${target}" PROPERTIES
      PREFIX "" WINDOWS_EXPORT_ALL_SYMBOLS OFF
      LIBRARY_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
    install(TARGETS "${target}" LIBRARY DESTINATION "${CMAKE_INSTALL_BINDIR}"
      COMPONENT "${Z_COMPONENT}")
  else()
    set(map "${PROJECT_SOURCE_DIR}/zcomp/src/plugin.map")
    set_target_properties("${target}" PROPERTIES
      INSTALL_RPATH "$ORIGIN"
      LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/lib")
    target_link_options("${target}" PRIVATE "LINKER:--version-script,${map}")
    # Instrumented modules resolve sanitizer symbols from the host executable.
    if(NOT Z_ASAN)
      target_link_options("${target}" PRIVATE LINKER:--no-undefined)
    endif()
    set_property(TARGET "${target}" APPEND PROPERTY LINK_DEPENDS "${map}")
    install(TARGETS "${target}" LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
      COMPONENT "${Z_COMPONENT}")
  endif()
  install(FILES LICENSE NOTICE.txt UPSTREAM.md
    DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/zof/zcomp/${codec}"
    COMPONENT "${Z_COMPONENT}")
endfunction()

function(z_install_pkg_config target requires requires_private libs libs_private)
  foreach(dependency IN LISTS Z_PUBLIC_${Z_COMPONENT})
    get_target_property(library "Z::${dependency}" ALIASED_TARGET)
    list(APPEND requires "${library} = ${PROJECT_VERSION}")
  endforeach()
  foreach(dependency IN LISTS Z_PRIVATE_${Z_COMPONENT})
    get_target_property(library "Z::${dependency}" ALIASED_TARGET)
    list(APPEND requires_private "${library} = ${PROJECT_VERSION}")
  endforeach()
  file(RELATIVE_PATH pc_to_prefix "${CMAKE_INSTALL_FULL_LIBDIR}/pkgconfig" "${CMAKE_INSTALL_PREFIX}")
  set(pc_libdir "${CMAKE_INSTALL_LIBDIR}")
  if(NOT IS_ABSOLUTE "${pc_libdir}")
    set(pc_libdir "\${prefix}/${pc_libdir}")
  endif()
  set(pc_includedir "${CMAKE_INSTALL_INCLUDEDIR}")
  if(NOT IS_ABSOLUTE "${pc_includedir}")
    set(pc_includedir "\${prefix}/${pc_includedir}")
  endif()
  set(pc_cflags "")
  if(Z_COMPONENT STREQUAL "u")
    if(WIN32)
      list(APPEND pc_cflags -DUNICODE)
    endif()
    if(ZBuildDebug)
      list(APPEND pc_cflags -DZDEBUG)
    endif()
    if(Z_ASAN)
      list(APPEND libs -fsanitize=address)
    endif()
  elseif(Z_COMPONENT STREQUAL "df")
    list(APPEND pc_cflags -fwrapv)
  endif()
  list(JOIN requires ", " pc_requires)
  list(JOIN requires_private ", " pc_requires_private)
  list(JOIN libs " " pc_libs)
  list(JOIN libs_private " " pc_libs_private)
  list(JOIN pc_cflags " " pc_cflags)
  configure_file("${PROJECT_SOURCE_DIR}/cmake/ZLibrary.pc.in" "${target}.pc" @ONLY)
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${target}.pc"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig" COMPONENT development)
endfunction()

function(z_install_programs)
  if(NOT WIN32)
    file(RELATIVE_PATH library_path "${CMAKE_INSTALL_FULL_BINDIR}" "${CMAKE_INSTALL_FULL_LIBDIR}")
    set_target_properties(${ARGN} PROPERTIES INSTALL_RPATH "$ORIGIN/${library_path}")
  endif()
  install(TARGETS ${ARGN} RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    COMPONENT "tools-${Z_COMPONENT}")
endfunction()
