METASOURCES = AUTO
EXTRA_DIST = README.md codec.hh heaptrace.cc audittrace.cc load.py results.py \
	check-wire.py
EXTRA_DIST += RESULTS.md results/README.md results/2026-10-28.tar.xz
EXTRA_DIST += BINARY.md results/2026-11-01-binary.tar.xz
EXTRA_DIST += results/2026-10-31-10k-multisession.tar.xz
EXTRA_DIST += results/ACCEPTOR.md results/2026-10-31-release-acceptor.tar.xz
EXTRA_DIST += results/THREADS.md results/2026-10-31-threads.tar.xz
EXTRA_DIST += results/ONEPASS.md results/2026-11-01-onepass.tar.xz
EXTRA_DIST += results/TAGS.md results/2026-11-01-static-tags.tar.xz
EXTRA_DIST += results/LOADERS.md results/2026-11-01-loaders.tar.xz
EXTRA_DIST += results/CONVERT.md results/2026-11-01-convert.tar.xz
EXTRA_DIST += results/repair3/inspect.cc
AM_CPPFLAGS = -I$(top_srcdir)/zu/src -I$(top_srcdir)/zm/src -I$(top_srcdir)/zt/src -I$(top_srcdir)/ze/src -I$(top_srcdir)/zf/src -I$(top_srcdir)/zfix/src @Z_CPPFLAGS@
AM_CXXFLAGS = @Z_CXXFLAGS@
AM_LDFLAGS = @Z_LDFLAGS@
noinst_PROGRAMS = nativecodec dispatchcodec binarycodec txbodycodec
if ZUTCP_LINUX_BACKENDS
noinst_PROGRAMS += zfixbench
zfixbench_SOURCES = zfixbench.cc
zfixbench_CPPFLAGS = -DZFIX_XDP_MODULE='"$(abs_top_builddir)/zpkt/xdp/.libs/libZpkt_xdp.so"' \
	-DZFIX_AFP_MODULE='"$(abs_top_builddir)/zpkt/afp/.libs/libZpkt_afp.so"' \
	-DZFIX_DPDK_MODULE='"$(abs_top_builddir)/zpkt/dpdk/.libs/libZpkt_dpdk.so"' \
	$(AM_CPPFLAGS) -I$(top_srcdir)/zi/src \
	-I$(top_srcdir)/ztcp/src -I$(top_srcdir)/ztls/src \
	-I$(top_srcdir)/zutcp/src -I$(top_srcdir)/zpkt/src
zfixbench_LDADD = $(top_builddir)/zfix/src/libZfix.la \
	$(top_builddir)/ztls/src/libZtls.la \
	$(top_builddir)/ztcp/src/libZtcp.la $(top_builddir)/zutcp/src/libZutcp.la \
	$(top_builddir)/zpkt/src/libZpkt.la $(top_builddir)/zi/src/libZi.la \
	$(top_builddir)/zfix/src/libZfixFmt.la $(top_builddir)/zf/src/libZf.la \
	$(top_builddir)/ze/src/libZe.la $(top_builddir)/zt/src/libZt.la \
	$(top_builddir)/zm/src/libZm.la $(top_builddir)/zu/src/libZu.la \
	@Z_IO_LIBS@ @Z_ZT_LIBS@ @Z_MT_LIBS@ @Z_LIBS@
if DPDK
zfixbench_CPPFLAGS += $(DPDK_CFLAGS) -DALLOW_EXPERIMENTAL_API \
	-I$(top_srcdir)/zpkt/dpdk -I$(top_srcdir)/zpkt/itest -I$(top_srcdir)/zv/src
zfixbench_LDADD += $(top_builddir)/zpkt/itest/libZpktDpdkFixture.la \
	$(top_builddir)/zv/src/libZv.la $(DPDK_LIBS) -lrte_net_ring
zfixbench_LDFLAGS = $(AM_LDFLAGS) -Wl,--no-as-needed \
	-Wl,$(abs_top_builddir)/zpkt/dpdk/.libs/libZpkt_dpdk.so \
	-Wl,-rpath,$(abs_top_builddir)/zpkt/dpdk/.libs -Wl,--as-needed
endif
endif
dispatchcodec_SOURCES = dispatchcodec.cc
dispatchcodec_CPPFLAGS = $(AM_CPPFLAGS) -I$(top_srcdir)/zi/src
dispatchcodec_LDADD = $(nativecodec_LDADD)
txbodycodec_SOURCES = txbodycodec.cc
txbodycodec_CPPFLAGS = $(AM_CPPFLAGS) -I$(top_srcdir)/zi/src
txbodycodec_LDADD = $(top_builddir)/zfix/src/libZfix.la $(CODEC_LIBS) \
	$(top_builddir)/zi/src/libZi.la
binarycodec_SOURCES = binarycodec.cc
binarycodec_LDADD = $(CODEC_LIBS)
nativecodec_SOURCES = nativecodec.cc
nativecodec_CPPFLAGS = $(AM_CPPFLAGS) -I$(top_srcdir)/zi/src
nativecodec_LDADD = $(top_builddir)/zfix/src/libZfix.la $(CODEC_LIBS)
CODEC_LIBS = $(top_builddir)/zfix/util/libZfixLoad.la \
	$(top_builddir)/zfix/src/libZfixFmt.la $(top_builddir)/zf/src/libZf.la \
	$(top_builddir)/ze/src/libZe.la $(top_builddir)/zt/src/libZt.la \
	$(top_builddir)/zm/src/libZm.la $(top_builddir)/zu/src/libZu.la \
	@Z_ZT_LIBS@ @Z_MT_LIBS@ @Z_LIBS@
if HAVE_QUICKFIX
noinst_PROGRAMS += quickfixcodec
quickfixcodec_SOURCES = quickfixcodec.cc
quickfixcodec_CPPFLAGS = $(AM_CPPFLAGS) @QUICKFIX_CFLAGS@ \
	-DQUICKFIX_DICT_PATH='"@QUICKFIX_DICT@"'
quickfixcodec_LDADD = $(top_builddir)/zfix/interop/libquickfixload.la \
	$(top_builddir)/zfix/util/libZfixLoad.la $(top_builddir)/zi/src/libZi.la \
	$(top_builddir)/zf/src/libZf.la $(top_builddir)/ze/src/libZe.la \
	$(top_builddir)/zt/src/libZt.la $(top_builddir)/zm/src/libZm.la \
	$(top_builddir)/zu/src/libZu.la @QUICKFIX_LIBS@ \
	@Z_IO_LIBS@ @Z_ZT_LIBS@ @Z_MT_LIBS@ @Z_LIBS@
endif
.PHONY: test codec-bench heaptrace
include $(top_srcdir)/scripts/test-logdir.mk

test:
codec-bench: all
	./nativecodec
if HAVE_QUICKFIX
	./quickfixcodec
endif
# Diagnostic observer is deliberately Linux/glibc-only, outside the timing run.
heaptrace:
	$(CXX) -std=gnu++2b -O2 -fPIC -shared -fno-builtin -Wall -Wextra \
	  $(CPPFLAGS) -isystem $(top_srcdir)/zu/src \
	  $(srcdir)/heaptrace.cc -ldl -o heaptrace.so
CLEANFILES = heaptrace.so

.PHONY: audittrace
audittrace:
	$(CXX) -std=gnu++2b -O2 -fPIC -shared -fno-builtin -Wall -Wextra \
	  $(CPPFLAGS) -isystem $(top_srcdir)/zu/src \
	  $(srcdir)/audittrace.cc -o audittrace.so
CLEANFILES += audittrace.so
