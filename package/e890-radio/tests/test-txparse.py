#!/usr/bin/env python3
"""Run synthetic PULL_RESP bodies through the MIPS parser without a radio or network."""
import base64
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
tree = Path(sys.argv[1]).resolve()
cc, = tree.glob("staging_dir/toolchain-*/bin/mipsel-openwrt-linux-musl-gcc")
staging, = tree.glob("staging_dir/target-*_musl/usr")
hal, = tree.glob("build_dir/target-*/sx1302_hal-*/libloragw/inc")
root, = tree.glob("build_dir/target-*/root-ramips")
qemu = shutil.which("qemu-mipsel-static") or "qemu-mipsel"
fixture = r"""
#include <stdio.h>
#include <string.h>
#include "txparse.h"
int main(void) {
    char buf[4096];
    struct lgw_pkt_tx_s pkt;
    memset(&pkt, 0xa5, sizeof pkt);
    size_t len = fread(buf, 1, sizeof buf, stdin);
    const char *error = parse_downlink(buf, len, &pkt);
    puts(error);
    if (strcmp(error, "NONE")) {
        for (size_t i = 0; i < sizeof pkt; ++i)
            if (((unsigned char *)&pkt)[i] != 0xa5) return 1;
        return 0;
    }
    if (pkt.tx_mode != TIMESTAMPED || pkt.rf_chain || pkt.modulation != MOD_LORA ||
        pkt.bandwidth != BW_125KHZ || pkt.coderate != CR_LORA_4_5 || !pkt.invert_pol ||
        pkt.no_header) return 1;
    printf("%u %u %d %u %d %u %u\n", pkt.count_us, pkt.freq_hz, pkt.rf_power,
           pkt.datarate, pkt.no_crc, pkt.preamble, pkt.size);
    for (unsigned i = 0; i < pkt.size; i++) printf("%02x", pkt.payload[i]);
    return 0;
}
"""
sample = dict(tmst=12345678, freq=868.1, rfch=0, powe=14, modu="LORA", datr="SF7BW125",
              codr="4/5", ipol=True, size=1, data="AQ==")


def body(**overrides):
    return json.dumps({"txpk": dict(sample, **overrides)}).encode()


with tempfile.TemporaryDirectory() as path:
    exe = Path(path) / "test"
    subprocess.run([
        cc, "-Os", "-Wall", "-Wextra", "-Werror", f"-I{src}", f"-I{hal}",
        f"-I{staging}/include", f"-L{staging}/lib",
        src / "txparse.c", "-x", "c", "-", "-o", exe, "-ljson-c", "-lubox"
    ], input=fixture, text=True, check=True, env=dict(os.environ, STAGING_DIR=str(tree / "staging_dir")))

    def check(raw, expected):
        result = subprocess.run([qemu, "-cpu", "24KEc", "-L", root, exe],
                                input=raw, capture_output=True, check=True, timeout=5)
        lines = result.stdout.decode().splitlines()
        assert lines[0] == expected, (raw, lines[0], expected)
        return lines[1:]

    for i, hz in enumerate([867100000, 867300000, 867500000, 867700000, 867900000,
                            868100000, 868300000, 868500000, 869525000]):
        size = [1, 2, 3, 253, 254, 255][i % 6]
        data = bytes(range(size))
        encoded = base64.b64encode(data).decode()
        sf = 7 + i % 6
        for value in (encoded, encoded.rstrip("=")):
            msg = body(freq=hz / 1e6, size=size, data=value, datr=f"SF{sf}BW125")
            assert check(msg, "NONE") == [f"12345678 {hz} 14 {sf} 1 8 {size}", data.hex()]

    for tmst, power, preamble in [(0, 0, 6), (2**32 - 1, 27, 16)]:
        msg = body(tmst=tmst, powe=power, prea=preamble, ncrc=False, nhdr=False,
                   imme=False, brd=0, ant=0).replace(b"/", b"\\/")
        assert check(msg + b"\n", "NONE") == [f"{tmst} 868100000 {power} 7 0 {preamble} 1", "01"]

    for key, values in {
        "tmst": [None, 1.5, -1, 2**32, "1", True],
        "modu": ["FSK", "LORA\0"], "datr": ["SF6BW125", "SF12BW250", "SF12BW125x", 7],
        "codr": ["4/6", None], "ipol": [False, 1], "ncrc": [1, None], "nhdr": [True],
        "prea": [5, 17, -1, 6.5], "imme": [True, 0], "size": [0, 256, 2, 1.1],
        "data": ["", "AQ=", "AQ===", "AR==", "A Q=", "!Q==", "AQAA", "AQ\0=", None],
        "extra": [True, {}],
    }.items():
        for value in values:
            check(body(**{key: value}), "INVALID")
    for value in [915.2, 868.100001, 868.1000001, "868.1", None, float("nan")]:
        check(body(freq=value), "TX_FREQ")
    for value in [1, "0", -1, False]:
        check(body(rfch=value), "TX_FREQ")
    for value in [-1, 28, 10.5, 10.0, True, None]:
        check(body(powe=value), "TX_POWER")
    check(body(tmms=123), "GPS_UNLOCKED")
    for raw in (b"", b"null", b"{}", b"[]", body()[:-1], body() + b"{}", body() + b"\0",
                body() + b" " * 2048, body().replace(b'"tmst":', b'"tmst":1,"tmst":'),
                body().replace(b'"txpk":', b'"txpk":{},"txpk":'),
                body().replace(b'"tmst": 12345678,', b"")):
        check(raw, "INVALID")
    print("MIPS scheduled EU868 downlink parsing and malformed-message checks passed")
