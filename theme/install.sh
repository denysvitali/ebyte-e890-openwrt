#!/bin/sh
# Stage into the OpenWrt files overlay or install alongside LuCI on the gateway.
set -eu
cd "$(dirname "$0")"
root=${1:?pass a root directory}
assets=$root/www/luci-static/ridge
templates=$root/usr/share/ucode/luci/template/themes
mkdir -p "$assets" "$templates" "$root/etc/uci-defaults"
cp cascade.css ridge.svg "$assets/"
for file in mobile.css logo.svg logo_48.png; do
    ln -sf "../bootstrap/$file" "$assets/$file"
done
ln -sfn bootstrap "$templates/ridge"
cp 95-ridge "$root/etc/uci-defaults/"
