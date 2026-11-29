METASOURCES = AUTO
SUBDIRS = src test util itest example interop bench
EXTRA_DIST = README.md CONTRACTS.md STATUS.md ENDPOINTS.md AUDIT.md STATE_AUDIT.md ENUM_AUDIT.md

z_integration_targets = util:all itest:test
if HAVE_QUICKFIX
z_integration_targets += interop:test
endif

include $(top_srcdir)/scripts/module-tests.mk
