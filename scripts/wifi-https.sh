#!/bin/sh
# Opt in after wifi-client.sh. Keep SSH and wired access unchanged.
set -eu
fail() { echo "$1" >&2; exit 1; }
[ "$(cat /tmp/sysinfo/board_name)" = ebyte,e890 ] || fail 'Expected the E890 board.'
[ -z "$(uci changes)" ] || fail 'Save or revert pending changes first.'
[ -f /www/cgi-bin/luci ] && [ -s /etc/uhttpd.crt ] || fail 'Configure LuCI with HTTPS first.'
[ "$(uci get firewall.e890_wifi.input)" = REJECT ] &&
[ "$(uci get firewall.e890_wifi.name)" = e890wifi ] &&
[ "$(uci get firewall.e890_wifi.network)" = wwan ] &&
[ "$(uci get firewall.e890_ssh.src)" = e890wifi ] &&
[ "$(uci get firewall.e890_ssh.target)" = ACCEPT ] || fail 'Expected the Wi-Fi client firewall.'
src=$(uci get firewall.e890_ssh.src_ip)
[ -n "$src" ] || fail 'Missing SSH source restriction.'
addr=$(ifstatus wwan | jsonfilter -e '@["ipv4-address"][0].address')
[ -n "$addr" ] || fail 'Missing Wi-Fi DHCP address.'
if uci -q get firewall.e890_https >/dev/null; then
    fail 'HTTPS rule already exists. Review it in LuCI before changing it.'
fi
hook=/etc/hotplug.d/iface/95-e890-https
[ ! -e "$hook" ] || fail 'An HTTPS hook already exists.'
trap 'uci revert firewall; uci revert uhttpd' EXIT
uci set firewall.e890_https=rule
uci set firewall.e890_https.name=Allow-E890-HTTPS
uci set firewall.e890_https.src=e890wifi
uci set firewall.e890_https.family=ipv4
uci set firewall.e890_https.proto=tcp
uci set firewall.e890_https.src_ip="$src"
uci set firewall.e890_https.dest_port=443
uci set firewall.e890_https.target=ACCEPT
uci add_list uhttpd.main.listen_https="$addr:443"
fw4 check
uci commit firewall
uci commit uhttpd
trap - EXIT
# DHCP can finish after uhttpd opens its other sockets.
cat > "$hook" <<'HOOK'
if [ "$ACTION" = ifup ] && [ "$INTERFACE" = wwan ] &&
   [ "$(uci -q get firewall.e890_https.target)" = ACCEPT ] &&
   /etc/init.d/uhttpd enabled; then
    /etc/init.d/uhttpd restart
fi
HOOK
/etc/init.d/firewall reload
/etc/init.d/uhttpd restart
printf 'Open https://%s/ from the trusted SSH source.\n' "$addr"
