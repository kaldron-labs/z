METASOURCES = AUTO
SUBDIRS = src test example

include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: all
	$(MAKE) $(AM_MAKEFLAGS) -C test test
