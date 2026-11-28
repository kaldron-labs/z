METASOURCES = AUTO
AM_CPPFLAGS = -I$(top_srcdir)/zu/src -I$(top_srcdir)/zm/src \
	-I$(top_srcdir)/zt/src -I$(top_srcdir)/ze/src -I$(top_srcdir)/zf/src \
	-I$(top_srcdir)/zi/src -I$(top_srcdir)/zutcp/src -I$(top_srcdir)/zpkt/src \
	@Z_CPPFLAGS@
AM_CXXFLAGS = @Z_CXXFLAGS@
AM_LDFLAGS = @Z_LDFLAGS@
if ZUTCP_LINUX_BACKENDS
noinst_PROGRAMS = zutcpbench
zutcpbench_SOURCES = zutcpbench.cc
zutcpbench_LDADD = $(top_builddir)/zutcp/src/libZutcp.la \
	$(top_builddir)/zpkt/src/libZpkt.la $(top_builddir)/zi/src/libZi.la \
	$(top_builddir)/zf/src/libZf.la $(top_builddir)/ze/src/libZe.la \
	$(top_builddir)/zt/src/libZt.la $(top_builddir)/zm/src/libZm.la \
	$(top_builddir)/zu/src/libZu.la \
	@Z_IO_LIBS@ @Z_ZT_LIBS@ @Z_MT_LIBS@ @Z_LIBS@
endif
EXTRA_DIST = README.md run-compare.sh run-matrix.sh private-veth.sh \
	analyze-wire.py analyze-wire-selftest.py

EXTRA_DIST += bench-recovery.py bench-recovery-selftest.py
EXTRA_DIST += MILESTONE.md results/2026-11-15-milestone.json

if ZUTCP_LINUX_BACKENDS
zutcpbench_CPPFLAGS = $(AM_CPPFLAGS) \
	-DZUTCP_XDP_MODULE='"$(abs_top_builddir)/zpkt/xdp/.libs/libZpkt_xdp.so"' \
	-DZUTCP_AFP_MODULE='"$(abs_top_builddir)/zpkt/afp/.libs/libZpkt_afp.so"'
if DPDK
zutcpbench_CPPFLAGS += -I$(top_srcdir)/zv/src \
	-DZUTCP_DPDK_MODULE='"$(abs_top_builddir)/zpkt/dpdk/.libs/libZpkt_dpdk.so"'
zutcpbench_LDADD += $(top_builddir)/zv/src/libZv.la
endif
endif
