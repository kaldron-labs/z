METASOURCES = AUTO
AM_CPPFLAGS = -I$(top_srcdir)/zu/src -I$(top_srcdir)/zm/src \
	-I$(top_srcdir)/zt/src -I$(top_srcdir)/ze/src -I$(top_srcdir)/zf/src \
	-I$(top_srcdir)/zi/src -I$(top_srcdir)/zpkt/src @Z_CPPFLAGS@
AM_CXXFLAGS = @Z_CXXFLAGS@
AM_LDFLAGS = @Z_LDFLAGS@

noinst_HEADERS = ZpktSfCf.hh ZpktSfNif.hh ZpktSfPool.hh ZpktSfQueue.hh ZpktSfLoop.hh
lib_LTLIBRARIES = libZpkt_sf.la
libZpkt_sf_la_CPPFLAGS = $(AM_CPPFLAGS) $(SF_CFLAGS)
libZpkt_sf_la_LDFLAGS = $(AM_LDFLAGS) -module -avoid-version -Wl,--exclude-libs,ALL
libZpkt_sf_la_SOURCES = ZpktSfPlugin.cc ZpktSfNif.cc ZpktSfPool.cc ZpktSfQueue.cc ZpktSfLoop.cc
libZpkt_sf_la_LIBADD = $(top_builddir)/zpkt/src/libZpkt.la \
	$(top_builddir)/zi/src/libZi.la $(top_builddir)/zf/src/libZf.la \
	$(top_builddir)/ze/src/libZe.la $(top_builddir)/zt/src/libZt.la \
	$(top_builddir)/zm/src/libZm.la $(top_builddir)/zu/src/libZu.la \
	$(SF_LIBS) @Z_IO_LIBS@ @Z_ZT_LIBS@ @Z_MT_LIBS@ @Z_LIBS@
