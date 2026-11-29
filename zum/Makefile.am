METASOURCES = AUTO
SUBDIRS = src test itest example interop
dist_noinst_DATA = README.md

z_integration_targets = interop:test
if SQLITE
z_integration_targets += itest:test
endif

include $(top_srcdir)/scripts/module-tests.mk
