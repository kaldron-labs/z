METASOURCES = AUTO
AM_CPPFLAGS = -I$(top_srcdir)/zu/src -I$(top_srcdir)/zm/src \
	-I$(top_srcdir)/zt/src -I$(top_srcdir)/ze/src -I$(top_srcdir)/zf/src \
	-I$(top_srcdir)/zi/src -I$(top_srcdir)/zi/test \
	-I$(top_srcdir)/zfb/src @Z_CPPFLAGS@
AM_CXXFLAGS = @Z_CXXFLAGS@
AM_LDFLAGS = @Z_LDFLAGS@
LDADD = $(top_builddir)/zi/test/libZiTest.la \
	$(top_builddir)/zfb/src/libZfb.la \
	$(top_builddir)/zi/src/libZi.la $(top_builddir)/zf/src/libZf.la \
	$(top_builddir)/ze/src/libZe.la $(top_builddir)/zt/src/libZt.la \
	$(top_builddir)/zm/src/libZm.la $(top_builddir)/zu/src/libZu.la \
	@Z_IO_LIBS@ @Z_ZT_LIBS@ @Z_MT_LIBS@ @Z_LIBS@
noinst_PROGRAMS = ZfbTest ZfbMapTest ZfbFlatcTest ZfbReflectTest ZfbIOTest
noinst_HEADERS = ZfbTest.hh
ZfbTest_SOURCES = ZfbTest.cc
ZfbMapTest_SOURCES = ZfbMapTest.cc
ZfbFlatcTest_SOURCES = ZfbFlatcTest.cc
ZfbReflectTest_SOURCES = ZfbReflectTest.cc
ZfbIOTest_SOURCES = ZfbIOTest.cc

include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: $(noinst_PROGRAMS)
	zprove $(noinst_PROGRAMS)
