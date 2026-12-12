#!/bin/sh
# Run interactively on RC1 with a terminal over the wired connection.
set +x
set -eu
umask 077
export LC_ALL=C

fail() { printf '%s\n' "$1" >&2; exit 1; }
ask() { printf '%s' "$1"; IFS= read -r answer; }
get() { uci -q get "$1" || true; }
[ -t 0 ] || fail 'Use ssh -t so the password prompt can hide input.'
[ "$(cat /tmp/sysinfo/board_name)" = ebyte,e890 ] || fail 'Expected the E890 OpenWrt profile.'
[ -d /sys/class/ieee80211/phy0 ] || {
    modprobe mt7603e || true
    sleep 2
}
[ -d /sys/class/ieee80211/phy0 ] || fail 'No Wi-Fi PHY. Check dmesg for mt7603e, firmware and EEPROM errors.'
[ -z "$(uci -q changes)" ] || fail 'Save or revert pending UCI changes first.'
[ -n "$(get wireless.radio0)" ] || wifi config
[ "$(get wireless.radio0.band)" = 2g ] || fail 'Expected a 2.4 GHz radio0.'
[ "$(get dropbear.main.DirectInterface)" = lan ] || fail 'Expected RC1 LAN SSH configuration.'
[ "$(get wireless.default_radio0.disabled)" = 1 ] || fail 'Expected the disabled default AP. Leaving custom settings alone.'
for section in network.wwan wireless.e890_sta firewall.e890_wifi firewall.e890_ssh firewall.e890_dhcp dropbear.e890_wifi; do
    [ -z "$(get "$section")" ] || fail "Existing $section. No changes made."
done
password_set() { awk -F: '$1=="root" && $2 ~ /^\$/ {ok=1} END {exit !ok}' /etc/shadow; }
if ! password_set; then
    echo 'Set a strong, unique root password for SSH before enabling Wi-Fi.'
    passwd && password_set || fail 'Set a root password before continuing.'
fi
ask 'Two-letter country code for this location: '
country=$(printf '%s' "$answer" | tr a-z A-Z)
case "$country" in [A-Z][A-Z]) ;; *) fail 'Expected a two-letter country code.' ;; esac
echo 'This gateway will join an existing 2.4 GHz network as a client.'
ask 'Exact SSID of your existing 2.4 GHz network: '
ssid=$answer
[ "${#ssid}" -ge 1 ] && [ "${#ssid}" -le 32 ] || fail 'SSID must be 1 to 32 bytes.'
ask 'Security [2 = WPA2, 3 = WPA3, default 2]: '
case "$answer" in 2|'') encryption=psk2 ;; 3) encryption=sae ;; *) fail 'Choose 2 or 3.' ;; esac
ask 'Trusted SSH source IPv4 address or CIDR (prefer a single address): '
source_ip=$answer
printf '%s\n' "$source_ip" | awk -F/ '
    NR!=1 || NF>2 || (NF==2 && ($2 !~ /^[0-9]+$/ || $2<8 || $2>32)) {exit 1}
    split($1,ip,"[.]")!=4 {exit 1}
    {for (i=1;i<=4;i++) if (ip[i] !~ /^[0-9]+$/ || ip[i]>255) exit 1}
' || fail 'Invalid SSH source.'
printf 'Wi-Fi passphrase (hidden): '
IFS= read -rs key
printf '\n'
[ "${#key}" -ge 8 ] && [ "${#key}" -le 63 ] || fail 'Expected an 8 to 63 byte passphrase.'

backup=$(mktemp -d /tmp/e890-wifi.XXXXXX)
configs='wireless network firewall dropbear'
for c in $configs; do cp -p "/etc/config/$c" "$backup/$c"; done
restore() {
    trap - EXIT HUP INT TERM
    set +e
    echo 'Restoring previous network settings.'
    for c in $configs; do
        uci -q revert "$c"
        cp -p "$backup/$c" "/etc/config/$c"
    done
    wifi reload
    /etc/init.d/firewall reload
    /etc/init.d/dropbear reload
    exit 1
}
trap restore EXIT HUP INT TERM
uci set network.wwan=interface
uci set network.wwan.proto=dhcp
uci set wireless.radio0.country="$country"
uci set wireless.radio0.channel=auto
uci set wireless.radio0.disabled=0
uci set wireless.e890_sta=wifi-iface
uci set wireless.e890_sta.device=radio0
uci set wireless.e890_sta.mode=sta
uci set wireless.e890_sta.disabled=0
uci set wireless.e890_sta.network=wwan
uci set wireless.e890_sta.encryption="$encryption"
# Quote UCI batch values so the passphrase is absent from process arguments.
quote() { printf '%s' "$1" | sed "s/'/'\\\\''/g"; }
uci -q batch <<END
set wireless.e890_sta.ssid='$(quote "$ssid")'
set wireless.e890_sta.key='$(quote "$key")'
END
[ "$(get wireless.e890_sta.key)" = "$key" ] && [ "$(get wireless.e890_sta.ssid)" = "$ssid" ] || fail 'Credential encoding failed.'
unset key
uci set firewall.e890_wifi=zone
uci set firewall.e890_wifi.name=e890wifi
uci add_list firewall.e890_wifi.network=wwan
uci set firewall.e890_wifi.input=REJECT
uci set firewall.e890_wifi.output=ACCEPT
uci set firewall.e890_wifi.forward=REJECT
for rule in e890_ssh e890_dhcp; do
    uci set "firewall.$rule=rule"
    uci set "firewall.$rule.src=e890wifi"
    uci set "firewall.$rule.family=ipv4"
    uci set "firewall.$rule.target=ACCEPT"
done
uci set firewall.e890_ssh.proto=tcp
uci set firewall.e890_ssh.src_ip="$source_ip"
uci set firewall.e890_ssh.dest_port=22
uci set firewall.e890_dhcp.proto=udp
uci set firewall.e890_dhcp.src_port=67
uci set firewall.e890_dhcp.dest_port=68
uci set dropbear.e890_wifi=dropbear
uci set dropbear.e890_wifi.DirectInterface=wwan
uci set dropbear.e890_wifi.Port=22
uci set dropbear.e890_wifi.PasswordAuth="$(get dropbear.main.PasswordAuth)"
uci set dropbear.e890_wifi.RootPasswordAuth="$(get dropbear.main.RootPasswordAuth)"
for c in $configs; do uci commit "$c"; done
chmod 600 /etc/config/wireless
wifi reload
echo 'Waiting up to 60 seconds for the station, association and DHCP...'
state=''
address=''
for i in $(seq 1 60); do
    sleep 1
    iface=$(iw dev | awk '$1=="Interface" {name=$2} $1=="type" && $2=="managed" {print name; exit}')
    if [ -z "$iface" ]; then
        next='No station interface yet.'
    elif iw dev "$iface" link 2>/dev/null | grep -q '^Connected to '; then
        next='Station linked. Waiting for DHCP.'
    else
        next='Station created. Waiting for Wi-Fi association.'
    fi
    if [ "$next" != "$state" ]; then
        state=$next
        echo "$state"
    fi
    address=$(ifstatus wwan 2>/dev/null | jsonfilter -e '@["ipv4-address"][0].address' 2>/dev/null || true)
    [ -z "$address" ] || break
done
if [ -z "$address" ]; then
    wifi status radio0 | grep -E '"(up|pending|disabled|retry_setup_failed|mode)"[[:space:]]*:' || true
    if ! ubus list wpa_supplicant | grep -qx wpa_supplicant; then
        echo 'No wpa_supplicant service on ubus.'
    fi
    fail "No DHCP lease. Last state: $state"
fi
case "$address" in 192.168.1.*) fail 'Wireless overlaps the default wired LAN. Use a different subnet.' ;; esac
fw4 check
/etc/init.d/firewall reload
/etc/init.d/dropbear reload
trap - EXIT HUP INT TERM
for c in $configs; do rm "$backup/$c"; done
rmdir "$backup"
printf 'Wi-Fi DHCP address: %s\nSSH permitted from: %s\nKeep the cable connected until SSH works.\n' "$address" "$source_ip"
