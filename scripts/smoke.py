"""Run offline MIPS userspace checks on a trusted E890 release directory."""
import json
import lzma
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

from verify import check, kernel

PROGRAMS = ("bin/busybox", "usr/sbin/dropbear", "lib/libc.so", "lib/libgcc_s.so.1", "sbin/init")
SCRIPTS = ("etc/board.d/02_network", "etc/init.d/dropbear")


def ram_files(kernel_data):
    # OpenWrt's ramips kernel embeds an LZMA-compressed newc archive.
    for match in re.finditer(rb"\x6d\x00\x00\x10\x00\xff{8}", kernel_data):
        decoder = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE, memlimit=32 << 20)
        try:
            data = decoder.decompress(kernel_data[match.start():], max_length=48 << 20)
        except lzma.LZMAError:
            continue
        if data.startswith(b"070701") and decoder.eof:
            break
    else:
        raise ValueError("missing compressed initramfs")

    pos = 0
    files = {}
    while True:
        head = data[pos:pos + 110]
        check(head.startswith(b"070701"), "bad cpio header")
        pos += 110
        size = int(head[54:62], 16)
        length = int(head[94:102], 16)
        name = data[pos:pos + length - 1].decode()
        pos = (pos + length + 3) & ~3
        if name == "TRAILER!!!":
            break
        files[name] = data[pos:pos + size]
        pos = (pos + size + 3) & ~3
    return files


def smoke(release, work):
    ram, = release.glob("*-ebyte_e890-initramfs-kernel.bin")
    flash, = release.glob("*-ebyte_e890-squashfs-sysupgrade.bin")
    ram_data = ram.read_bytes()
    flash_data = flash.read_bytes()
    end, dt = kernel(ram_data, work)
    offset, other_dt = kernel(flash_data, work)
    check(dt == other_dt, "different device trees")
    decoder = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE)
    files = ram_files(decoder.decompress(ram_data[64:end], max_length=64 << 20))
    check(files["init"].startswith(b"#!"), "missing RAM init script")
    check(files["usr/bin/dropbearkey"].rstrip(b"\0") == b"../sbin/dropbear", "keygen")
    check(files["etc/rc.d/S19dropbear"].rstrip(b"\0") == b"../init.d/dropbear", "SSH startup")
    check(not any(name.endswith(("_host_key", "authorized_keys")) for name in files),
          "unexpected embedded SSH keys")
    extra = ()
    check("etc/config/e890_tx" not in files, "unexpected transmitter profile")
    if "usr/sbin/e890-radio" in files:
        for link, target in [
            ("etc/rc.d/S48e890-spi", "../init.d/e890-spi"),
            ("etc/rc.d/S50uhttpd", "../init.d/uhttpd"),
            ("www/luci-static/ridge/mobile.css", "../bootstrap/mobile.css"),
        ]:
            check(files[link].rstrip(b"\0") == target.encode(), link)
        check("etc/uhttpd.key" not in files, "unexpected embedded HTTPS key")
        extra = ("usr/sbin/e890-radio", "etc/init.d/e890-spi", "etc/config/uhttpd",
                 "etc/uci-defaults/95-ridge", "www/luci-static/ridge/cascade.css",
                 "www/luci-static/ridge/ridge.svg")
        ridge = "usr/share/ucode/luci/template/themes/ridge"
        if "etc/init.d/e890-radio" in files:
            if b"tx-profile" in files["usr/sbin/e890-radio"]:
                check(b"option downlink '0'" in files["etc/config/e890_forward"], "downlink default")
                for prefix in ("lib/libuci.so.", "lib/libubox.so.", "usr/lib/libjson-c.so."):
                    lib, = [name for name in files if name.startswith(prefix) and
                            files[name].startswith(b"\x7fELF")]
                    extra += (lib,)
                check(files["usr/lib/libjson-c.so.5"].rstrip(b"\0") == Path(lib).name.encode(),
                      "json-c library link")
                (work / "usr/lib").mkdir(parents=True)
                (work / "usr/lib/libjson-c.so.5").symlink_to(Path(lib).name)
            for link, target in [("etc/rc.d/S95e890-radio", "../init.d/e890-radio"),
                                 (ridge + "/header.ut", "../bootstrap/header.ut"),
                                 (ridge + "/sysauth.ut", "../bootstrap/sysauth.ut")]:
                check(files[link].rstrip(b"\0") == target.encode(), link)
            extra += ("etc/init.d/e890-radio", "etc/config/e890_lora", "etc/config/e890_forward",
                      "usr/share/rpcd/ucode/e890", "usr/share/rpcd/acl.d/luci-app-e890.json",
                      "usr/share/luci/menu.d/luci-app-e890.json", ridge + "/footer.ut",
                      "www/luci-static/resources/ridge.js", "www/luci-static/resources/view/e890/lora.js",
                      "www/luci-static/resources/view/e890/lora.css")
        else:
            check(files[ridge].rstrip(b"\0") == b"bootstrap", ridge)
    fs = work / "root.sqfs"
    fs.write_bytes(flash_data[offset:])
    for name in PROGRAMS + SCRIPTS + extra + ("etc/config/dropbear",):
        check(files[name], f"empty {name}")
        check(files[name] == subprocess.check_output(["unsquashfs", "-cat", fs, name]),
              f"RAM and SquashFS differ for {name}")
        dest = work / name
        dest.parent.mkdir(exist_ok=True, parents=True)
        dest.write_bytes(files[name])
        dest.chmod(0o700)
    check(files["lib/ld-musl-mipsel-sf.so.1"].rstrip(b"\0") == b"libc.so", "loader")
    (work / "lib/ld-musl-mipsel-sf.so.1").symlink_to("libc.so")
    run_mips(work)
    print("Matching RAM and SquashFS components, MIPS shell, LAN mapping and Dropbear passed")


def run_mips(work):
    qemu = shutil.which("qemu-mipsel-static") or shutil.which("qemu-mipsel")
    check(qemu, "install qemu-user or qemu-user-static")
    emulator = [qemu, "-cpu", "24KEc", "-L", str(work)]
    busybox = emulator + [work / "bin/busybox"]
    for script in SCRIPTS:
        subprocess.run(busybox + ["sh", "-n", work / script], check=True)
    subprocess.run(emulator + [work / "usr/sbin/dropbear", "-V"], check=True)
    if (work / "usr/lib/libjson-c.so.5").exists():
        radio = work / "usr/sbin/e890-radio"
        profile = subprocess.check_output(emulator + [radio, "tx-profile"])
        check(profile.strip() == b'{"ready":false}', "expected disabled transmitter")
        if b"check-fifo-eu868" in radio.read_bytes():
            for region, count in (("EU868", 9), ("US915", 8), ("KR920", 7)):
                raw = subprocess.check_output(emulator + [radio, "plan", region, "1", "1"])
                plan = json.loads(raw)
                channels = plan["channels"]
                check(plan["state"] == "stopped" and len(channels) == count, region)
                check(all(c["bandwidth"] == 125 for c in channels[:8]), "multi-SF plan")
                if region == "EU868":
                    check(channels[1]["hz"] == channels[8]["hz"] == 868300000 and
                          channels[8]["bandwidth"] == 250 and channels[8]["sf"] == 7, "DR6 plan")
            print("MIPS receive plan checks passed")
    # Exercise the installed board case with stub UCI functions, offline.
    script = (work / SCRIPTS[0]).read_text().split("ramips_setup_interfaces()", 1)[1]
    script = script.split("ramips_setup_macs()", 1)[0]
    harness = """
ucidef_add_switch() { :; }
ucidef_add_switch_attr() { :; }
ucidef_set_interface_lan() { echo "$1"; }
ramips_setup_interfaces()""" + script + "\nramips_setup_interfaces ebyte,e890\n"
    lan = subprocess.check_output(busybox + ["sh", "-ec", harness], text=True)
    check(lan.strip() == "eth0", "unexpected LAN device")
    if "--handshake" in sys.argv[2:]:
        handshake(work, emulator)


def handshake(work, emulator):
    """Check the release's SSH host key exchange on loopback, without logging in."""
    keygen = work / "usr/bin/dropbearkey"
    keygen.parent.mkdir(exist_ok=True)
    keygen.symlink_to("../sbin/dropbear")
    key = work / "test-key"
    pub = subprocess.check_output(
        emulator + [keygen, "-t", "rsa", "-s", "2048", "-f", key], text=True, timeout=90
    )
    expected = next(row.split()[1] for row in pub.splitlines() if row.startswith("ssh-rsa "))
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = str(sock.getsockname()[1])
    server = emulator + [
        work / "usr/sbin/dropbear", "-E", "-F", "-w", "-s", "-j", "-k", "-l", "lo",
        "-r", key, "-P", work / "pid", "-p", f"127.0.0.1:{port}"
    ]
    with subprocess.Popen(server) as proc:
        try:
            time.sleep(1)
            check(proc.poll() is None, "Dropbear startup failed")
            result = subprocess.check_output(
                ["ssh-keyscan", "-4", "-t", "rsa", "-T", "5", "-p", port, "127.0.0.1"],
                text=True, timeout=10
            )
            check(result.split()[2] == expected, "unexpected loopback host key")
        finally:
            proc.terminate()
    print("Loopback SSH host key exchange passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        smoke(Path(sys.argv[1]), Path(tmp))
