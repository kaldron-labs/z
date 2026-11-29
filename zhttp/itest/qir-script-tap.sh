#!/bin/sh
set -eu

printf '1..1\n'
if sh "$ZHTTP_QIR_SOURCE/zhttp/itest/qir-script-test.sh" \
    "$ZHTTP_QIR_SOURCE" "$ZHTTP_QIR_BUILD" > qir.log 2>&1; then
  printf 'ok 1 - QIR script fixtures\n'
else
  printf 'not ok 1 - QIR script fixtures\n'
  sed 's/^/# /' qir.log
fi
