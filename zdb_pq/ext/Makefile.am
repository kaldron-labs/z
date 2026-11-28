# Each extension uses PGXS from the PostgreSQL installation selected by PG_CONFIG.
PYTHON = python3
uint_make = $(MAKE) $(AM_MAKEFLAGS) -C pguint128 -f $(abs_srcdir)/pguint128/Makefile \
	VPATH=$(abs_srcdir)/pguint128 PG_CONFIG="$(PG_CONFIG)" PYTHON="$(PYTHON)"
libz_make = $(MAKE) $(AM_MAKEFLAGS) -C libz -f $(abs_srcdir)/libz/Makefile \
	VPATH=$(abs_srcdir)/libz PG_CONFIG="$(PG_CONFIG)" \
	ZU_SRCDIR=$(abs_top_srcdir)/zu/src ZU_BUILDDIR=$(abs_top_builddir)/zu/src

# Build operators.c first because its generator also writes operators.sql.
all-local:
	@test -f "$(srcdir)/pguint128/Makefile" || { echo "Initialize pguint128 with git submodule update --init zdb_pq/ext/pguint128" >&2; exit 1; }
	$(MKDIR_P) pguint128/test/sql libz
	$(uint_make) operators.c
	$(uint_make) all
	$(libz_make) all

install-exec-local: all-local
	$(uint_make) install
	$(libz_make) install

installcheck-local:
	$(uint_make) installcheck
	$(libz_make) installcheck

uninstall-local:
	$(uint_make) uninstall
	$(libz_make) uninstall

clean-local:
	if test -f "$(srcdir)/pguint128/Makefile" && test -d pguint128; then $(uint_make) clean; fi
	if test -d libz; then $(libz_make) clean; fi

EXTRA_DIST = libz/Makefile libz/libz.control libz/magic.c \
	libz/zbitmap.c libz/zbitmap.sql libz/zdecimal.c libz/zdecimal.sql \
	libz/ztime.c libz/ztime.sql libz/test \
	pguint128/LICENSE pguint128/Makefile pguint128/README.md pguint128/generate.py \
	pguint128/aggregates.c pguint128/hash.c pguint128/hash.sql pguint128/hex.c \
	pguint128/hex.sql pguint128/inout.c pguint128/magic.c pguint128/misc.c \
	pguint128/ntoa.h pguint128/ntoa_test.c pguint128/uint.control pguint128/uint.h \
	pguint128/uint.sql pguint128/unumeric.c pguint128/unumeric.h \
	pguint128/test/expected pguint128/test/sql/drop.sql pguint128/test/sql/hash.sql \
	pguint128/test/sql/hex.sql pguint128/test/sql/init.sql pguint128/test/sql/misc.sql
