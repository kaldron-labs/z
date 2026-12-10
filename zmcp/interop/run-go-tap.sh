#!/bin/sh
set -eu

printf 'TAP version 13\n1..1\n'
if ./zmcp-go-suite -test.v -test.timeout=3m >&2; then
  printf 'ok 1 - MCP Go interoperability\n'
else
  printf 'not ok 1 - MCP Go interoperability\n'
  exit 1
fi
