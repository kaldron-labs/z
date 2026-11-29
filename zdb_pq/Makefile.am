METASOURCES = AUTO
SUBDIRS = src test itest bench
if PGEXT
SUBDIRS += ext
endif
include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: all
	$(MAKE) $(AM_MAKEFLAGS) -C test test
	$(MAKE) $(AM_MAKEFLAGS) -C itest test
