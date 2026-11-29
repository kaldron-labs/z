METASOURCES = AUTO
EXTRA_DIST = README.md zconfig/run.sh zconfig/legacy.txt \
	zconfig/cli.py zconfig/sdk.py zconfig/cross.py zconfig/deps.py \
	zconfig/tui.py zconfig/installer.py zconfig/fixture.py zconfig/terminal.py
if LINUX
AM_CPPFLAGS = -I$(top_srcdir)/zu/src @Z_CPPFLAGS@ \
	-DZCONFIG_FIXTURES='"$(abs_srcdir)/zconfig/run.sh"'
AM_CXXFLAGS = @Z_CXXFLAGS@
AM_LDFLAGS = @Z_LDFLAGS@
LDADD = $(top_builddir)/zu/src/libZu.la @Z_MT_LIBS@ @Z_LIBS@
noinst_PROGRAMS = zconfigtest
zconfigtest_SOURCES = zconfigtest.cc
endif

include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: all
if LINUX
	zprove ./zconfigtest
endif
