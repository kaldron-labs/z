#!/usr/bin/env bash
set -euo pipefail

if [[ $EUID != 0 || ${ZPKT_RUN_FIXTURE:-0} != 1 ]]; then
  printf '1..0 # SKIP requires root and ZPKT_RUN_FIXTURE=1\n'
  exit 0
fi

modes=(udp mixed raw)
if [[ ${ZUTCP_TEST_RAW_AFP:-0} == 1 ]]; then modes+=(raw-afp); fi
printf 'TAP version 13\n1..%s\n' "$((${#modes[@]} * 2))"
number=0
for family in 4 6; do
  for mode in "${modes[@]}"; do
    number=$((number + 1))
    if unshare --net bash ./zutcpudpfixture.sh "$family" "$mode" >&2; then
      printf 'ok %s - IPv%s %s\n' "$number" "$family" "$mode"
    else
      printf 'not ok %s - IPv%s %s\n' "$number" "$family" "$mode"
    fi
  done
done
