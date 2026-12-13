#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=c99 -Wall -Wextra -Werror -Isrc tests/monitor.c src/monitor.c -o "$tmp/monitor"
"$tmp/monitor" > "$tmp/stats"
python3 - "$tmp/stats" <<'PY'
import json
import sys

with open(sys.argv[1]) as stats:
    empty, current, expired, wrapped, dr6 = map(json.loads, stats)
assert len(dr6["channels"]) == 9
multi, service = dr6["channels"][1], dr6["channels"][8]
assert multi["hz"] == service["hz"] == 868300000
assert multi["bandwidth"] == 125 and multi["valid"] == 0
assert service["bandwidth"] == 250 and service["sf"] == 7 and service["valid"] == 1
assert dr6["valid"] == wrapped["valid"] + 1
assert empty["last_age"] is None and empty["last_rssi"] is None
assert empty["diagnostics"] is None
assert current["diagnostics"] == dict(modem=True, samples=2, a_min=98, a_max=103,
                                      b_min=97, b_max=101, sync_errors=2,
                                      payload_errors=1, good=0, fetched=5)
assert current["minutes"] == [0] * 14 + [4]
assert expired["minutes"] == [0] * 15
assert wrapped["minutes"] == [0] * 13 + [1, 0]
assert current["received"] == 4 and current["valid"] == 2
assert current["invalid"] == current["no_crc"] == 1
assert current["sf"] == [1, 0, 2, 0, 0, 0, 0, 1]
assert current["uptime"] == 22 and current["last_age"] == 7
assert current["last_rssi"] == -96.5 and current["last_snr"] == 6
assert current["channels"][0]["invalid"] == 1
assert current["channels"][1]["last_rssi"] is None
assert current["channels"][1]["last_snr"] is None
assert sum(ch["received"] for ch in current["channels"]) == current["received"]
print("Regional plans, stats JSON and synthetic receive counters passed")
PY
cc -std=c99 -Wall -Wextra -Werror -Isrc -DHISTORY_PATH="\"$tmp/history.json\"" \
    tests/history.c src/history.c src/monitor.c -o "$tmp/history"
"$tmp/history" > "$tmp/results"
python3 - "$tmp/results" <<'PY'
import json
import sys

with open(sys.argv[1]) as f:
    status, rows = map(json.loads, f)
assert "hex" not in json.dumps(status) and not status["recording"]
assert [r["id"] for r in rows] == list(range(130, 2, -1))
for row in rows:
    assert row["time"] == 1700000000 + row["id"]
    assert row["hex"] == ("" if row["id"] == 3 else bytes(range(255)).hex().upper())
    assert row["crc"] == row["id"] % 3 - 1
    assert row["rssi"] == -92.5 and row["snr"] is None and row["sf"] == 7
    assert row["hz"] == 868300000 and row["bandwidth"] == 250
print("Private history, wraparound, CRC, timestamps, frame sizes and clearing passed")
PY
