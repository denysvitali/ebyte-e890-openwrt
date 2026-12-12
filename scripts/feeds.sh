#!/bin/bash
# Use the exact LuCI and packages revisions specified by the pinned OpenWrt tree.
set -euo pipefail
cd "${1:?pass the OpenWrt source directory}"
test ! -e feeds.conf
for feed in packages luci; do
    case "$feed" in
        packages) hash=ee61318a1120f9b74b2a54ba707ad1036094028249747466c591baa024d485bd ;;
        luci) hash=9365b8ce335bdc5b41ac12155bbb85a4161b8835a992c4cda44ad73b4660e2d5 ;;
    esac
    rev=$(awk -v feed="$feed" '$2==feed {print $3}' feeds.conf.default | cut -d'^' -f2)
    [[ $rev =~ ^[0-9a-f]{40}$ ]]
    curl --fail --location --retry 4 "https://codeload.github.com/openwrt/$feed/tar.gz/$rev" -o "$feed.tgz"
    echo "$hash  $feed.tgz" | sha256sum -c -
    directory="$PWD/pinned/$feed"
    mkdir -p "$directory"
    tar xzf "$feed.tgz" --strip-components=1 -C "$directory"
    echo "src-link $feed $directory" >> feeds.conf
done
./scripts/feeds update -a
./scripts/feeds install luci-light
