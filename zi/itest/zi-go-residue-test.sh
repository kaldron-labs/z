#!/bin/sh
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
export GOPROXY=off GOSUMDB=off GOTOOLCHAIN=local GOTELEMETRY=off

printf '1..1\n'
if "${ZI_TEST_GO:-go}" -C "$here/residue" test -p 1 -count=1 ./... >&2; then
  printf 'ok 1 - Zi Go residue helper\n'
else
  printf 'not ok 1 - Zi Go residue helper\n'
  exit 1
fi
