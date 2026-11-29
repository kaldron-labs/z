#!/bin/sh

set -eu

if test "${ZWS_BINANCE:-0}" != 1; then
  if test "${ZWS_BINANCE_TAP:-0}" = 1; then
    printf '1..0 # SKIP set ZWS_BINANCE=1 to run the public Binance integration test\n'
    exit 0
  fi
  echo "set ZWS_BINANCE=1 to run the public Binance integration test" >&2
  exit 77
fi

client=${ZWS_CLIENT:-../src/zws}
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$here/../../zi/itest/zi-test-residue.sh"
zi_residue_init zws-binance
output=$(zi_residue_path output)
trap 'status=$?; zi_residue_finish "$status"' EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

set -- --timeout=25 --messages=2 --ping-interval=1 --pong-timeout=5 \
  --require-pong \
  --message='{"method":"SUBSCRIBE","params":["btcusdt@trade"],"id":1}' \
  wss://stream.binance.com:9443/ws
if test -n "${ZWS_CA_PATH:-}"; then
  set -- --ca="$ZWS_CA_PATH" "$@"
fi

status=0
"${ZWS_TIMEOUT:-timeout}" 30 "$client" "$@" >"$output" || status=$?
if test "$status" -eq 0; then
  LC_ALL=C grep -Eq '"(result":null|"e":"trade")' "$output" || status=$?
fi
if test "${ZWS_BINANCE_TAP:-0}" = 1; then
  printf '1..1\n'
  if test "$status" -eq 0; then
    printf 'ok 1 - WebSocket subscription reply or trade message\n'
  else
    printf 'not ok 1 - WebSocket subscription reply or trade message\n'
  fi
fi
exit "$status"
