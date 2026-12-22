#!/usr/bin/env bash
set -euo pipefail

run() {
  local ns=$1 uid=$2 gid=$3
  local caps=${ZMQ_RUN_CAPS-+net_raw}
  shift 3
  sudo -n ip netns exec "$ns" unshare --uts sh -ec '
    hostname "$1"
    uid=$2
    gid=$3
    caps=$4
    shift 4
    exec setpriv --reuid "$uid" --regid "$gid" --init-groups \
      --inh-caps "$caps" --ambient-caps "$caps" -- "$@"
  ' fixture "$ns" "$uid" "$gid" "$caps" "$@"
}

if [[ ${1-} == --peer ]]; then
  shift
  run "$ZMQ_PEER_NS" "$(id -u)" "$(id -g)" "$@"
  exit
fi

native=0
shared=0
afp=
while [[ ${1-} == --* ]]; do
  case $1 in
    --native) native=1 ;;
    --shared) shared=1 ;;
    --afp) afp=1 ;;
    *) printf 'Unknown option %s\n' "$1" >&2; exit 2 ;;
  esac
  shift
done
if [[ $# != 1 || ($shared == 1 && ($native == 1 || -n $afp)) ]]; then
  printf 'Usage: %s [--native | --shared] [--afp] BUILD_DIR\n' "$0" >&2
  exit 2
fi

build=$(realpath "$1")
launcher=$(realpath "$0")
tag=zmqpgm-$$-$RANDOM
hub=$tag-hub
peer=$tag-peer
group=239.192.42.2
namespaces=()
capture_pid=

cleanup() {
  if [[ -n $capture_pid ]]; then
    kill -TERM "$capture_pid" 2>/dev/null || true
    wait "$capture_job" || true
  fi
  for ns in "${namespaces[@]}"; do
    local pid
    for pid in $(sudo -n ip netns pids "$ns"); do
      sudo -n kill "$pid" 2>/dev/null || true
    done
    sudo -n ip netns delete "$ns"
    sudo -n rm -f "/etc/netns/$ns/hosts"
    sudo -n rmdir "/etc/netns/$ns"
  done
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

add_namespace() {
  local ns=$1 ipv4=$2
  sudo -n ip netns add "$ns"
  namespaces+=("$ns")
  sudo -n mkdir -p "/etc/netns/$ns"
  printf '127.0.0.1 localhost\n%s %s\n' "$ipv4" "$ns" |
    sudo -n tee "/etc/netns/$ns/hosts" >/dev/null
  sudo -n ip -n "$ns" link set lo up
}

add_address() {
  local ns=$1 dev=$2 ipv4=$3
  sudo -n ip -n "$ns" addr add "$ipv4/24" dev "$dev"
  sudo -n ip -n "$ns" link set "$dev" up
  sudo -n ip -n "$ns" route add "$group/32" dev "$dev"
}

add_namespace "$hub" 192.0.2.1
if [[ $shared == 1 ]]; then
  sudo -n ip -n "$hub" link add pgm0 type veth peer name pgm1
  sudo -n ip -n "$hub" link set pgm1 up
  peer_env=(env -u ZMQ_PEER_NETWORK -u ZMQ_PEER_LAUNCH -u ZMQ_PEER_NS)
else
  add_namespace "$peer" 192.0.2.2
  sudo -n ip -n "$hub" link add pgm0 type veth peer name pgm1 netns "$peer"
  add_address "$peer" pgm1 192.0.2.2
  peer_env=(env "ZMQ_PEER_NETWORK=192.0.2.2;$group" "ZMQ_PEER_LAUNCH=$launcher" "ZMQ_PEER_NS=$peer")
fi
add_address "$hub" pgm0 192.0.2.1

if [[ -n $afp ]]; then
  hub_mac=$(sudo -n ip -n "$hub" -o link show dev pgm0 | awk '{for (i=1;i<NF;i++) if ($i=="link/ether") print $(i+1)}')
  peer_mac=$(sudo -n ip -n "$peer" -o link show dev pgm1 | awk '{for (i=1;i<NF;i++) if ($i=="link/ether") print $(i+1)}')
  sudo -n ip -n "$peer" neigh replace 192.0.2.1 lladdr "$hub_mac" nud permanent dev pgm1
  sudo -n ip -n "$hub" neigh replace 192.0.2.2 lladdr "$peer_mac" nud permanent dev pgm0
  # Drop the one marked original in the peer namespace. Its RDATA can pass.
  if [[ $native == 1 ]]; then
    rule='meta l4proto 113 @th,32,8 4 @th,192,16 0x4c35'
  else
    rule='udp dport 21201 @th,96,8 4 @th,256,16 0x4c35'
  fi
  sudo -n ip netns exec "$peer" nft -f - <<EOF
table inet pgm_fixture {
  chain input {
    type filter hook input priority filter; policy accept;
    $rule counter drop
  }
}
EOF
  export ZMQ_RUN_CAPS=+net_raw,+net_admin
  peer_env+=(ZMQ_AFP=1)
fi

if [[ -n ${ZMQ_CAPTURE-} ]]; then
  capture=$(realpath -m "$ZMQ_CAPTURE")
  : >"$capture.pid"
  : >"$capture.log"
  capture_ns=$hub
  capture_dev=pgm0
  if [[ -n $afp ]]; then
    capture_ns=$peer
    capture_dev=pgm1
  fi
  sudo -n ip netns exec "$capture_ns" sh -c '
    echo "$$"
    exec tcpdump --immediate-mode -U -s 2048 -i "$3" -Z "$1" -w "$2" "udp port 21201 or ip proto 113"
  ' capture "$(id -un)" "$capture" "$capture_dev" >"$capture.pid" 2>"$capture.log" &
  capture_job=$!
  for ((i=0; i<100; ++i)); do
    if [[ -s $capture.pid ]]; then read -r capture_pid <"$capture.pid"; fi
    if [[ -n $capture_pid ]] && grep -q 'listening on' "$capture.log"; then break; fi
    sleep .02
  done
  [[ -n $capture_pid ]] && grep -q 'listening on' "$capture.log"
fi

status=0
run "$hub" "$(id -u)" "$(id -g)" "${peer_env[@]}" \
  "ZMQ_NETWORK=192.0.2.1;$group" "ZMQ_NATIVE=$native" "ZMQ_WINDOW=${ZMQ_WINDOW-}" \
  ctest --test-dir "$build" -L '^zmq_pgm-integration$' --no-tests=error --output-on-failure || status=$?
if [[ -n $afp ]]; then
  counters=$(sudo -n ip netns exec "$peer" nft list chain inet pgm_fixture input)
  printf '%s\n' "$counters"
  if ! grep -q 'counter packets 1 bytes' <<<"$counters"; then status=1; fi
fi
exit "$status"
