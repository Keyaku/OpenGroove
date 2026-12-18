#!/bin/sh
# Two friends on the internet, each behind a home router of its own, simulated on one machine without root (network namespaces
# in a user namespace): two copies of the game (muted, off screen, scratch directories, as net_pair.sh) find each other over a
# small DHT (net_nat.py), one asks by the other's friend code, the other accepts, the first invites, two rounds are played and
# must end alike. Both players' machines drop what they did not ask for, as a desktop's firewall does (SSDP's multicast let in).
#
#   tools/dev/net_nat.sh DISC [ENGINE_BINARY]
#   NET_NAT=cone (the default)   both routers keep a port's mapping for every destination: punched through
#   NET_NAT=symmetric            the host's router takes another port for each destination: no way through (must fail cleanly)
#   NET_NAT=pcp                  the same, but that router forwards a port when asked (PCP)
#   NET_NAT=upnp                 the same by UPnP, asked straight (the answer to a multicast search would be dropped)
#   NET_NAT=one-router           both behind one router, which does not loop its public address back
#   NET_NAT=no-internet          the same with no DHT to reach: the local network alone
#
# Exit 0 when the rounds ended alike on both, without a desync (symmetric: when both are still looking at the time's end).
set -u
DISC=$(realpath "${1:?usage: net_nat.sh DISC [ENGINE_BINARY]}")
HERE=$(cd "$(dirname "$0")" && pwd)
BIN=$(realpath "${2:-$HERE/../../engine/build/bust_a_groove}")
WAY=${NET_NAT:-cone}
T=${NET_NAT_TIMEOUT:-240}
if [ -z "${NET_NAT_INSIDE:-}" ]; then
	WORK=$(mktemp -d /tmp/net_nat.XXXXXX)
	trap 'rm -rf "$WORK"' EXIT
	NET_NAT_INSIDE=$WORK unshare -Urnm --kill-child --pid --fork --mount-proc "$0" "$DISC" "$BIN"
	exit $?
fi
WORK=$NET_NAT_INSIDE
mount -t tmpfs tmpfs /run
[ "$WAY" = symmetric ] && T=${NET_NAT_TIMEOUT:-75}

# net: the internet, a bridge with the DHT's nodes on it; r1, r2: the routers; h1, h2: the players
for n in net r1 r2 h1 h2; do
	ip netns add $n
	ip -n $n link set lo up
done
ip -n net link add br0 type bridge
ip -n net addr add 203.0.113.10/24 dev br0
ip -n net link set br0 up
for i in 1 2; do
	ip link add w$i netns r$i type veth peer name w$i netns net
	ip -n net link set w$i master br0 up
	ip -n r$i addr add 203.0.113.$i/24 dev w$i
	ip -n r$i link set w$i up
	ip -n r$i link add lan type bridge
	ip -n r$i addr add 192.168.$i.1/24 dev lan
	ip -n r$i link set lan up
	ip netns exec r$i sysctl -qw net.ipv4.ip_forward=1
	nat=masquerade
	[ $i = 1 ] && case $WAY in symmetric|pcp|upnp) nat="masquerade fully-random" ;; esac
	ip netns exec r$i nft -f - <<NFT
table ip nat {
	chain prerouting { type nat hook prerouting priority -100; }
	chain postrouting { type nat hook postrouting priority 100; oifname "w$i" $nat; }
}
table ip filter {
	chain forward { type filter hook forward priority 0; policy drop; ct state established,related accept; iifname "lan" oifname "w$i" accept; ct status dnat accept; }
	chain input { type filter hook input priority 0; policy drop; ct state established,related accept; iifname { "lan", "lo" } accept; }
}
NFT
done
for i in 1 2; do
	r=$i
	case $WAY in one-router|no-internet) r=1 ;; esac
	ip link add eth0 netns h$i type veth peer name p$i netns r$r
	ip -n r$r link set p$i master lan up
	ip -n h$i addr add 192.168.$r.1$i/24 brd + dev eth0
	ip -n h$i link set eth0 up
	ip -n h$i route add default via 192.168.$r.1
	ip netns exec h$i nft -f - <<NFT
table inet filter {
	chain input { type filter hook input priority 0; policy drop; ct state established,related accept; iifname "lo" accept; ip protocol icmp accept; ip daddr 239.255.255.250 udp dport 1900 accept; }
}
NFT
done
[ "$WAY" = no-internet ] || ip netns exec net python3 "$HERE/net_nat.py" dht 203.0.113.10 6881 8 >"$WORK/dht.out" 2>&1 &
case $WAY in pcp|upnp) ip netns exec r1 python3 "$HERE/net_nat.py" "$WAY" 192.168.1.1 w1 203.0.113.1 >"$WORK/router.out" 2>&1 & ;; esac
sleep 0.5

run() {   # NAME HOST ARGS...
	name=$1
	ns=$2
	shift 2
	mkdir -p "$WORK/$name/config" "$WORK/$name/data" "$WORK/$name/cache" "$WORK/$name/state"
	env SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=offscreen BUST_STRICT_DATA=1 BUST_DHT_BOOT=203.0.113.10:6881,203.0.113.10:6884 \
		XDG_CONFIG_HOME="$WORK/$name/config" XDG_DATA_HOME="$WORK/$name/data" XDG_CACHE_HOME="$WORK/$name/cache" \
		XDG_STATE_HOME="$WORK/$name/state" \
		ip netns exec "$ns" timeout "$T" "$BIN" --disc "$DISC" --debug on --autoplay good --speed 8 --net-auto --net-friend "$@" \
		>"$WORK/$name.out" 2>"$WORK/$name.err"
	echo $? >"$WORK/$name.exit"
}
# the inviting device hosts: h1's, behind the router that differs
run guest h2 &
GUEST=$!
code=
for _ in $(seq 1 $((T * 5))); do
	code=$(sed -n 's/.*friend code \([0-9A-Z-]*\).*/\1/p' "$WORK/guest.err" 2>/dev/null | head -1)
	[ -n "$code" ] && break
	[ -f "$WORK/guest.exit" ] && break
	sleep 0.2
done
[ -n "$code" ] || { echo "FAIL: no friend code in the log"; tail -5 "$WORK/guest.err"; exit 1; }
run host h1 "$code" &
wait $! $GUEST

fail=0
for s in host guest; do
	echo "$s: exit $(cat "$WORK/$s.exit")"
	grep '^net round' "$WORK/$s.out"
	[ "$(cat "$WORK/$s.exit")" = 0 ] || fail=1
done
h=$(grep '^net round' "$WORK/host.out" | sed 's/side [01]: //; s/, late .*//')
g=$(grep '^net round' "$WORK/guest.out" | sed 's/side [01]: //; s/, late .*//')
if [ "$WAY" = symmetric ]; then
	fail=0
	[ -z "$h$g" ] || fail=1
elif [ "$(echo "$h" | grep -c '^net round')" -lt 2 ] || [ "$h" != "$g" ] || echo "$h$g" | grep -q 'desyncs [1-9]'; then
	fail=1
fi
[ -f "$WORK/router.out" ] && cat "$WORK/router.out"
if [ $fail != 0 ] || [ -n "${NET_NAT_VERBOSE:-}" ]; then
	for s in host guest; do
		echo "--- $s's log"
		grep '^net' "$WORK/$s.err" | tail -25
	done
	[ -f "$WORK/dht.out" ] && { echo "--- the DHT"; tail -5 "$WORK/dht.out"; }
fi
[ $fail = 0 ] && echo "OK ($WAY)" || echo "FAIL ($WAY)"
exit $fail
