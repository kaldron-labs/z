z_test_logdir_override := $(or $(z_test_parent_logdir),$(Z_LOGDIR))
z_test_temp_base := $(TMPDIR)
z_test_logdir = $(or $(shell TMPDIR="$(z_test_temp_base)" $(SHELL) "$(abs_top_srcdir)/scripts/test-logdir" \
	"$(abs_top_srcdir)" "$(abs_top_builddir)" "$(z_test_logdir_override)"), \
	$(error Cannot prepare the Z test artifact directory))

# Recursive Make also forwards command-line assignments via MAKEFLAGS.
# Pass the normalized path separately so children keep the parent's root.
test: export z_test_parent_logdir = $(z_test_logdir)
test: override export Z_LOGDIR = $(z_test_logdir)
test: override export TMPDIR = $(Z_LOGDIR)
