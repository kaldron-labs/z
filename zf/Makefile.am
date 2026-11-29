METASOURCES = AUTO
SUBDIRS = src test
DIST_SUBDIRS = src test

include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: all
	$(MAKE) $(AM_MAKEFLAGS) -C test test
