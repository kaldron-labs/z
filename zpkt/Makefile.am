METASOURCES = AUTO
SUBDIRS = src
if PKT_PACKET
SUBDIRS += afp
endif
if PKT_XDP
SUBDIRS += xdp
endif
if SF
SUBDIRS += sf
endif
if DPDK
SUBDIRS += dpdk
endif
if MLX
SUBDIRS += mlx
endif
SUBDIRS += test util itest

include $(top_srcdir)/scripts/test-logdir.mk

.PHONY: test
test: all
	$(MAKE) $(AM_MAKEFLAGS) -C test test
	$(MAKE) $(AM_MAKEFLAGS) -C itest test
