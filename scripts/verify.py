"""Check OpenWrt images offline. Never execute target programs."""
import hashlib
import json
import lzma
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib


def check(ok, reason):
    if not ok:
        raise ValueError(reason)


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def kernel(image, tmp):
    magic, hcrc, _, size, load, entry, crc, os_id, arch, kind, comp = struct.unpack_from(
        ">7I4B", image
    )
    end = 64 + size
    check(magic == 0x27051956 and end <= len(image), "bad uImage header")
    check(zlib.crc32(image[:4] + bytes(4) + image[8:64]) == hcrc, "header CRC")
    check(zlib.crc32(image[64:end]) == crc, "payload CRC")
    check((os_id, arch, kind, comp) == (5, 5, 2, 3), "expected Linux/MIPS/kernel/LZMA")
    check(load == entry == 0x80000000, "unexpected kernel address")
    raw = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE).decompress(
        image[64:end], max_length=64 << 20
    )
    check(len(raw) < 64 << 20, "kernel too large")
    start = raw.rfind(b"\xd0\x0d\xfe\xed")
    check(start >= 0, "missing DTB")
    length = struct.unpack_from(">I", raw, start + 4)[0]
    dtb = tmp / "board.dtb"
    dtb.write_bytes(raw[start:start + length])
    check(output("fdtget", dtb, "/", "compatible").split()[0] == "ebyte,e890", "board")
    check(output("fdtget", "-tx", dtb, "/memory@0", "reg") == "0 8000000", "RAM")
    parts = "/palmbus@10000000/spi@b00/flash@0/partitions"
    for offset, name, size in [(0, "bootloader", 0x30000), (0x30000, "config", 0x10000),
                               (0x40000, "factory", 0x10000), (0x50000, "firmware", 0x1fb0000)]:
        node = f"{parts}/partition@{offset:x}"
        check(output("fdtget", dtb, node, "label") == name, name)
        check(output("fdtget", "-tx", dtb, node, "reg") == f"{offset:x} {size:x}", name)
        props = output("fdtget", "-p", dtb, node).split()
        check(("read-only" in props) == (name != "firmware"), name)
    return end, dtb.read_bytes()


def verify(tree, release, tmp):
    images = tree / "bin/targets/ramips/mt76x8"
    ram, = images.glob("*-ebyte_e890-initramfs-kernel.bin")
    sysupgrade, = images.glob("*-ebyte_e890-squashfs-sysupgrade.bin")
    manifest, = images.glob("*-ebyte_e890.manifest")
    first = ram.read_bytes()
    second = sysupgrade.read_bytes()
    end, board = kernel(first, tmp)
    check(end == len(first), "unexpected initramfs trailer")
    offset, board2 = kernel(second, tmp)
    check(board == board2, "device trees differ")
    props = output("fdtget", "-p", tmp / "board.dtb", "/pinctrl").split()
    check("ephy-digital" in props and "ephy-analog" not in props, "SPI GPIO pads")
    check(len(second) <= 0x1fb0000, "exceeds firmware partition")
    check(second[offset:offset+4] == b"hsqs", "missing SquashFS")
    fs = tmp / "root.sqfs"
    fs.write_bytes(second[offset:])
    dropbear = output("unsquashfs", "-cat", fs, "etc/config/dropbear")
    check("DirectInterface 'lan'" in dropbear, "SSH must bind to LAN")
    network = output("unsquashfs", "-cat", fs, "etc/board.d/02_network")
    check("ebyte,e890" in network, "missing network setup")
    uhttpd = output("unsquashfs", "-cat", fs, "etc/config/uhttpd")
    listeners = [line.split()[-1] for line in uhttpd.splitlines()
                 if line.strip().startswith("list listen_")]
    check(sorted(listeners) == sorted(f"{addr}:{port}" for addr in ("127.0.0.1", "192.168.1.1")
                                      for port in (80, 443)), "unexpected web listener")
    check("option redirect_https 1" in " ".join(uhttpd.split()), "missing HTTPS redirect")
    for path, expected in [
        ("etc/uci-defaults/95-ridge", "luci.main.mediaurlbase=/luci-static/ridge"),
        ("www/luci-static/ridge/cascade.css", "../bootstrap/cascade.css"),
        ("www/luci-static/ridge/ridge.svg", "<svg"),
        ("www/luci-static/resources/ridge.js", "rg-dock"),
        ("usr/share/rpcd/ucode/e890", "e890.lora"),
        ("www/luci-static/resources/view/e890/lora.js", "e890.lora"),
        ("etc/init.d/e890-spi", "bind_gpio_spi spi2.0 spi2 spi-lora"),
    ]:
        check(expected in output("unsquashfs", "-cat", fs, path), path)
    for name in ("e890_lora", "e890_forward"):
        installed = output("unsquashfs", "-cat", fs, "etc/config/" + name)
        defaults = Path(__file__).resolve().parents[1] / "package"
        source = (defaults / "e890-radio/files/e890_lora" if name == "e890_lora" else
                  defaults / "luci-app-e890/root/etc/config/e890_forward")
        check(installed == source.read_text().strip() and "option enabled '0'" in installed, name)
        if name == "e890_lora":
            check("option history '0'" in installed, "message history must default to off")
        if name == "e890_forward":
            check("option downlink '0'" in installed, "downlinks must default to off")
    check("squashfs-root/etc/config/e890_tx" not in output("unsquashfs", "-ls", fs).splitlines(),
          "unexpected transmitter profile")
    packages = {line.split()[0] for line in manifest.read_text().splitlines() if line}
    for name in ("dropbear", "kmod-mt7603", "kmod-spi-gpio", "kmod-spi-dev",
                 "e890-radio", "luci-app-e890", "luci-light", "luci-theme-bootstrap", "uhttpd", "px5g-mbedtls",
                 "rpcd-mod-luci", "wpad-basic-mbedtls", "libjson-c5"):
        check(name in packages, name)
    meta = tmp / "metadata.json"
    subprocess.run([tree / "staging_dir/host/bin/fwtool", "-i", meta, sysupgrade], check=True)
    info = json.loads(meta.read_text())
    check(info["supported_devices"] == ["ebyte,e890"], "unexpected upgrade targets")
    check(info["version"]["target"] == "ramips/mt76x8", "wrong target")
    release.mkdir()
    for file in (ram, sysupgrade, manifest):
        shutil.copyfile(file, release / file.name)
    sums = [f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n"
            for p in sorted(release.iterdir())]
    (release / "SHA256SUMS").write_text("".join(sums))
    print("".join(sums))


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        verify(Path(sys.argv[1]).resolve(), Path(sys.argv[2]), Path(temp))
