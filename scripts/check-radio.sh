#!/bin/sh
# Probe an idle RC1 radio from a wired session. Never display scan records.
set -eu
export LC_ALL=C
[ -d /sys/class/ieee80211/phy0 ] || { echo 'Missing phy0.'; exit 1; }
if [ -n "$(iw dev | awk '$1=="Interface" {print $2}')" ]; then
    echo 'Wireless interface already present. Skipping the temporary interface test.'
    exit 1
fi
printf 'Existing 2.4 GHz SSID to check: '
IFS= read -r target
[ -n "$target" ] || exit 1
iw phy phy0 interface add e890check type managed
trap 'iw dev e890check del' EXIT
trap 'exit 1' HUP INT TERM
ip link set e890check up
echo 'Managed interface created. Scanning...'
iw phy phy0 info | awk '
    /MHz \[[0-9]+\]/ && !/disabled/ { printf "%s ", $4 }
    END { print "(enabled channels)" }'
scan=$(iw dev e890check scan) || { echo 'Driver scan failed.'; exit 1; }
printf '%s\n' "$scan" | TARGET="$target" awk '
    /^[[:space:]]*SSID: / {
        sub(/^[[:space:]]*SSID: /, "")
        count++
        if ($0 == ENVIRON["TARGET"]) found=1
        else if (tolower($0) == tolower(ENVIRON["TARGET"])) similar=1
    }
    END {
        print "SSID entries detected:", count+0
        if (found) print "Requested SSID visible."
        else if (similar) print "A network differs only in capitalization. SSIDs are case sensitive."
        else print "No exact match. Verify the existing 2.4 GHz SSID, channel, range and hidden settings."
    }'
