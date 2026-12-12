#!/usr/bin/env python3
"""Run the pinned, patched MIPS HAL with synthetic SPI reads. No hardware access."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
tree = Path(sys.argv[1]).resolve()
cc, = tree.glob("staging_dir/toolchain-*/bin/mipsel-openwrt-linux-musl-gcc")
hal, = tree.glob("build_dir/target-*/sx1302_hal-*/libloragw")
root, = tree.glob("build_dir/target-*/root-ramips")
qemu = shutil.which("qemu-mipsel-static") or "qemu-mipsel"

with tempfile.TemporaryDirectory() as path:
    exe = Path(path) / "rx"
    subprocess.run([
        cc, "-Os", "-Wall", "-Wextra", "-Werror", f"-I{hal}/inc", f"-I{src}",
        src / "monitor.c", src / "rxconfig.c",
        Path(__file__).with_suffix(".c"), hal / "libloragw.a", hal.parent / "libtools/libtinymt32.a",
        "-Wl,--wrap=lgw_spi_open,--wrap=lgw_spi_r,--wrap=lgw_spi_rb,--wrap=lgw_spi_close", "-lm", "-o", exe
    ], check=True, env=dict(os.environ, STAGING_DIR=str(tree / "staging_dir")))
    subprocess.run([qemu, "-cpu", "24KEc", "-L", root, exe], cwd=path, check=True, timeout=10)
