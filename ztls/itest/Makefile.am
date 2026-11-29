METASOURCES = AUTO
noinst_HEADERS = ZtlsPacketCert.hh
AM_CPPFLAGS = -I$(top_srcdir)/zu/src -I$(top_srcdir)/zm/src \
	-I$(top_srcdir)/zt/src -I$(top_srcdir)/ze/src -I$(top_srcdir)/zf/src \
	-I$(top_srcdir)/zi/src -I$(top_srcdir)/zi/test -I$(top_srcdir)/zdbus/src \
	-I$(top_srcdir)/ztls/src @Z_CPPFLAGS@ @CRYPTO_CFLAGS@
AM_CXXFLAGS = @Z_CXXFLAGS@
AM_LDFLAGS = @Z_LDFLAGS@
if LINUX
LDADD = $(top_builddir)/ztls/src/libZtls.la \
	$(top_builddir)/zi/test/libZiTest.la \
	$(top_builddir)/zdbus/src/libZdbus.la \
	$(top_builddir)/zi/src/libZi.la $(top_builddir)/zf/src/libZf.la \
	$(top_builddir)/ze/src/libZe.la $(top_builddir)/zt/src/libZt.la \
	$(top_builddir)/zm/src/libZm.la $(top_builddir)/zu/src/libZu.la \
	@CRYPTO_LIBS@ @Z_IO_LIBS@ @Z_ZT_LIBS@ @Z_MT_LIBS@ @Z_LIBS@
noinst_PROGRAMS = ztlsvaultdbustest ztlstxpackettest ztlsrxpackettest
ztlstxpackettest_SOURCES = ztlstxpackettest.cc
ztlsrxpackettest_SOURCES = ztlsrxpackettest.cc
ztlsvaultdbustest_SOURCES = ztlsvaultdbustest.cc
endif

include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: all
if LINUX
	zprove ztlsvaultdbustest ztlstxpackettest ztlsrxpackettest
endif
