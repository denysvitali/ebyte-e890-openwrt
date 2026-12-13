#!/bin/sh
# Read-only check for one bridged AP. Keep station IDs and leases on the gateway.
set -eu
export LC_ALL=C

fail() {
    echo "$1" >&2
    exit 1
}

devices=$(iw dev)
ap=$(printf '%s\n' "$devices" | awk '
    $1 == "Interface" { name = $2 }
    $1 == "type" && $2 == "AP" { print name; n++ }
    END { if (n != 1) exit 1 }
') || fail 'Expected one running AP interface.'
status=$(ubus call "hostapd.$ap" get_status)
[ "$(jsonfilter -s "$status" -e '@.status')" = ENABLED ] || fail 'AP disabled or pending.'
port=/sys/class/net/$ap
[ "$(cat "$port/carrier")" = 1 ] || fail 'AP has no carrier.'
[ "$(cat "$port/brport/state")" = 3 ] || fail 'AP bridge port is not forwarding.'
bridge=$(basename "$(readlink "$port/master")")
echo "AP enabled on channel $(jsonfilter -s "$status" -e '@.channel'). Bridge $bridge forwarding."

stations=$(iw dev "$ap" station dump)
leases=/tmp/dhcp.leases
[ -r "$leases" ] || fail 'Cannot read the default DHCP lease file.'
printf '%s\n' "$stations" | awk -v now="$(date +%s)" '
    FILENAME != "-" {
        if ($1 == 0 || $1 > now) leased[tolower($2)] = 1
        next
    }
    $1 == "Station" { station = tolower($2) }
    $1 == "authorized:" && $2 == "yes" {
        authorized++
        if (station in leased) matched++
    }
    END {
        print "Authorized stations:", authorized+0
        print "With a current DHCP lease:", matched+0
    }
' "$leases" -
