#!/bin/sh
# Read-only RC1 checks. Only print fixed labels and results.
set -eu
export LC_ALL=C
check() {
    label=$1
    shift
    if "$@"; then
        printf 'PASS  %s\n' "$label"
    else
        printf 'CHECK %s\n' "$label"
    fi
}

check 'OpenWrt 25.12.6' grep -qx "DISTRIB_RELEASE='25.12.6'" /etc/openwrt_release
check 'Linux 6.12.112' test "$(uname -r)" = 6.12.112
check 'E890 board' grep -qx 'ebyte,e890' /tmp/sysinfo/board_name
check '32 MiB layout' awk '
    $2=="00030000" && $4=="\"bootloader\"" {boot=1}
    $2=="00010000" && $4=="\"config\"" {cfg=1}
    $2=="00010000" && $4=="\"factory\"" {factory=1}
    $2=="01fb0000" && $4=="\"firmware\"" {fw=1}
    END {exit !(boot && cfg && factory && fw)}
' /proc/mtd
check 'Writable flash overlay mounted' awk '
    $2=="/overlay" && $3=="jffs2" && $4 ~ /(^|,)rw(,|$)/ {ok=1}
    END {exit !ok}
' /proc/mounts
check 'Ethernet device' test -d /sys/class/net/eth0
check 'Wi-Fi PHY' test -d /sys/class/ieee80211/phy0
check 'Auxiliary SPI device' test -c /dev/spidev1.0
check 'Expected LoRa SPI device' test -c /dev/spidev2.0
