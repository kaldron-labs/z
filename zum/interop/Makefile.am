METASOURCES = AUTO
AM_CPPFLAGS = -I$(top_srcdir)/zu/src -I$(top_srcdir)/zm/src \
	-I$(top_srcdir)/zt/src -I$(top_srcdir)/ze/src -I$(top_srcdir)/zf/src \
	-I$(top_srcdir)/zi/src -I$(top_srcdir)/ztls/src \
	-I$(top_srcdir)/zdb/src \
	-I$(top_srcdir)/zum/src @Z_CPPFLAGS@
AM_CXXFLAGS = @Z_CXXFLAGS@
AM_LDFLAGS = @Z_LDFLAGS@
LDADD = $(top_builddir)/zum/src/libZum.la \
	$(top_builddir)/ztls/src/libZtls.la \
	$(top_builddir)/zf/src/libZf.la $(top_builddir)/ze/src/libZe.la \
	$(top_builddir)/zt/src/libZt.la $(top_builddir)/zm/src/libZm.la \
	$(top_builddir)/zu/src/libZu.la \
	@Z_IO_LIBS@ @Z_ZT_LIBS@ @Z_MT_LIBS@ @Z_LIBS@
noinst_PROGRAMS = zumjwtinterop
zumjwtinterop_SOURCES = zumjwtinterop.cc
dist_noinst_SCRIPTS = jwt-openssl.sh jwt-fixture.py

include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: $(noinst_PROGRAMS)
	$(SHELL) $(srcdir)/jwt-openssl.sh \
		$(abs_builddir)/zumjwtinterop $(srcdir)/jwt-fixture.py
