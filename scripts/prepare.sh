#!/bin/bash
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
cd "${1:?pass a clean OpenWrt 25.12.6 source directory}"
ramips=target/linux/ramips
network=$ramips/mt76x8/base-files/etc/board.d/02_network
grep -qx 'r33311-981c978eff' version
if grep -q 'Device/ebyte_e890' "$ramips/image/mt76x8.mk"; then
    echo "Expected an unmodified source tree" >&2
    exit 1
fi
patch --batch --fuzz=0 -p1 < "$repo/board/wifi-ht20.patch"
cp "$repo/board/mt7628an_ebyte_e890.dts" "$ramips/dts/"
cat "$repo/board/profile.mk" >> "$ramips/image/mt76x8.mk"
# Use the single Ethernet LAN group for isolated bench testing.
sed -i '/^\s*creality,wb-01|/a\	ebyte,e890|\\' "$network"
grep -Fq 'ebyte,e890|\' "$network"
sed -i "/^config dropbear main/a\\	option DirectInterface 'lan'" package/network/services/dropbear/files/dropbear.config
"$repo/scripts/feeds.sh" .
cp -R "$repo/package/e890-radio" package/
cp -R "$repo/package/luci-app-e890" package/
sed -i -e '/list listen_/s/0\.0\.0\.0:/127.0.0.1:/' \
    -e '/list listen_/s/\[::\]:/192.168.1.1:/' \
    -e '/option redirect_https/s/0$/1/' package/network/services/uhttpd/files/uhttpd.config
"$repo/theme/install.sh" "$PWD/files"
cp "$repo/board/config" .config
make defconfig
while read -r line; do grep -Fxq "$line" .config || { echo "Missing $line"; exit 1; }; done < "$repo/board/config"
