#!/usr/bin/env bash
set -euo pipefail

if [[ $EUID != 0 || ${ZPKT_RUN_FIXTURE:-0} != 1 ]]; then
  printf '1..0 # SKIP requires root and ZPKT_RUN_FIXTURE=1\n'
  exit 0
fi

printf 'TAP version 13\n1..4\n'
number=0
for family in 4 6; do
  for mode in udp mixed; do
    number=$((number + 1))
    output="udp-$family-$mode.log"
    if unshare --net bash ./zutcpudpfixture.sh "$family" "$mode" > "$output" 2>&1; then
      printf 'ok %s - IPv%s %s\n' "$number" "$family" "$mode"
    else
      printf 'not ok %s - IPv%s %s\n' "$number" "$family" "$mode"
      sed 's/^/# /' "$output"
    fi
  done
done
