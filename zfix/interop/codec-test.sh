#!/bin/sh
set -eu

fail() {
  printf '1..1\nnot ok 1 - %s\n' "$1"
  exit "${2:-1}"
}

if test "$#" -ne 3; then
  echo "usage: codec-test.sh NATIVE_CODEC QUICKFIX_CODEC FIX44.xml" >&2
  fail 'codec fixture arguments' 2
fi
zfix_native=$1
zfix_peer=$2
zfix_dict=$3
lock=$(dirname "$0")/quickfix.lock
test -r "$lock" || fail 'read the QuickFIX dictionary pin'
. "$lock"
printf '%s  %s\n' "$QUICKFIX_FIX44_SHA256" "$zfix_dict" | sha256sum -c - >&2 ||
  fail 'canonical FIX44 dictionary'
zfix_tmp=$(mktemp -d "${TMPDIR:-/tmp}/zfix-codec-peer.XXXXXXXX") ||
  fail 'codec fixture workspace'
trap 'rm -rf "$zfix_tmp"' EXIT
trap 'exit 1' HUP INT TERM
"$zfix_native" --frames "$zfix_tmp" >&2 || fail 'generate native FIX frames'

# The peer emits one top-level assertion. Reserve one additional assertion
# for the reverse-direction frame check, leaving the peer's subtests intact.
(
  peer_status=0
  "$zfix_peer" "$zfix_dict" "$zfix_tmp/order.fix" "$zfix_tmp/groups.fix" \
    "$zfix_tmp/ack.fix" "$zfix_tmp/fill.fix" "$zfix_tmp/cancel.fix" \
    "$zfix_tmp/replace.fix" "$zfix_tmp/text.fix" "$zfix_tmp/heavy.fix" \
    "$zfix_tmp/xml.fix" "$zfix_tmp/xmlbytes.fix" "$zfix_tmp/auth.fix" \
    "$zfix_tmp/signed.fix" || peer_status=$?
  printf '%s\n' "$peer_status" >"$zfix_tmp/status"
) | sed -u 's/^1\.\.1\r\?$/1..2/'
read -r peer_status <"$zfix_tmp/status"
if "$zfix_native" --check-frames "$zfix_tmp" >&2; then
  printf 'ok 2 - native reverse-direction frame checks\n'
else
  printf 'not ok 2 - native reverse-direction frame checks\n'
  exit 1
fi
exit "$peer_status"
