#!/usr/bin/env bash
set -euo pipefail
[[ ${ZPKT_RUN_FIXTURE:-0} == 1 ]]
[[ $(readlink /proc/self/ns/net) != $(readlink /proc/1/ns/net) ]]
# iproute2 enumerates /run/netns while formatting link details. Isolate
# the names as well as their mounts when other network fixtures run.
if [[ ${ZUTCP_UDP_PRIVATE_NETNS:-0} != 1 ]]; then
  exec unshare --mount --propagation private bash -ec '
    mkdir -p /run/netns
    mount -t tmpfs tmpfs /run/netns
    export ZUTCP_UDP_PRIVATE_NETNS=1
    exec bash "$@"
  ' _ "$0" "$@"
fi
family=${1:-4}
mode=${2:-mixed}
[[ $family == 4 || $family == 6 ]]
[[ $mode == udp || $mode == mixed || $mode == raw || $mode == raw-afp ]]

root=$(cd "$(dirname "$0")" && pwd)
client=zutcp-udp-client-$$
server=zutcp-udp-server-$$
cleanup() {
  ip -n "$client" link del zutcpua 2>/dev/null || true
  ip netns del "$client" 2>/dev/null || true
  ip netns del "$server" 2>/dev/null || true
}
trap cleanup EXIT
ip netns add "$client"
ip netns add "$server"
ip -n "$client" link add zutcpua numrxqueues 1 numtxqueues 1 type veth peer name zutcpub \
  numrxqueues 1 numtxqueues 1
ip -n "$client" link set zutcpub netns "$server"
ip -n "$client" link set zutcpua addrgenmode none up
ip -n "$server" link set zutcpub addrgenmode none up
if [[ $family == 6 ]]; then
  a=2001:db8:2::1 b=2001:db8:2::2 alternate=2001:db8:2::3 gateway=2001:db8:2::4 prefix=128
  ip -n "$client" -6 addr add "$a/$prefix" dev zutcpua nodad
  ip -n "$server" -6 addr add "$b/$prefix" dev zutcpub nodad
else
  a=198.18.2.1 b=198.18.2.2 alternate=198.18.2.3 gateway=198.18.2.4 prefix=32
  ip -n "$client" addr add "$a/$prefix" dev zutcpua
  ip -n "$server" addr add "$b/$prefix" dev zutcpub
fi
mac_a=$(ip -n "$client" -o link show zutcpua | sed -n 's/.*link\/ether \([^ ]*\).*/\1/p')
mac_b=$(ip -n "$server" -o link show zutcpub | sed -n 's/.*link\/ether \([^ ]*\).*/\1/p')
ip -n "$client" "-$family" route add "$b/$prefix" dev zutcpua src "$a"
ip -n "$server" "-$family" route add "$a/$prefix" dev zutcpub src "$b"
ip -n "$client" "-$family" neigh add "$b" lladdr "$mac_b" nud permanent dev zutcpua
ip -n "$client" "-$family" route add "$alternate/$prefix" dev zutcpua src "$a"
ip -n "$client" "-$family" neigh add "$alternate" lladdr "$mac_b" nud permanent dev zutcpua
ip -n "$server" "-$family" neigh add "$a" lladdr "$mac_a" nud permanent dev zutcpub
ip netns exec "$client" ethtool -K zutcpua tx off tso off gso off gro off >/dev/null
ip netns exec "$server" ethtool -K zutcpub tx off tso off gso off gro off >/dev/null

node "$root/zutcp-udp-peers" "$root/zutcpudptest" "$client" "$server" \
  "$a" "$b" "$mode" "$family" "$mac_b" "$alternate" "$gateway"
