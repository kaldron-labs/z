#!/bin/sh
set -eu

if test "$Z_FIX_TEST_AFXDP" = ON && test -z "${ZFIX_RUN_AFXDP-}"; then
  printf '%s\n' '1..0 # SKIP ZFIX_RUN_AFXDP is required'
  exit 0
fi
fixture_dir=$(dirname "$0")
set -- "$Z_FIX_TEST_BINARY"
if test "$Z_FIX_TEST_TRANSPORT" = tls; then
  set -- "$Z_FIX_TEST_SHELL" "$fixture_dir/tls-test.sh" --direct "$@"
fi
if test "$Z_FIX_TEST_AFXDP" = ON; then
  set -- "$Z_FIX_TEST_BASH" "$fixture_dir/transport-fixture.sh" "$@"
fi
exec "$@"
