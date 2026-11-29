m4_define([Z_VERSION_], m4_esyscmd([cat VERSION | tr -d '\n']))
AC_INIT([zlib],[Z_VERSION_])
Z_VERSION=Z_VERSION_

AC_CONFIG_MACRO_DIR([m4])
AC_CONFIG_HEADERS(config.h)

AM_INIT_AUTOMAKE([foreign subdir-objects -Wno-portability])

AC_CANONICAL_BUILD
AC_CANONICAL_HOST

AC_LANG([C++])
AC_PROG_CXX
AC_PROG_CC

AC_PATH_PROG([GO], [go])
AM_CONDITIONAL([HAVE_GO], [test -n "$GO"])

# Autoconf may append a standard-mode probe to the compiler command.
# This project manages language modes explicitly.
for z_var in CC CXX; do
  eval "z_compiler=\$$z_var"
  z_clean_compiler=
  for z_arg in $z_compiler; do
    AS_CASE([$z_arg],
      [-std=*], [],
      [-std:*], [],
      [z_clean_compiler="${z_clean_compiler}${z_clean_compiler:+ }$z_arg"])
  done
  eval "$z_var=\$z_clean_compiler"
done

LT_INIT([win32-dll shared disable-static])
LT_LANG([C++])

AS_CASE([$host_os], [linux*], [z_linux=yes], [z_linux=no])
AM_CONDITIONAL([LINUX], [test "$z_linux" = yes])

m4_define([Z_LINUX_FEATURE], [
AC_ARG_ENABLE([$1], AS_HELP_STRING([--enable-$1], [$2 (default: yes on Linux)]),
  [], [AS_TR_SH([enable_$1])=$z_linux])
AS_CASE([$AS_TR_SH([enable_$1])],
  [yes], [AS_IF([test "$z_linux" != yes], [AC_MSG_ERROR([--enable-$1 requires Linux])])],
  [no], [],
  [AC_MSG_ERROR([--enable-$1 requires yes or no])])
AM_CONDITIONAL([$3], [test "$AS_TR_SH([enable_$1])" = yes])
])
Z_LINUX_FEATURE([zutcp], [Build the user-mode TCP stack], [ZUTCP])
Z_LINUX_FEATURE([pkt-xdp], [Build the AF_XDP packet backend], [PKT_XDP])
Z_LINUX_FEATURE([pkt-packet], [Build the AF_PACKET backend], [PKT_PACKET])
AM_CONDITIONAL([ZUTCP_XDP], [test "$enable_zutcp:$enable_pkt_xdp" = yes:yes])
AM_CONDITIONAL([ZUTCP_LINUX_BACKENDS],
  [test "$enable_zutcp:$enable_pkt_xdp:$enable_pkt_packet" = yes:yes:yes])

AS_CASE([" $CPPFLAGS $CXXFLAGS "], [*" -DZDEBUG "*|*" -DZDEBUG="*], [z_debug=yes], [z_debug=no])
AS_IF([test "$z_debug" = yes], [ZBuildDebug=1], [ZBuildDebug=0])
AC_SUBST([ZBuildDebug])
AC_ARG_ENABLE([net-filter],
  AS_HELP_STRING([--enable-net-filter], [Enable Zi network filtering (default: follows ZDEBUG)]),
  [], [enable_net_filter=$z_debug])
AC_ARG_ENABLE([qlog],
  AS_HELP_STRING([--enable-qlog], [Enable QUIC qlog (default: follows ZDEBUG)]),
  [], [enable_qlog=$z_debug])
AS_CASE([$enable_net_filter],
  [yes], [ZiMultiplexFilter=1], [no], [ZiMultiplexFilter=0],
  [AC_MSG_ERROR([--enable-net-filter requires yes or no])])
AS_CASE([$enable_qlog],
  [yes], [ZquicQlog=1], [no], [ZquicQlog=0],
  [AC_MSG_ERROR([--enable-qlog requires yes or no])])
AC_SUBST([ZiMultiplexFilter])
AC_SUBST([ZquicQlog])
AC_CONFIG_FILES([zu/src/ZBuildConfig.hh])
m4_define([Z_OPTIONAL_SDK], [
AC_ARG_WITH([$1], AS_HELP_STRING([--with-$1], [$2 (default: m4_default([$6], [no]))]), [],
  [AS_TR_SH([with_$1])=m4_default([$6], [no])])
AC_ARG_VAR([$3_CFLAGS], [compiler flags for $1])
AC_ARG_VAR([$3_LIBS], [linker flags for $1])
AS_CASE([$AS_TR_SH([with_$1])],
  [yes], [$3_LIBS=${$3_LIBS-"$4"}],
  [no], [$3_CFLAGS=; $3_LIBS=],
  [AC_MSG_ERROR([--with-$1 requires yes or no])])
AM_CONDITIONAL([$5], [test "$AS_TR_SH([with_$1])" = yes])
])
Z_OPTIONAL_SDK([dbus], [Build D-Bus peer fixtures], [DBUS], [-ldbus-1], [HAVE_DBUS])
AS_IF([test "$with_dbus:$z_linux" = yes:no], [AC_MSG_ERROR([D-Bus peer fixtures require Linux])])
Z_OPTIONAL_SDK([brotli], [Enable Brotli TLS certificate compression], [BROTLI],
  [-lbrotlidec -lbrotlienc], [HAVE_BROTLI])
AS_IF([test "$with_brotli" = yes], [ZtlsUseBrotli=1], [ZtlsUseBrotli=0])
AC_SUBST([ZtlsUseBrotli])
Z_OPTIONAL_SDK([flatbuffers-interop], [Build canonical FlatBuffers interop fixtures],
  [FB_INTEROP], [-lflatbuffers], [HAVE_FB_INTEROP])
AC_ARG_VAR([FLATC], [build-machine canonical FlatBuffers schema compiler])
FLATC=${FLATC-flatc}
Z_OPTIONAL_SDK([protobuf-interop], [Build canonical protobuf interop fixtures],
  [PB_INTEROP], [-lprotobuf], [HAVE_PB_INTEROP])

Z_VMAJOR=`echo $Z_VERSION | cut -d. -f1`
Z_VMINOR=`echo $Z_VERSION | cut -d. -f2`
Z_VPATCH=`echo $Z_VERSION | cut -d. -f3`
AC_SUBST([Z_VMAJOR])
AC_SUBST([Z_VMINOR])
AC_SUBST([Z_VPATCH])
AC_CONFIG_FILES([zu/src/ZVersion.hh])

AX_C_VA_LIST_IS_ARRAY

# ensure perl is available
AC_CHECK_PROG(PERL, "perl", "yes", "no")
AS_IF([test ".$PERL" = ".no"], [
  AC_MSG_ERROR([perl required])
])

m4_define([Z_REQUIRED_SDK], [
AC_ARG_VAR([$1_CFLAGS], [compiler flags for $2])
AC_ARG_VAR([$1_LIBS], [linker flags for $2])
$1_LIBS=${$1_LIBS-"$3"}
])
Z_REQUIRED_SDK([CK], [Concurrency Kit], [-lck])
Z_REQUIRED_SDK([HWLOC], [hwloc], [-lhwloc])
CPPFLAGS="$CK_CFLAGS $HWLOC_CFLAGS $CPPFLAGS"

AC_ARG_WITH([pcre],
  AS_HELP_STRING([--with-pcre=PREFIX], [Use the PCRE installation under PREFIX]))
AC_ARG_VAR([PCRE_CPPFLAGS], [preprocessor flags for PCRE])
AC_ARG_VAR([PCRE_LDFLAGS], [link search flags for PCRE])
AC_ARG_VAR([PCRE_LIBS], [link libraries for PCRE])
AS_CASE([$with_pcre],
  [no], [AC_MSG_ERROR([original PCRE is required])],
  [yes|''], [],
  [PCRE_CPPFLAGS=${PCRE_CPPFLAGS-"-I$with_pcre/include"}
   AS_IF([test "${PCRE_LDFLAGS+set}" != set], [
     PCRE_LDFLAGS="-L$with_pcre/lib -L$with_pcre/lib64"
     AS_IF([test "$z_linux" = yes], [
       PCRE_LDFLAGS="$PCRE_LDFLAGS -Wl,-rpath,$with_pcre/lib -Wl,-rpath,$with_pcre/lib64"
     ])
   ])])
PCRE_LIBS=${PCRE_LIBS-"-lpcre"}
CPPFLAGS="$PCRE_CPPFLAGS $CPPFLAGS"
LDFLAGS="$PCRE_LDFLAGS $LDFLAGS"

# system MT libraries
AC_MSG_CHECKING([system multithreading libraries])
Z_CPPFLAGS='-I$(top_builddir)/zu/src -D_REENTRANT -D_GNU_SOURCE'
case $host_os in
  linux*)
    Z_CFLAGS=""
    Z_CXXFLAGS="-fvisibility=hidden"
    # Compress final ELF DWARF while reusing uncompressed input objects.
    Z_LDFLAGS="-rdynamic -Wl,--compress-debug-sections=zstd"
    Z_SO_LDFLAGS="-release $Z_VERSION -Wl,--compress-debug-sections=zstd"
    Z_LIBS="-lm"
    Z_MT_LIBS="$CK_LIBS $HWLOC_LIBS -lpthread -lrt -latomic"
    Z_ZT_LIBS="$PCRE_LIBS"
    Z_IO_LIBS="-ldl"
    Z_TERM_LIBS="-lncurses"
    ;;
  mingw*)
    mingw=yes
    case $host_cpu in
      i686) mingw32=yes;;
      x86_64) mingw64=yes;;
      *) ;;
    esac
    Z_CPPFLAGS="-DUNICODE $Z_CPPFLAGS"
    Z_CFLAGS=""
    case $host_cpu in
      i?86|x86_64) Z_CFLAGS="-mstackrealign" ;;
    esac
    Z_CXXFLAGS="$Z_CFLAGS"
    Z_LDFLAGS="-Wl,--enable-auto-import"
    Z_SO_LDFLAGS="-no-undefined"
    Z_LIBS="-lm"
    Z_MT_LIBS="$CK_LIBS $HWLOC_LIBS -latomic -lmincore"
    Z_ZT_LIBS="$PCRE_LIBS -liconv"
    Z_IO_LIBS="-lws2_32 -lwsock32 -ldnsapi -ladvapi32"
    Z_TERM_LIBS=""
    ;;
  *)
    Z_CFLAGS=""
    Z_CXXFLAGS="-fvisibility=hidden"
    Z_LDFLAGS=""
    Z_SO_LDFLAGS=""
    Z_LIBS="-lm"
    Z_MT_LIBS="$CK_LIBS $HWLOC_LIBS -lpthread"
    Z_ZT_LIBS="$PCRE_LIBS"
    Z_IO_LIBS="-ldl"
    Z_TERM_LIBS="-lterminfo"
    ;;
esac

# ZmDemangle's inline implementation requires these in consumer links too.
Z_MT_LIBS="$Z_MT_LIBS -lbfd -liberty"

AC_MSG_RESULT([${Z_MT_LIBS}])

# compilers
AM_CONDITIONAL([MINGW], [test ".$mingw" = ".yes"])
AS_IF([test "$mingw" = yes], [AC_CHECK_TOOL([WINDRES], [windres], [windres])])
AM_CONDITIONAL([GXX], [test ".$GXX" = ".yes"])

# c-ares
Z_REQUIRED_SDK([CARES], [c-ares], [-lcares])
CPPFLAGS="$CARES_CFLAGS $CPPFLAGS"
Z_IO_LIBS="$Z_IO_LIBS $CARES_LIBS"

Z_OFLAGS="-fno-math-errno -fno-trapping-math -fno-rounding-math -fno-signaling-nans"
Z_CFLAGS="$Z_CFLAGS $Z_OFLAGS"
Z_CXXFLAGS="$Z_CXXFLAGS $Z_OFLAGS"

AC_ARG_VAR([Z_COMPILER_FAMILY], [compiler family for Z build flags (clang or gcc)])
AS_IF([test -z "$Z_COMPILER_FAMILY"], [
  AS_CASE([$CXX:$CC], [*clang*], [Z_COMPILER_FAMILY=clang],
    [*g++*|*gcc*|c++:cc], [Z_COMPILER_FAMILY=gcc])
])
AS_CASE([$Z_COMPILER_FAMILY],
  [clang], [
    Z_WFLAGS="-Wall -Wno-parentheses -Wno-invalid-offsetof -Wno-misleading-indentation -Wno-sign-compare -Wno-empty-body -Wno-unknown-warning-option -Wno-ignored-optimization-argument -Wno-int-in-bool-context -Wno-varargs -Wno-unneeded-internal-declaration -Wno-unused-function" # C and C++
    Z_CFLAGS="$Z_CFLAGS $Z_WFLAGS"
    Z_CXXFLAGS="-std=gnu++2b -ftemplate-backtrace-limit=0 -fconstexpr-steps=10000000 -Wno-unused-private-field -Wno-deprecated-enum-enum-conversion -Wno-deprecated-enum-compare -Wno-deprecated-anon-enum-enum-conversion -Wno-defaulted-function-deleted -Wno-unused-function $Z_CXXFLAGS $Z_WFLAGS"
  ],
  [gcc], [
    Z_WFLAGS="-Wall -Wno-parentheses -Wno-invalid-offsetof -Wno-misleading-indentation -Wno-sign-compare -Wno-class-memaccess -Wno-unused-function" # C and C++
    Z_CFLAGS="$Z_CFLAGS $Z_WFLAGS"
    Z_CXXFLAGS="-std=gnu++2b -fstrict-aliasing -ftemplate-backtrace-limit=0 -Wno-non-template-friend -Wno-enum-compare -Wno-deprecated-enum-enum-conversion -Wno-int-in-bool-context -Wno-unused-value -Wno-sfinae-incomplete $Z_CXXFLAGS $Z_WFLAGS"
  ],
  [''], [Z_CXXFLAGS="-std=gnu++2b $Z_CXXFLAGS"],
  [AC_MSG_ERROR([Z_COMPILER_FAMILY requires clang or gcc])])

AC_SUBST(Z_CPPFLAGS)
AC_SUBST(Z_CFLAGS)
AC_SUBST(Z_CXXFLAGS)
AC_SUBST(Z_LDFLAGS)
AC_SUBST(Z_SO_LDFLAGS)
AC_SUBST(Z_LIBS)
AC_SUBST(Z_MT_LIBS)
AC_SUBST(Z_ZT_LIBS)
AC_SUBST(Z_IO_LIBS)
AC_SUBST(Z_TERM_LIBS)

AC_ARG_VAR([Z_BUILD_TOOLS_DIR], [absolute native build root with the Z schema generators])
AS_CASE([$build_os], [linux*], [z_build_platform=linux],
  [mingw*|msys*], [z_build_platform=windows], [z_build_platform=$build_os])
AS_CASE([$host_os], [linux*], [z_host_platform=linux],
  [mingw*|msys*], [z_host_platform=windows], [z_host_platform=$host_os])
AS_IF([test "$z_build_platform" != "$z_host_platform"], [
  AS_CASE([$Z_BUILD_TOOLS_DIR],
    [/*], [],
    [AC_MSG_ERROR([cross-OS builds require an absolute Z_BUILD_TOOLS_DIR])])
])
AM_CONDITIONAL([EXTERNAL_Z_BUILD_TOOLS], [test -n "$Z_BUILD_TOOLS_DIR"])

Z_REQUIRED_SDK([CRYPTO], [OpenSSL libcrypto], [-lcrypto])
Z_CPPFLAGS="$Z_CPPFLAGS $CRYPTO_CFLAGS"

# Independent QuickFIX/C++ fixtures keep SDK flags out of Zfix libraries.
AC_ARG_WITH([quickfix],
  AS_HELP_STRING([--with-quickfix@<:@=PREFIX@:>@], [Build independent FIX interop fixtures (default: no)]),
  [], [with_quickfix=no])
AC_ARG_VAR([QUICKFIX_CFLAGS], [compiler flags for QuickFIX])
AC_ARG_VAR([QUICKFIX_LIBS], [linker flags for QuickFIX])
AC_ARG_VAR([QUICKFIX_DICT], [Canonical FIX44.xml for independent QuickFIX fixtures])
AS_CASE([$with_quickfix],
  [no], [QUICKFIX_CFLAGS=; QUICKFIX_LIBS=; QUICKFIX_DICT=],
  [yes], [QUICKFIX_LIBS=${QUICKFIX_LIBS-"-lquickfix"}],
  [QUICKFIX_CFLAGS=${QUICKFIX_CFLAGS-"-I$with_quickfix/include"}
   QUICKFIX_LIBS=${QUICKFIX_LIBS-"-L$with_quickfix/lib -lquickfix"}
   QUICKFIX_DICT=${QUICKFIX_DICT-"$with_quickfix/share/quickfix/FIX44.xml"}])
AM_CONDITIONAL([HAVE_QUICKFIX], [test "$with_quickfix" != no])

Z_OPTIONAL_SDK([pq], [Build the PostgreSQL client backend], [PQ], [-lpq], [LIBPQ])
AC_ARG_ENABLE([pgext],
  AS_HELP_STRING([--enable-pgext], [Build and install PostgreSQL extensions (default: follows --with-pq)]),
  [], [enable_pgext=${with_pq:-no}])
AS_CASE([$enable_pgext],
  [yes], [AS_IF([test "$with_pq" != yes], [AC_MSG_ERROR([--enable-pgext requires --with-pq])])],
  [no], [],
  [AC_MSG_ERROR([--enable-pgext requires yes or no])])
AC_ARG_VAR([PG_CONFIG], [pg_config describing the selected PostgreSQL server SDK])
PG_CONFIG=${PG_CONFIG-pg_config}
AM_CONDITIONAL([PGEXT], [test "$enable_pgext" = yes])

Z_OPTIONAL_SDK([dpdk], [Build the DPDK packet backend], [DPDK], [], [DPDK])
Z_OPTIONAL_SDK([mlx], [Build the Mellanox packet backend], [MLX], [-libverbs -lmlx5], [MLX])
Z_OPTIONAL_SDK([sf], [Build the Solarflare packet backend], [SF], [-l:libciul.so], [SF])
AS_IF([test "$z_linux" != yes], [
  AS_IF([test "$with_dpdk" = yes || test "$with_mlx" = yes || test "$with_sf" = yes],
    [AC_MSG_ERROR([DPDK, Mellanox, and Solarflare require Linux])])
])
AS_IF([test "$with_dpdk" = yes], [AC_DEFINE([HAVE_DPDK], [1], [Define when building with DPDK])])
Z_OPTIONAL_SDK([sqlite], [Build the SQLite backend], [SQLITE], [-lsqlite3], [SQLITE], [yes])
Z_OPTIONAL_SDK([gtk], [Build the GTK UI], [GTK], [], [GTK])

z_include_link() (
  cd "$1" || exit 1
  if test ! -e AC_PACKAGE_NAME; then
    case $build_os in
      mingw*|msys*) env MSYS2_ARG_CONV_EXCL="*" cmd /c mklink /d AC_PACKAGE_NAME . ;;
      *) ln -s . AC_PACKAGE_NAME ;;
    esac
  fi
)
AS_IF([test "$srcdir" != .], [
  AS_MKDIR_P([zu/src])
  z_include_link zu/src || AC_MSG_ERROR([cannot set up build header directory])
])

for i in zu zm zt ze zf zi zpkt zutcp zpb zfb zv zdbus ztcp ztls zfix zquic zhttp zgrpc zrest zjrpc zmcp zws zdb zdb_pq zdb_sqlite ztc zum zdf zrl zgtk zdash; do {
  case $i in
    zpkt|zutcp) test "$z_linux" = yes || continue;;
  esac
  z_srcdirs="src ext"
  if test "$i" = zpkt; then z_srcdirs="$z_srcdirs afp xdp dpdk mlx sf"; fi
  for j in $z_srcdirs; do {
    if test -d "$srcdir/$i/$j"; then
      z_include_link "$srcdir/$i/$j" || AC_MSG_ERROR([cannot set up source header directory $i/$j])
    fi
  }; done
}; done

AC_CONFIG_FILES([Makefile \
	zu/Makefile zu/src/Makefile zu/test/Makefile zu/bench/Makefile zu/itest/Makefile \
	zm/Makefile zm/src/Makefile zm/test/Makefile zm/bench/Makefile \
	zt/Makefile zt/src/Makefile zt/test/Makefile \
	ze/Makefile ze/src/Makefile ze/test/Makefile \
	zf/Makefile zf/src/Makefile zf/test/Makefile \
	zi/Makefile zi/src/Makefile zi/test/Makefile zi/itest/Makefile \
	zi/example/Makefile])
AS_IF([test "$z_linux" = yes], [
  AC_CONFIG_FILES([zpkt/Makefile zpkt/src/Makefile zpkt/afp/Makefile zpkt/xdp/Makefile \
	zpkt/dpdk/Makefile zpkt/mlx/Makefile zpkt/sf/Makefile zpkt/test/Makefile \
	zpkt/util/Makefile zpkt/itest/Makefile \
	zutcp/Makefile zutcp/src/Makefile zutcp/test/Makefile \
	zutcp/util/Makefile zutcp/itest/Makefile zutcp/example/Makefile \
	zutcp/interop/Makefile zutcp/bench/Makefile])
])
AC_CONFIG_FILES([\
	zpb/Makefile zpb/src/Makefile zpb/test/Makefile zpb/itest/Makefile \
	zpb/example/Makefile zpb/interop/Makefile \
	zfb/Makefile zfb/src/Makefile zfb/test/Makefile zfb/itest/Makefile \
	zfb/interop/Makefile \
	zv/Makefile zv/src/Makefile zv/test/Makefile zv/interop/Makefile \
	zdbus/Makefile zdbus/src/Makefile zdbus/test/Makefile \
	zdbus/util/Makefile zdbus/itest/Makefile zdbus/example/Makefile \
	zdbus/interop/Makefile \
	zfix/Makefile zfix/src/Makefile zfix/test/Makefile \
	zfix/util/Makefile zfix/itest/Makefile zfix/example/Makefile \
	zfix/interop/Makefile zfix/bench/Makefile \
	ztcp/Makefile ztcp/src/Makefile ztcp/test/Makefile ztcp/example/Makefile \
	ztls/Makefile ztls/src/Makefile ztls/test/Makefile ztls/itest/Makefile ztls/example/Makefile \
	ztls/interop/Makefile \
	zquic/Makefile zquic/src/Makefile zquic/test/Makefile \
	zquic/itest/Makefile zquic/example/Makefile \
	zhttp/Makefile zhttp/src/Makefile zhttp/test/Makefile \
	zhttp/util/Makefile zhttp/itest/Makefile zhttp/interop/Makefile zhttp/bench/Makefile \
	zgrpc/Makefile zgrpc/src/Makefile zgrpc/src/Zgrpc.pc zgrpc/test/Makefile \
	zgrpc/itest/Makefile zgrpc/interop/Makefile \
	zrest/Makefile zrest/src/Makefile zrest/test/Makefile \
	zrest/itest/Makefile zrest/example/Makefile zrest/interop/Makefile \
	zjrpc/Makefile zjrpc/src/Makefile zjrpc/test/Makefile zjrpc/itest/Makefile \
	zjrpc/example/Makefile \
	zmcp/Makefile zmcp/src/Makefile zmcp/test/Makefile \
	zmcp/itest/Makefile zmcp/example/Makefile zmcp/interop/Makefile \
	zws/Makefile zws/src/Makefile zws/test/Makefile \
	zws/bench/Makefile zws/interop/Makefile \
	zdb/Makefile zdb/src/Makefile zdb/test/Makefile zdb/itest/Makefile \
	zdb/example/Makefile zdb/interop/Makefile \
	zdb_pq/Makefile zdb_pq/src/Makefile zdb_pq/test/Makefile \
	zdb_pq/itest/Makefile zdb_pq/bench/Makefile zdb_pq/ext/Makefile \
	zdb_sqlite/Makefile zdb_sqlite/src/Makefile zdb_sqlite/test/Makefile \
	zdb_sqlite/itest/Makefile zdb_sqlite/bench/Makefile \
	ztc/Makefile ztc/src/Makefile ztc/test/Makefile ztc/itest/Makefile \
	ztc/example/Makefile ztc/interop/Makefile \
	zum/Makefile zum/src/Makefile zum/test/Makefile zum/itest/Makefile \
	zum/example/Makefile zum/interop/Makefile \
	zdf/Makefile zdf/src/Makefile zdf/test/Makefile zdf/itest/Makefile \
	zrl/Makefile zrl/src/Makefile zrl/test/Makefile zrl/example/Makefile \
	zgtk/Makefile zgtk/src/Makefile zgtk/test/Makefile \
	zgtk/itest/Makefile \
	zgtk/example/Makefile zdash/Makefile zdash/src/Makefile \
	zdash/test/Makefile zdash/itest/Makefile])
AC_OUTPUT
