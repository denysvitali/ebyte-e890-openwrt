#!/bin/sh
# Run on the gateway via "ssh ... sh -s". Treat all output as private.
set -eu
export LC_ALL=C

printf '%s\n' '[kernel]'
uname -srm
if [ -r /etc/openwrt_release ]; then
    # Parse as data. Never source the release file.
    awk '/^DISTRIB_(ID|RELEASE|REVISION|TARGET|ARCH)=/' /etc/openwrt_release
fi

printf '\n%s\n' '[board]'
for field in /tmp/sysinfo/board_name /tmp/sysinfo/model /proc/device-tree/model /proc/device-tree/compatible; do
    if [ -r "$field" ]; then
        printf '%s\n' "$field"
        tr '\000' '\n' < "$field"
        printf '\n'
    fi
done
if [ -r /proc/cpuinfo ]; then
    awk -F: '/^(system type|machine|cpu model|Hardware|Model)[ \t]*:/ && !seen[$1]++' /proc/cpuinfo
fi
if [ -r /proc/meminfo ]; then
    awk '/^MemTotal:/' /proc/meminfo
fi

printf '\n%s\n' '[flash]'
if [ -r /proc/mtd ]; then
    cat /proc/mtd
fi
for offset in /sys/class/mtd/mtd*/offset; do
    if [ -r "$offset" ]; then
        printf '%s ' "$offset"
        cat "$offset"
    fi
done

printf '\n%s\n' '[installed packages and versions]'
if [ -r /usr/lib/opkg/status ]; then
    awk '/^Package:/ {p=$2} /^Version:/ {v=$2} /^Status:/ {installed=($NF=="installed")}
        /^$/ {if (installed && p) print p, v; p=v=""; installed=0}
        END {if (installed && p) print p, v}' /usr/lib/opkg/status
elif [ -r /lib/apk/db/installed ]; then
    awk '/^P:/ {p=substr($0,3)} /^V:/ {print p, substr($0,3)}' /lib/apk/db/installed
fi

printf '\n%s\n' '[startup entries]'
for entry in /etc/rc.d/S*; do
    if [ -e "$entry" ]; then
        printf '%s\n' "${entry##*/}"
    fi
done
