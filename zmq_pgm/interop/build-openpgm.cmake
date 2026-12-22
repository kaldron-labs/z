file(REMOVE_RECURSE "${stage}/pgm")
execute_process(COMMAND "${git}" -C "${src}" archive --format=tar
  "--output=${stage}/source.tar" "${pin}" -- . COMMAND_ERROR_IS_FATAL ANY)
file(MAKE_DIRECTORY "${stage}/pgm")
file(ARCHIVE_EXTRACT INPUT "${stage}/source.tar" DESTINATION "${stage}/pgm")
file(REMOVE "${stage}/source.tar")
set(dir "${stage}/pgm")
configure_file("${dir}/openpgm-5.2.pc.in" "${dir}/openpgm-5.3.pc.in" COPYONLY)
function(run)
  execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${dir}" COMMAND_ERROR_IS_FATAL ANY)
endfunction()
run("${autoreconf}" -fi)
run("${CMAKE_COMMAND}" -E env "CC=${cc}" "CFLAGS=${cflags}"
  ./configure "--prefix=${prefix}" --enable-shared --disable-static)
run("${make}" -j4)
run("${make}" install)
run("${CMAKE_COMMAND}" -E env "PKG_CONFIG_LIBDIR=${prefix}/lib/pkgconfig"
  "PKG_CONFIG_PATH=" "${pkgconfig}" --cflags --libs openpgm-5.3)
file(TOUCH "${stage}/done")
