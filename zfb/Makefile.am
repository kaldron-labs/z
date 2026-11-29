METASOURCES = AUTO
SUBDIRS = src test itest
DIST_SUBDIRS = src test itest interop
EXTRA_DIST = README.md

include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: all
	$(MAKE) $(AM_MAKEFLAGS) -C test test
	$(MAKE) $(AM_MAKEFLAGS) -C itest test
