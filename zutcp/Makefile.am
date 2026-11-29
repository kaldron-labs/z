METASOURCES = AUTO
SUBDIRS = src test util itest example interop bench

include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: all
	$(MAKE) $(AM_MAKEFLAGS) -C test test
	$(MAKE) $(AM_MAKEFLAGS) -C itest test
	$(MAKE) $(AM_MAKEFLAGS) -C interop test
