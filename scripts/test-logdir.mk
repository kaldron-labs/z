z_test_logdir_override := $(Z_LOGDIR)
z_test_temp_base := $(TMPDIR)
z_test_logdir = $(or $(shell TMPDIR="$(z_test_temp_base)" $(SHELL) "$(abs_top_srcdir)/scripts/test-logdir" \
	"$(abs_top_srcdir)" "$(abs_top_builddir)" "$(z_test_logdir_override)"), \
	$(error Cannot prepare the Z test artifact directory))

test: export Z_LOGDIR = $(z_test_logdir)
test: export TMPDIR = $(Z_LOGDIR)
