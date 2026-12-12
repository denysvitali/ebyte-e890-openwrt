#!/bin/bash
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
work=${1:?pass an empty build directory}
mkdir -p "$work"
cd "$work"
test ! -e openwrt-25.12.6
curl --fail --location --retry 4 https://codeload.github.com/openwrt/openwrt/tar.gz/refs/tags/v25.12.6 -o source.tar.gz
echo 'f5ff8258572a82df960470608ceb025655a42bc94b8e7e2a77a4373db46263d9  source.tar.gz' | sha256sum -c -
tar xzf source.tar.gz
cd openwrt-25.12.6
"$repo/scripts/prepare.sh" .
make -j8 download || make -j1 V=s download
make -j"${JOBS:-4}" || make -j1 V=s
python3 "$repo/scripts/verify.py" "$PWD" "$PWD/../release"
