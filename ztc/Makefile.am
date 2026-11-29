METASOURCES = AUTO
EXTRA_DIST = ztcagent.conf README.md
SUBDIRS = src test itest example
DIST_SUBDIRS = src test itest example interop

include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: all
	$(MAKE) $(AM_MAKEFLAGS) -C test test
	$(MAKE) $(AM_MAKEFLAGS) -C itest test
