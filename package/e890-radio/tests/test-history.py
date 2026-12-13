#!/usr/bin/env python3
"""Exercise the MIPS history writer and rpcd pagination with synthetic data."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

package = Path(__file__).resolve().parents[1]
tree = Path(sys.argv[1]).resolve()
cc, = tree.glob("staging_dir/toolchain-*/bin/mipsel-openwrt-linux-musl-gcc")
root, = tree.glob("build_dir/target-*/root-ramips")
qemu = shutil.which("qemu-mipsel-static") or "qemu-mipsel"
emulator = [qemu, "-cpu", "24KEc", "-L", root]
ucode = emulator + [root / "usr/bin/ucode", "-L", root / "usr/lib/ucode/*.so",
                    "-L", root / "usr/share/ucode/*.uc"]
rpc = package.parent / "luci-app-e890/root/usr/share/rpcd/ucode/e890"
acl = json.loads((rpc.parents[1] / "acl.d/luci-app-e890.json").read_text())["luci-app-e890"]
assert "history" in acl["write"]["ubus"]["e890.lora"]
assert "history" not in acl["read"]["ubus"]["e890.lora"]

with tempfile.TemporaryDirectory() as path:
    tmp = Path(path)
    subprocess.run([cc, "-Os", "-Wall", "-Wextra", "-Werror", "-Isrc",
                    '-DHISTORY_PATH="history.json"', "src/history.c", "src/monitor.c",
                    "tests/history.c", "-o", tmp / "test"], check=True, cwd=package,
                   env=dict(os.environ, STAGING_DIR=str(tree / "staging_dir")))
    status, data = subprocess.check_output(emulator + [tmp / "test"], cwd=tmp).splitlines()
    assert b'"hex"' not in status
    (tmp / "history.json").write_bytes(data)
    subprocess.run(ucode + ["-c", "-o", tmp / "rpc.uc", rpc], check=True)
    # The emulator has no running procd or radio. Stub just those inputs.
    source = rpc.read_text()
    function = source[source.index("function history("):source.index("function save(")]
    script = """
import { readfile } from 'fs';
let enabled = '1';
function cursor() { return { get: () => enabled }; }
const radio = 'synthetic';
function command() { return { state: 'running', recording: true, received: 130 }; }
""" + function.replace("/var/run/e890-history.json", "history.json") + """
let before = 0;
let ids = [];
while (length(ids) < 128) {
    let page = history(before);
    if (page.total != 128 || !length(page.frames) || length(page.frames) > 12) exit(1);
    for (let frame in page.frames) {
        before = frame.id;
        push(ids, before);
    }
    if (!page.more) break;
}
enabled = '0';
if (length(history(0).frames)) exit(1);
print(ids);
"""
    ids = subprocess.check_output(ucode + ["-e", script], cwd=tmp, timeout=20)
    assert json.loads(ids) == list(range(130, 2, -1))
print("MIPS history writer, RPC compilation, permission scope and pagination passed")
