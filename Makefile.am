ACLOCAL_AMFLAGS = -I m4
METASOURCES = AUTO
EXTRA_DIST = docs/TESTING.md docs/DEPENDENCIES.md docs/GUIDELINES.md zinstall zconfig .lsan-suppressions \
	.valgrind/openssl.valgrind.supp .valgrind/uring.valgrind.supp \
	.valgrind/helgrind.supp \
	scripts/qir-build-image scripts/qir-upload-image \
	scripts/qir-run-local scripts/qir-collect-results scripts/qir-report \
	scripts/toml-to-json scripts/test-logdir scripts/production.mk +	scripts/module-tests.mk
SUBDIRS = zu zm zt ze zf zi
if LINUX
SUBDIRS += zpkt
endif
SUBDIRS += zpb zfb zv zrl
if LINUX
SUBDIRS += zdbus
endif
SUBDIRS += ztcp ztls
if ZUTCP
SUBDIRS += zutcp
endif
SUBDIRS += zfix zquic
SUBDIRS += zhttp zws
SUBDIRS += zgrpc zrest
SUBDIRS += zjrpc zmcp
SUBDIRS += zdb
if LIBPQ
SUBDIRS += zdb_pq
endif
if SQLITE
SUBDIRS += zdb_sqlite
endif
SUBDIRS += zum
SUBDIRS += ztc
SUBDIRS += zdf
if GTK
SUBDIRS += zgtk
endif
# SUBDIRS += zdash

DIST_SUBDIRS = zu zm zt ze zf zi
if LINUX
DIST_SUBDIRS += zpkt zutcp
endif
DIST_SUBDIRS += zpb zfb zv zrl zdbus ztcp ztls zfix zquic \
	zhttp zws zgrpc zrest zjrpc zmcp zdb ztc \
	zdb_pq zdb_sqlite zdf zum zgtk # zdash

z_test_targets = run-test run-itest
include $(top_srcdir)/scripts/test-logdir.mk
include $(top_srcdir)/scripts/production.mk

.PHONY: test itest run-test run-itest
z_phase_modules = zu zm zt ze zf zi zv ztcp zdbus ztls zquic zpkt zutcp zfix \
	zhttp zws zfb zpb zgrpc zrest zjrpc zmcp zdb zdb_pq zdb_sqlite zdf \
	zrl ztc zum zgtk zdash
z_test_modules = $(filter $(SUBDIRS),$(z_phase_modules))

test itest: config.h
	+$(MAKE) $(AM_MAKEFLAGS) $(z_make_parallelism) run-$@

run-test: production-graph
	@for subdir in $(z_test_modules); do \
	  $(MAKE) $(AM_MAKEFLAGS) -C $$subdir test z_make_production_ready=1 || exit $$?; \
	done

run-itest: run-test
	@for subdir in $(z_test_modules); do \
	  $(MAKE) $(AM_MAKEFLAGS) -C $$subdir itest z_make_production_ready=1 || exit $$?; \
	done

ZHTTP_QIR_INSTALL_DIRS = zu/src zm/src zt/src ze/src zf/src zi/src zdbus/src ztcp/src \
	ztls/src zquic/src zhttp/src

.PHONY: zhttp-qir-build
zhttp-qir-build:
	$(MAKE) $(AM_MAKEFLAGS) -C zu/src all
	$(MAKE) $(AM_MAKEFLAGS) -C zm/src all
	$(MAKE) $(AM_MAKEFLAGS) -C zt/src all
	$(MAKE) $(AM_MAKEFLAGS) -C ze/src all
	$(MAKE) $(AM_MAKEFLAGS) -C zf/src all
	$(MAKE) $(AM_MAKEFLAGS) -C zi/src all
	$(MAKE) $(AM_MAKEFLAGS) -C zdbus/src all
	$(MAKE) $(AM_MAKEFLAGS) -C ztcp/src all
	$(MAKE) $(AM_MAKEFLAGS) -C ztls/src all
	$(MAKE) $(AM_MAKEFLAGS) -C zquic/src all
	$(MAKE) $(AM_MAKEFLAGS) -C zhttp/src all
	$(MAKE) $(AM_MAKEFLAGS) -C zhttp/util all
	$(MAKE) $(AM_MAKEFLAGS) -C zhttp/interop zhttpqir

.PHONY: zhttp-qir-image
zhttp-qir-image: zhttp-qir-build
	test "$(prefix)" = "/usr/local"
	rm -rf "$(abs_builddir)/zhttp/interop/qir-root"
	@for subdir in $(ZHTTP_QIR_INSTALL_DIRS); do \
	  $(MAKE) $(AM_MAKEFLAGS) -C $$subdir install \
	    DESTDIR="$(abs_builddir)/zhttp/interop/qir-root" || exit $$?; \
	done
	$(MAKE) $(AM_MAKEFLAGS) -C zhttp/interop qir-stage \
	  ZHTTP_QIR_ROOT="$(abs_builddir)/zhttp/interop/qir-root"
	"$(abs_srcdir)/scripts/qir-build-image" \
	  --root "$(abs_builddir)/zhttp/interop/qir-root" \
	  --tag "$${ZHTTP_QIR_IMAGE:-zhttp-qir:local}" \
	  --no-configure --no-clean --allow-dirty
	rm -rf "$(abs_builddir)/zhttp/interop/qir-root"
