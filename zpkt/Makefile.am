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

z_integration_targets = util:all itest:test

z_packet_targets = $(addprefix production-,$(filter-out test util itest,$(SUBDIRS)))
.PHONY: production $(z_packet_targets)
production: $(z_packet_targets)

$(z_packet_targets): production-%:
	+$(MAKE) $(AM_MAKEFLAGS) -C $* all

production-afp production-xdp production-sf production-dpdk production-mlx: production-src

z_module_production_dirs =
module-test-production: production

include $(top_srcdir)/scripts/module-tests.mk
