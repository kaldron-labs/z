#!/bin/sh
set -eu

if test -n "${Z_FIX2_SKIP-}"; then
  printf '1..0 # SKIP %s\n' "$Z_FIX2_SKIP"
  exit 0
fi

n=0
failures=0
printf '1..4\n'
for role in client server; do
  for mode in live recovery; do
    n=$((n + 1))
    output="fix2-native-$role-$mode.log"
    if "$Z_FIX2_PYTHON" "$Z_FIX2_DRIVER" "$Z_FIX2_NATIVE" "$Z_FIX2_PEER" \
      --role "$role" --mode "$mode" >"$output" 2>&1; then
      printf 'ok %d - native FIXP %s with fix2 %s\n' "$n" "$role" "$mode"
    else
      printf 'not ok %d - native FIXP %s with fix2 %s\n' "$n" "$role" "$mode"
      sed 's/^/# /' "$output"
      failures=1
    fi
  done
done
exit "$failures"
