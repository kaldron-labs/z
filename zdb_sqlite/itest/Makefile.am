METASOURCES = AUTO
AM_CPPFLAGS = -I$(top_srcdir)/zu/src -I$(top_srcdir)/zm/src \
	-I$(top_srcdir)/zt/src -I$(top_srcdir)/ze/src \
	-I$(top_srcdir)/zf/src -I$(top_srcdir)/zi/src -I$(top_srcdir)/zfb/src \
	-I$(top_srcdir)/zv/src \
	-I$(top_srcdir)/zdb/src -I$(top_srcdir)/zdb/test \
	-I$(top_builddir)/zdb/test -I$(top_srcdir)/zdb_sqlite/src \
	@SQLITE_CFLAGS@ @Z_CPPFLAGS@
AM_CXXFLAGS = @Z_CXXFLAGS@
AM_LDFLAGS = @Z_LDFLAGS@
noinst_HEADERS = zdbsltypes.hh
LDADD = $(top_builddir)/zdb/test/libZdbTest.la \
	$(top_builddir)/zdb_sqlite/src/libZdbSL.la \
	$(top_builddir)/zdb/src/libZdb.la \
	$(top_builddir)/zv/src/libZv.la \
	$(top_builddir)/zfb/src/libZfb.la $(top_builddir)/zi/src/libZi.la $(top_builddir)/zf/src/libZf.la \
	$(top_builddir)/ze/src/libZe.la $(top_builddir)/zt/src/libZt.la \
	$(top_builddir)/zm/src/libZm.la $(top_builddir)/zu/src/libZu.la \
	@SQLITE_LIBS@  @Z_IO_LIBS@ @Z_ZT_LIBS@ @Z_MT_LIBS@ @Z_LIBS@
noinst_PROGRAMS = zdbsltest zdbsagatest zdbslrepltest
dist_noinst_SCRIPTS = zdbslconfigtest zdbslinspecttest zdbslschematest \
	zdbslplantest
zdbsltest_SOURCES = zdbsltest.cc
zdbsagatest_SOURCES = zdbsagatest.cc
zdbslrepltest_SOURCES = zdbslrepltest.cc

include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: $(noinst_PROGRAMS)
	@set -e; \
	. "$(abs_top_srcdir)/zi/itest/zi-test-residue.sh"; \
	zi_residue_init zdb-sqlite-itest; \
	trap 'status=$$?; zi_residue_finish "$$status"' EXIT; \
	trap 'exit 130' INT; trap 'exit 143' TERM; \
	db=$$ZI_RESIDUE_DIR/sqlite.db; \
	ZDB_MODULE=$(abs_top_builddir)/zdb_sqlite/src/.libs/libZdbSL.so \
	ZDB_CONNECT="$$db" \
	ZDBSL_INSPECT=$(abs_top_builddir)/zdb_sqlite/src/.libs/libZdbSLInspect.so \
	zprove -j1 ./zdbsltest ./zdbsagatest ./zdbslrepltest \
	  ./zdbslconfigtest \
	  ./zdbslinspecttest ./zdbslschematest ./zdbslplantest
