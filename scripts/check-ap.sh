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

printf '%s\n' "$devices" | awk '
    $1 == "type" { role = $2 }
    $1 == "channel" && $5 == "width:" && (role == "AP" || role == "managed") {
        print (role == "AP" ? "AP" : "Station"), "width:", $6, "MHz"
    }'
sta=$(printf '%s\n' "$devices" | awk '
    $1 == "Interface" { name = $2 }
    $1 == "type" && $2 == "managed" { print name; exit }')
if [ -n "$sta" ]; then
    iw dev "$sta" link | awk '
        $1 == "signal:" { print "Uplink signal:", $2, "dBm" }
        /^Not connected/ { print "Uplink disconnected." }'
fi

# Survey counters accumulate over time. Compare two readings on the same channel.
survey() {
    iw dev "$ap" survey dump | awk '
        $1 == "frequency:" { current = /in use/; freq = $2; active = noise = "" }
        current && $1 == "noise:" { noise = $2 }
        current && $2 == "active" { active = $4 }
        current && $2 == "busy" && active != "" { print freq, active, $4, noise; exit }'
}
{
    survey
    sleep 5
    survey
} | awk '
    NR == 1 { freq = $1; active = $2; busy = $3 }
    END {
        if (NR != 2 || $1 != freq || $2 <= active || $3 < busy || $3-busy > $2-active)
            print "Channel utilization unavailable."
        else
            printf "Channel busy for %.1f%% of %d ms.\n", 100*($3-busy)/($2-active), $2-active
        print ($4 == "" ? "Noise floor unavailable." : "Noise floor: " $4 " dBm")
    }'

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
