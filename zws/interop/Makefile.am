METASOURCES = AUTO
AM_CPPFLAGS = -I$(top_srcdir)/zu/src -I$(top_srcdir)/zm/src \
	-I$(top_srcdir)/zt/src -I$(top_srcdir)/ze/src -I$(top_srcdir)/zf/src \
	-I$(top_srcdir)/zi/src -I$(top_srcdir)/ztcp/src \
	-I$(top_srcdir)/ztls/src -I$(top_srcdir)/zquic/src \
	-I$(top_srcdir)/zhttp/src -I$(top_srcdir)/zws/src \
	@Z_CPPFLAGS@
AM_CXXFLAGS = @Z_CXXFLAGS@
AM_LDFLAGS = @Z_LDFLAGS@
LDADD = $(top_builddir)/zws/src/libZws.la \
	$(top_builddir)/zhttp/src/libZhttp.la \
	$(top_builddir)/zquic/src/libZquic.la \
	$(top_builddir)/ztcp/src/libZtcp.la \
	$(top_builddir)/ztls/src/libZtls.la \
	$(top_builddir)/zi/src/libZi.la \
	$(top_builddir)/zf/src/libZf.la $(top_builddir)/ze/src/libZe.la \
	$(top_builddir)/zt/src/libZt.la $(top_builddir)/zm/src/libZm.la \
	$(top_builddir)/zu/src/libZu.la \
	@Z_IO_LIBS@ @Z_ZT_LIBS@ @Z_MT_LIBS@ @Z_LIBS@
noinst_PROGRAMS = zwsautobahnclient
zwsautobahnclient_SOURCES = zwsautobahnclient.cc
dist_noinst_SCRIPTS = zwsbinancetest.sh \
	autobahn/run-server.sh autobahn/run-client.sh
EXTRA_DIST = autobahn/fuzzingclient.toml autobahn/fuzzingserver.toml autobahn/image.lock \
	autobahn/README.md

include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: $(noinst_PROGRAMS)
	ZWS_CLIENT="$(top_builddir)/zws/src/zws" \
	$(SHELL) "$(srcdir)/zwsbinancetest.sh" || test $$? = 77
