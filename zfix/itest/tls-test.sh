#!/bin/sh
set -eu
direct=no
if test "${1-}" = --direct; then
  direct=yes
  shift
fi
zfix_tmp=$(mktemp -d "${TMPDIR:-/tmp}/zfix-tls.XXXXXXXX")
trap 'rm -rf "$zfix_tmp"' EXIT HUP INT TERM
if ! "${ZFIX_TEST_OPENSSL:-openssl}" req -x509 -newkey rsa:2048 -nodes -days 1 \
  -subj /CN=localhost -addext subjectAltName=DNS:localhost,IP:127.0.0.1 \
  -keyout "$zfix_tmp/key.pem" -out "$zfix_tmp/cert.pem" \
  > "$zfix_tmp/openssl.log" 2>&1; then
  cat "$zfix_tmp/openssl.log" >&2
  exit 1
fi
export ZFIX_TEST_CERT="$zfix_tmp/cert.pem"
export ZFIX_TEST_KEY="$zfix_tmp/key.pem"
if test "$direct" = yes; then
  "$@"
else
  zprove "$@"
fi
