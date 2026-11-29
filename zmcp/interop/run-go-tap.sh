#!/bin/sh
printf 'TAP version 13\n1..1\n'
if ./zmcp-go-suite -test.v -test.timeout=3m > go-suite.log 2>&1; then
  printf 'ok 1 - MCP Go interoperability\n'
else
  sed 's/^/# /' go-suite.log
  printf 'not ok 1 - MCP Go interoperability\n'
  exit 1
fi
