#!/usr/bin/env python3
"""Exercise the cross-compiled forwarder against a synthetic loopback server."""
import base64
import json
import os
from pathlib import Path
import select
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
fixture = r"""
#include <assert.h>
#include <string.h>
#include <unistd.h>
#include "uplink.h"
#include "downlink.h"
static bool ready;
static unsigned emitted;
bool downlink_ready(void) { return ready; }
unsigned downlink_sent(void) { return emitted; }
const char *downlink_handle(const char *json, size_t length) {
    assert(ready && length == strlen(json) && length <= 1024);
    if (!strcmp(json, "{\"txpk\":{}}")) return "NONE";
    if (!strcmp(json, "{\"txpk\":{\"test\":1}}")) {
        ++emitted;
        return "NONE";
    }
    if (!strcmp(json, "{\"txpk\":{\"powe\":99}}")) return "TX_POWER";
    return "TOO_LATE";
}
int main(int argc, char **argv) {
    assert(argc == 3);
    bool requested = uplink_prepare();
    assert(requested == !strcmp(argv[2], "requested"));
    ready = strcmp(argv[1], "blocked") != 0;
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
    if (strcmp(argv[1], "run")) return 0;
    for (int i = 0; i < 500; ++i) {
        usleep(30000);
        uplink_poll();
    }
    return 0;
}
"""

with tempfile.TemporaryDirectory() as path, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp, \
        socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as down:
    work = Path(path)
    config = work / "e890_forward"
    status = work / "counters.json"
    udp.bind(("127.0.0.1", 0))
    down.bind(("127.0.0.1", 0))
    port = udp.getsockname()[1]
    down_port = down.getsockname()[1]
    eui = bytes(range(8))
    subprocess.run([
        cc, "-Os", "-Wall", "-Wextra", "-Werror", f"-I{src}", f"-I{hal}",
        f"-I{staging}/include", f"-L{staging}/lib",
        f'-DUPLINK_CONFIG="{config}"', f'-DUPLINK_STATUS="{status}"',
        src / "uplink.c", "-x", "c", "-", "-o", work / "test", "-pthread", "-luci", "-lubox", "-lm"
    ], input=fixture, text=True, check=True, env=dict(os.environ, STAGING_DIR=str(tree / "staging_dir")))
    command = [qemu, "-cpu", "24KEc", "-L", root, work / "test"]

    def configure(enabled, mask, downlink=0, dest=down_port):
        config.write_text(f"""config forward 'main'
    option enabled '{enabled}'
    option host '127.0.0.1'
    option port '{port}'
    option eui '{eui.hex()}'
    option interval '10'
    option crc '{mask}'
    option downlink '{downlink}'
    option down_port '{dest}'
""")

    def receive():
        raw, peer = udp.recvfrom(1024)
        assert raw[0] == 2 and raw[3] == 0 and raw[4:12] == eui
        return json.loads(raw[12:]), peer, raw[:3] + bytes([1])

    udp.settimeout(1)
    down.settimeout(1)
    for enabled, mask in ((0, 1), (1, 0), (1, 8)):
        configure(enabled, mask, 1)
        subprocess.run(command + ["once", "disabled"], check=True, timeout=5)
        assert not status.exists()
    for enabled, dest, mode, expected in ((0, down_port, "once", "disabled"),
                                          (1, 0, "once", "disabled"),
                                          (1, down_port, "blocked", "requested")):
        configure(1, 7, enabled, dest)
        subprocess.run(command + [mode, expected], check=True, timeout=5)
        assert "stat" in receive()[0]
        assert [receive()[0]["rxpk"][0]["stat"] for _ in range(3)] == [1, -1, 0]
        assert not json.loads(status.read_text())["down_active"]
        assert not select.select([down], [], [], 0)[0]

    configure(1, 1, 1)
    proc = subprocess.Popen(command + ["run", "requested"])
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

        pull, client = down.recvfrom(1024)
        assert client != peer and pull[0] == 2 and pull[3:] == bytes([2]) + eui
        reply = pull[:3] + bytes([4])
        down.sendto(reply[:2] + bytes([reply[2] ^ 1, 4]), client)
        down.sendto(reply + b"x", client)
        down.sendto(reply, client)
        down.sendto(reply, client)
        udp.sendto(bytes([2, 1, 2, 3]) + b'{"txpk":{}}', client)  # wrong peer
        down.sendto(bytes([1, 1, 2, 3]) + b'{"txpk":{}}', client)  # wrong version
        for token, (body, result) in enumerate([
            (b'{"txpk":{}}', "NONE"),
            (b'{"txpk":{"test":1}}', "NONE"),
            (b'{"txpk":{}}\0{}', "INVALID"),
            (b'{' + b' ' * 1022 + b'}' + b' ', "INVALID"),
            (b'{"txpk":{"late":1}}', "TOO_LATE"),
            (b'{"txpk":{"powe":99}}', "TX_POWER"),
        ]):
            prefix = bytes([2, 7, token])
            down.sendto(prefix + bytes([3]) + body, client)
            raw, addr = down.recvfrom(1024)
            assert addr == client and raw[:12] == prefix + bytes([5]) + eui
            assert json.loads(raw[12:]) == {"txpk_ack": {"error": result}}

        udp.settimeout(13)
        stat = receive()[0]["stat"]
        assert [stat[k] for k in ("rxnb", "rxok", "rxfw", "ackr", "txnb", "dwnb")] == [3, 1, 1, 50, 1, 6]
        keepalive, addr = down.recvfrom(1024)
        assert client == addr and keepalive[0] == 2 and keepalive[3:] == bytes([2]) + eui
        counters = json.loads(status.read_text())
        assert set(counters) == {"active", "sent", "acked", "failed", "down_active", "pulls",
                                 "pull_acks", "requests", "accepted", "rejected", "down_sent",
                                 "last_result"}
        assert counters["active"] and counters["acked"] == counters["failed"] == 1
        assert counters["down_active"] and counters["pull_acks"] == counters["down_sent"] == 1
        assert counters["requests"] == 6 and counters["accepted"] == 2 and counters["rejected"] == 4
        assert counters["last_result"] == "TX_POWER"
    finally:
        proc.terminate()
        proc.wait(timeout=5)
    print("Semtech UDP loopback, CRC filters, ACKs, timeouts and mock downlink passed")
