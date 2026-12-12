#!/usr/bin/env python3
"""Exercise the cross-compiled forwarder against a synthetic loopback server."""
import base64
import json
import os
from pathlib import Path
import shutil
import socket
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
fixture = """
#include <unistd.h>
#include "uplink.h"
int main(int argc, char **argv) {
    (void)argv;
    uplink_init();
    struct lgw_pkt_rx_s p = {
        .modulation = MOD_LORA, .bandwidth = BW_125KHZ, .datarate = DR_LORA_SF7,
        .coderate = CR_LORA_4_5, .freq_hz = 868100000, .count_us = 1234,
        .rssic = -96, .rssis = -99, .snr = 2.5, .size = 255
    };
    for (unsigned i = 0; i < p.size; ++i) p.payload[i] = i;
    p.status = STAT_CRC_OK; uplink_receive(&p);
    p.status = STAT_CRC_BAD; uplink_receive(&p);
    p.status = STAT_NO_CRC; uplink_receive(&p);
    if (argc > 1) return 0;
    for (int i = 0; i < 500; ++i) {
        usleep(30000);
        uplink_poll();
    }
    return 0;
}
"""

with tempfile.TemporaryDirectory() as path, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
    work = Path(path)
    config = work / "e890_forward"
    status = work / "counters.json"
    udp.bind(("127.0.0.1", 0))
    port = udp.getsockname()[1]
    eui = bytes(range(8))
    subprocess.run([
        cc, "-Os", "-Wall", "-Wextra", "-Werror", f"-I{src}", f"-I{hal}",
        f"-I{staging}/include", f"-L{staging}/lib",
        f'-DUPLINK_CONFIG="{config}"', f'-DUPLINK_STATUS="{status}"',
        src / "uplink.c", "-x", "c", "-", "-o", work / "test", "-pthread", "-luci", "-lubox", "-lm"
    ], input=fixture, text=True, check=True, env=dict(os.environ, STAGING_DIR=str(tree / "staging_dir")))
    command = [qemu, "-cpu", "24KEc", "-L", root, work / "test"]

    def configure(enabled, mask):
        config.write_text(f"""config forward 'main'
    option enabled '{enabled}'
    option host '127.0.0.1'
    option port '{port}'
    option eui '{eui.hex()}'
    option interval '10'
    option crc '{mask}'
""")

    def receive():
        raw, peer = udp.recvfrom(1024)
        assert raw[0] == 2 and raw[3] == 0 and raw[4:12] == eui
        return json.loads(raw[12:]), peer, raw[:3] + bytes([1])

    udp.settimeout(1)
    for enabled, mask in ((0, 1), (1, 0), (1, 8)):
        configure(enabled, mask)
        subprocess.run(command + ["once"], check=True, timeout=5)
        assert not status.exists()
    configure(1, 7)
    subprocess.run(command + ["once"], check=True, timeout=5)
    assert "stat" in receive()[0]
    assert [receive()[0]["rxpk"][0]["stat"] for _ in range(3)] == [1, -1, 0]
    configure(1, 1)
    proc = subprocess.Popen(command)
    try:
        first, peer, ack = receive()
        assert "stat" in first
        udp.sendto(ack, peer)
        udp.sendto(ack, peer)  # duplicated acknowledgment
        message, peer, ack = receive()
        rx = message["rxpk"][0]
        assert rx["datr"] == "SF7BW125" and rx["freq"] == 868.1 and rx["stat"] == 1
        assert base64.b64decode(rx["data"], validate=True) == bytes(range(255))
        for invalid in [ack + b"x", ack[:3] + bytes([3]), bytes([1]) + ack[1:]]:
            udp.sendto(invalid, peer)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as other:
            other.sendto(ack, peer)  # matching token, wrong peer
        udp.settimeout(13)
        stat = receive()[0]["stat"]
        assert [stat[k] for k in ("rxnb", "rxok", "rxfw", "ackr", "txnb", "dwnb")] == [3, 1, 1, 50, 0, 0]
        counters = json.loads(status.read_text())
        assert set(counters) == {"active", "sent", "acked", "failed"}
        assert counters["active"] and counters["acked"] == counters["failed"] == 1
    finally:
        proc.terminate()
        proc.wait(timeout=5)
    print("Semtech UDP loopback, CRC filtering, stats, ACK validation and timeout passed")
