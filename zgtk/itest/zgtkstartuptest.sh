#!/bin/sh
set -eu
runner=${ZGTK_XVFB_RUN:-xvfb-run}
if ! command -v "$runner" >/dev/null 2>&1; then
  echo '1..0 # SKIP xvfb-run is required for the isolated GTK startup test'
  exit 0
fi
exec "$runner" -a "${ZGTK_STARTUP_BIN:?}"
