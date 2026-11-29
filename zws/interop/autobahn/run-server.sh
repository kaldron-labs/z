#!/bin/sh

set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$here/image.lock"
image=${AUTOBAHN_IMAGE:-$ZWS_AUTOBAHN_IMAGE}
. "$here/../../../zi/itest/zi-test-residue.sh"
zi_residue_init "zwsautobahnserver"
trap 'status=$?; zi_residue_finish "$status"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
python3 "$here/../../../scripts/toml-to-json" \
  "$here/fuzzingclient.toml" >"$ZI_RESIDUE_DIR/fuzzingclient.json"

docker run --rm --pull=never --add-host=host.docker.internal:host-gateway \
  -v "$here:/config:ro" -v "$ZI_RESIDUE_DIR:/reports" \
  --user "$(id -u):$(id -g)" -w /config "$image" \
  wstest -m fuzzingclient -s /reports/fuzzingclient.json
