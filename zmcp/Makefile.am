METASOURCES = AUTO
SUBDIRS = src test itest example interop

z_integration_targets = itest:test
if HAVE_GO
z_integration_targets += interop:test
endif

include $(top_srcdir)/scripts/module-tests.mk
