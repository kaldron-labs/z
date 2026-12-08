#!/bin/sh
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$here/../../zi/itest/zi-test-residue.sh"
zi_residue_init zmcp-go-interop
trap 'status=$?; zi_residue_finish "$status"' EXIT
log=$(zi_residue_path go-suite.log)
printf 'TAP version 13\n1..1\n'
if ./zmcp-go-suite -test.v -test.timeout=3m >"$log" 2>&1; then
  printf 'ok 1 - MCP Go interoperability\n'
else
  sed 's/^/# /' "$log"
  printf 'not ok 1 - MCP Go interoperability\n'
  exit 1
fi
