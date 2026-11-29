METASOURCES = AUTO
SUBDIRS = src test itest bench
if PGEXT
SUBDIRS += ext
endif
z_integration_targets = itest:test

include $(top_srcdir)/scripts/module-tests.mk
