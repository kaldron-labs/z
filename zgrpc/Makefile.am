METASOURCES = AUTO
SUBDIRS = src test itest interop
EXTRA_DIST = README.md

z_integration_targets = itest:test
if HAVE_GO
z_integration_targets += interop:go-itest
endif

include $(top_srcdir)/scripts/module-tests.mk
