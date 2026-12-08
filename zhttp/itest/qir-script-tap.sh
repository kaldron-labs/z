#!/bin/sh
set -eu
. "$ZHTTP_QIR_SOURCE/zi/itest/zi-test-residue.sh"
zi_residue_init zhttpqir-script-test
trap 'status=$?; zi_residue_finish "$status"' EXIT
log=$(zi_residue_path qir.log)

printf '1..1\n'
if sh "$ZHTTP_QIR_SOURCE/zhttp/itest/qir-script-test.sh" \
    "$ZHTTP_QIR_SOURCE" "$ZHTTP_QIR_BUILD" >"$log" 2>&1; then
  printf 'ok 1 - QIR script fixtures\n'
else
  printf 'not ok 1 - QIR script fixtures\n'
  sed 's/^/# /' "$log"
  exit 1
fi
