#!/bin/sh
set -eu

set -- --peer "$Z_GRPC_PEER" --client "$Z_GRPC_CLIENT" --server "$Z_GRPC_SERVER"
if test "${Z_GRPC_GO_H3:-0}" = 1; then
  set -- --h3 "$@"
fi
exec "$Z_GRPC_PYTHON" "$Z_GRPC_RUNNER" "$@"
