#!/usr/bin/env python3
"""Exercise MIPS UDP downlink through the real parser and a synthetic HAL, on loopback only."""
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time

src = Path(__file__).resolve().parents[1] / "src"
tree = Path(sys.argv[1]).resolve()
cc, = tree.glob("staging_dir/toolchain-*/bin/mipsel-openwrt-linux-musl-gcc")
staging, = tree.glob("staging_dir/target-*_musl/usr")
hal, = tree.glob("build_dir/target-*/sx1302_hal-*/libloragw/inc")
root, = tree.glob("build_dir/target-*/root-ramips")
qemu = shutil.which("qemu-mipsel-static") or "qemu-mipsel"

# No HAL implementation or device drivers are linked into the test.
fixture = r"""
#include <assert.h>
#include <poll.h>
#include <string.h>
#include <unistd.h>
#include "uplink.h"
#include "downlink.h"

static unsigned configured, sends, emitted;
static bool allowed, missed, busy;
static unsigned polls;

int lgw_txgain_setconf(uint8_t chain, struct lgw_tx_gain_lut_s *g) {
    assert(chain == 0 && g->size == 1);
    assert(g->lut[0].rf_power == 8 && g->lut[0].pa_gain == 0 && g->lut[0].pwr_idx == 1);
    ++configured;
    return 0;
}

int lgw_get_instcnt(uint32_t *t) {
    *t = missed && polls > 1 ? 0x10000u + 100000u : 0xffff0000u;
    return 0;
}

int lgw_status(uint8_t chain, uint8_t select, uint8_t *code) {
    assert(chain == 0 && select == TX_STATUS);
    *code = busy ? TX_EMITTING : TX_FREE;
    if (sends > emitted) {
        if (++polls == 1 || missed) {
            *code = TX_SCHEDULED;
        } else {
            *code = TX_EMITTING;
            ++emitted;
        }
    }
    return 0;
}

uint32_t lgw_time_on_air(const struct lgw_pkt_tx_s *p) {
    assert(p->modulation == MOD_LORA && p->bandwidth == BW_125KHZ);
    return 100; /* Synthetic milliseconds. */
}

int lgw_send(struct lgw_pkt_tx_s *p) {
    assert(allowed && configured == 1 && !sends);
    assert(p->count_us == 0x10000 && p->tx_mode == TIMESTAMPED);
    assert(p->rf_chain == 0 && p->rf_power == 8 && p->freq_hz == 868100000);
    assert(p->size == 1 && p->payload[0] == 1);
    ++sends;
    return 0;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    bool valid = strcmp(argv[1], "blocked") != 0;
    missed = !strcmp(argv[1], "missed");
    busy = !strcmp(argv[1], "busy");
    allowed = !strcmp(argv[1], "first") || missed;
    assert(uplink_prepare());
    assert(downlink_profile() == valid);
    assert(downlink_configure() == valid);
    assert(downlink_ready() == valid && configured == valid);
    uplink_init();
    struct pollfd stop = { .fd = STDIN_FILENO, .events = POLLIN };
    while (poll(&stop, 1, 10) == 0) {
        if (!downlink_poll()) {
            assert(missed && sends == 1 && polls == 2 && downlink_sent() == 0);
            return 0;
        }
        uplink_poll();
    }
    assert(!missed && sends == allowed && emitted == allowed && downlink_sent() == allowed);
    return 0;
}
"""

profile = """config transmitter 'main'
    option enabled '1'
    option region 'EU868'
    option antenna_gain '2'
    option max_eirp '12'
    option duty_permille '10'
    list frequency '868100000'
    list gain '8:0:1'
"""
sample = dict(tmst=0x10000, freq=868.1, rfch=0, powe=10, modu="LORA", datr="SF7BW125",
              codr="4/5", ipol=True, size=1, data="AQ==")

with tempfile.TemporaryDirectory() as path, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as up, \
        socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as down:
    work = Path(path)
    config = work / "e890_forward"
    tx = work / "e890_tx"
    hold = work / "holdoff"
    status = work / "status"
    for server in (up, down):
        server.bind(("127.0.0.1", 0))
        server.settimeout(3)
    eui = bytes(range(8))
    config.write_text(f"""config forwarder 'main'
    option enabled '1'
    option host '127.0.0.1'
    option port '{up.getsockname()[1]}'
    option downlink '1'
    option down_port '{down.getsockname()[1]}'
    option eui '{eui.hex()}'
""")
    subprocess.run([
        cc, "-Os", "-Wall", "-Wextra", "-Werror", f"-I{src}", f"-I{hal}",
        f"-I{staging}/include", f"-L{staging}/lib",
        f'-DUPLINK_CONFIG="{config}"', f'-DUPLINK_STATUS="{status}"',
        f'-DTX_CONFIG="{tx}"', f'-DTX_HOLDOFF="{hold}"',
        src / "uplink.c", src / "txparse.c", src / "downlink.c", "-x", "c", "-",
        "-o", work / "test", "-pthread", "-luci", "-lubox", "-ljson-c", "-lm"
    ], input=fixture, text=True, check=True, env=dict(os.environ, STAGING_DIR=str(tree / "staging_dir")))

    def run(mode):
        proc = subprocess.Popen([qemu, "-cpu", "24KEc", "-L", root, work / "test", mode],
                                stdin=subprocess.PIPE)
        try:
            stat, sender = up.recvfrom(1024)
            assert stat[3:].startswith(bytes([0]) + eui) and "stat" in json.loads(stat[12:])
            up.sendto(stat[:3] + bytes([1]), sender)
            if mode == "blocked":
                return
            raw, peer = down.recvfrom(1024)
            assert raw[0] == 2 and raw[3:] == bytes([2]) + eui
            down.sendto(raw[:3] + bytes([4]), peer)

            sent = 0

            def check(error, **overrides):
                nonlocal sent
                sent += 1
                token = bytes([2, 3, sent])
                body = json.dumps({"txpk": dict(sample, **overrides)}).encode()
                down.sendto(token + bytes([3]) + body, peer)
                reply, source = down.recvfrom(1024)
                assert source == peer and reply[:12] == token + bytes([5]) + eui
                result = json.loads(reply[12:])["txpk_ack"]["error"]
                assert result == error, (result, error)

            def check_counts():
                deadline = time.monotonic() + 4
                while time.monotonic() < deadline:
                    counters = json.loads(status.read_text())
                    if counters["requests"] == sent and counters["down_sent"] == int(mode == "first"):
                        assert counters["accepted"] == counters["down_sent"]
                        assert counters["rejected"] == sent - counters["accepted"]
                        return
                    time.sleep(.05)
                raise AssertionError("Forwarder snapshot did not update")

            if mode == "missed":
                check("NONE")
                assert proc.wait(timeout=3) == 0  # Missed trigger stops polling.
                return
            if mode == "corrupt":
                check("TX_FAIL")
                return
            if mode == "first":
                check("TX_FREQ", freq=868.3)
                check("TX_POWER", powe=11)  # No exact gain.
                check("TX_POWER", powe=13)  # Exceeds configured EIRP.
                check("TOO_LATE", tmst=0xffff0001)
                check("TOO_LATE", tmst=0xfffeffff)
                check("TOO_EARLY", tmst=11000000)
                check("NONE")  # +131072 us across a 32-bit wrap.
                check_counts()  # Observe TX_EMITTING before checking the holdoff.
            check("COLLISION_PACKET")
            check_counts()
        finally:
            proc.stdin.close()
            assert proc.wait(timeout=5) == 0

    run("blocked")  # No transmitter profile installed.
    for invalid in (profile.replace("EU868", "unknown"), profile.replace("8:0:1", "8:0:bad"),
                    profile.replace("8:0:1", "8:0:23"), profile.replace("8:0:1", "11:0:1"),
                    profile.replace("868100000", "868100001"), profile.replace("'12'", "'15'"),
                    profile.replace("'10'", "'11'"), profile + "    list gain '7:0:2'\n",
                    profile.replace("enabled '1'", "enabled '0'")):
        tx.write_text(invalid)
        run("blocked")
    tx.write_text(profile)
    run("busy")
    assert not hold.exists()
    run("first")
    assert hold.is_file()
    run("restart")  # Previous airtime restriction survives process restart.
    hold.write_text("bad timestamp\n")
    run("corrupt")
    hold.unlink()
    run("missed")
    print("MIPS downlink profile, wrap, denial, emission and restart holdoff checks passed")
