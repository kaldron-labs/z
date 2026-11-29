#!/bin/sh
set -eu

fixture_dir=$(dirname "$0")
set -- "$Z_FIX_TEST_BINARY"
if test "$Z_FIX_TEST_TRANSPORT" = tls; then
  set -- "$Z_TAP_INTERPRETER" "$fixture_dir/tls-test.sh" --direct "$@"
fi
if test "$Z_FIX_TEST_AFXDP" = ON; then
  set -- "$Z_FIX_TEST_BASH" "$fixture_dir/transport-fixture.sh" "$@"
fi
exec "$@"
