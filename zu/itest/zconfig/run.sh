#!/bin/sh
set -eu
fixture_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
case ${1-} in
  cli) exec python3 "$fixture_dir/cli.py" ;;
  sdk) exec python3 "$fixture_dir/sdk.py" ;;
  cross) exec python3 "$fixture_dir/cross.py" ;;
  deps) exec python3 "$fixture_dir/deps.py" ;;
  tui) exec python3 "$fixture_dir/tui.py" ;;
  installer) exec python3 "$fixture_dir/installer.py" ;;
  *) printf 'Usage: %s cli|sdk|cross|deps|tui|installer\n' "$0" >&2; exit 2 ;;
esac
