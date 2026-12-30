#!/bin/sh
# Explicit opt-in: public Bluetooth address is eth0's permanent MAC plus one.
set -eu
device=/sys/firmware/devicetree/base/soc@0/remoteproc@a204000
lib=/usr/local/lib/cloudkey/bluetooth
find_state() {
    found=
    for node in /sys/class/remoteproc/remoteproc*; do
        [ -r "$node/name" ] || continue
        case "$(cat "$node/name")" in
            *a204000*) [ -z "$found" ] || return 1; found=$node/state ;;
        esac
    done
    [ -n "$found" ] && [ -r "$found" ]
}
case "${1:-}" in
    start)
        [ "$(uname -r)" = 6.18.67-cloudkey ]
        [ "$(tr -d '\000' < "$device/smd-edge/wcnss/wifi/status")" = disabled ]
        "$lib/bt-public-from-eth" --check
        modprobe qrtr
        modprobe qrtr_smd
        modprobe wcnss_ctrl
        modprobe btqcomsmd
        modprobe qcom_wcnss_pil
        find_state || { echo 'WCNSS remote processor not found' >&2; exit 1; }
        [ "$(cat "$found")" = offline ] || { echo 'WCNSS was not offline' >&2; exit 1; }
        started=0
        cleanup() {
            if [ "$started" = 1 ] && [ "$(cat "$found")" = running ]; then
                echo stop > "$found" || echo 'Could not stop WCNSS' >&2
            fi
        }
        trap cleanup EXIT
        echo start > "$found"
        started=1
        i=0
        while [ "$i" -lt 45 ]; do
            if timeout 5 "$lib/bt-index-probe" --unconfigured 2>/dev/null | grep -qx hci0; then
                "$lib/bt-public-from-eth"
                trap - EXIT
                echo 'Cloud Key Bluetooth controller ready'
                exit 0
            fi
            i=$((i + 1))
            sleep 1
        done
        echo 'Unconfigured Bluetooth controller did not appear' >&2
        exit 1
        ;;
    stop)
        if find_state && [ "$(cat "$found")" = running ]; then echo stop > "$found"; fi
        echo 'Cloud Key WCNSS stopped'
        ;;
    *) echo "Usage: $0 start|stop" >&2; exit 2 ;;
esac
