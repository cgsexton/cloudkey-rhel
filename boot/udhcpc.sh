#!/bin/sh
set -eu
bb=/usr/local/bin/busybox
case "$1" in
  bound|renew)
    "$bb" ifconfig "$interface" "$ip" ${broadcast:+broadcast "$broadcast"} ${subnet:+netmask "$subnet"}
    "$bb" route del default dev "$interface" 2>/dev/null || :
    for gateway in ${router:-}; do "$bb" route add default gw "$gateway" dev "$interface" && break; done
    : > /etc/resolv.conf
    for server in ${dns:-}; do printf 'nameserver %s\n' "$server" >> /etc/resolv.conf; done
    ;;
  deconfig) "$bb" ifconfig "$interface" 0.0.0.0 ;;
esac
