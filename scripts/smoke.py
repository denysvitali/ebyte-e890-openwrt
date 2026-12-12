"""Run offline MIPS userspace checks on a trusted E890 release directory."""
import lzma
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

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
    fs = work / "root.sqfs"
    fs.write_bytes(flash_data[offset:])
    for name in PROGRAMS + SCRIPTS + ("etc/config/dropbear",):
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


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        smoke(Path(sys.argv[1]), Path(tmp))
