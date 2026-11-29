#!/bin/sh
set -eu

printf '1..1\n'
case "$Z_ZI_RESIDUE_LANGUAGE" in
  shell) set -- "$Z_ZI_RESIDUE_SOURCE/zi-test-residue-test.sh" ;;
  python)
    export PYTHONDONTWRITEBYTECODE=1
    set -- "$Z_ZI_RESIDUE_SOURCE/zi_test_residue_test.py"
    ;;
  go)
    export GOPROXY=off GOSUMDB=off GOTOOLCHAIN=local GOTELEMETRY=off GOCACHE="$TMPDIR/go-cache"
    set -- -C "$Z_ZI_RESIDUE_SOURCE/residue" test -p 1 -count=1 ./...
    ;;
esac
if "$Z_ZI_RESIDUE_TOOL" "$@" >residue.log 2>&1; then
  printf 'ok 1 - Zi %s residue helper\n' "$Z_ZI_RESIDUE_LANGUAGE"
else
  printf 'not ok 1 - Zi %s residue helper\n' "$Z_ZI_RESIDUE_LANGUAGE"
  sed 's/^/# /' residue.log
fi
