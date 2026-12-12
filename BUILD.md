# E890 LG12 bench build

This target is for the 32 MiB flash layout in [DEVICE.md](DEVICE.md).
The shared UniElec profile name is insufficient to identify compatible
hardware. Leave the original firmware installed until recovery has been
tested on the same board revision.

## Sources and build

Use a clean Linux host with the packages in the
[release workflow](.github/workflows/release.yml). Run as a regular user.
Allow several GiB for downloads and intermediate files. Reduce `JOBS` on
memory-constrained hosts.

```sh
work=$(mktemp -d)
JOBS=3 scripts/build.sh "$work"
(cd "$work/release" && sha256sum -c SHA256SUMS)
```

The build uses the SHA-256-pinned OpenWrt v25.12.6 archive (tag commit
`64900e756efa667774214f9c6b17c113222e01f7`, distribution revision
`r33311-981c978eff`) and its in-tree packages only. No external feeds are
installed. OpenWrt builds the cross-toolchain, Linux 6.12.112, packages and
filesystems. The mt76 driver package includes upstream prebuilt MT7628
Wi-Fi microcontroller firmware. No file from a device dump is a build input.

The [config fragment](board/config) selects `ramips/mt76x8` and
`ebyte_e890`. [Preparation](scripts/prepare.sh) installs the device tree
and image recipe, selects a single Ethernet LAN and binds Dropbear to that
LAN. The stock Wi-Fi configuration is absent. The console is configured
for 57600 baud. The SPI mapping is provisional. Neither a packet forwarder
nor cellular provisioning is included. No password or access key is embedded.

## Release and offline checks

The release workflow runs on `e890-v*` tags. It builds in a clean runner,
checks both uImages, compares the embedded device trees, checks the flash
layout, inspects the SquashFS and validates upgrade metadata and packages.
A separate job publishes a prerelease with the two images, package manifest
and SHA-256 sums. Keep the checksums with the exact build that produced them.

For additional userspace testing use the scripts on `main` and install `qemu-user` or `qemu-user-static`,
`device-tree-compiler` and `squashfs-tools`. Only run this on trusted builds.
For downloaded release assets replace the directory below with the directory
containing all four files.

```sh
(cd "$work/release" && sha256sum -c SHA256SUMS)
python3 -B scripts/smoke.py "$work/release"
```

The smoke test compares files from the embedded RAM filesystem with the
SquashFS, runs the MIPS BusyBox shell and Dropbear version command, checks
shell syntax and exercises the LAN board case with stub UCI functions.
It does not boot the kernel or test hardware.

### Optional SSH handshake

With OpenSSH client tools installed, add `--handshake` to the smoke command.
The test runs the release's MIPS key generator and Dropbear under QEMU. It
binds only to host loopback on a temporary port, disables password and root
logins and forwarding, verifies the fresh host key with `ssh-keyscan` and
stops the process. This tests protocol negotiation without authentication.
The temporary key stays outside the release and is discarded afterward.

## Hardware acceptance

1. Confirm the board revision, flash part, serial console and working
   recovery method. Keep complete, verified backups of all four top-level
   partitions off the gateway and outside Git.
2. Use an isolated Ethernet connection. Confirm the bootloader's RAM load
   address and decompression limits. Test the **initramfs** image through
   a RAM-only boot path with serial logging. Avoid all flash-write options.
3. Check kernel startup, memory, MTD boundaries, Ethernet link and DHCP.
   Set credentials locally and verify LAN SSH. Confirm factory MAC and radio
   calibration are read correctly without printing identifiers publicly.
4. Check SPI bus numbering, reset lines and the exact radio module before
   enabling any transmit function. Confirm a power cycle returns to stock.
5. The **sysupgrade** image declares only `ebyte,e890`. Stock firmware
   advertises a different board identity. Do not force an upgrade from
   stock or retain its settings. Validate an installation and recovery
   procedure before permanent use. Verify reboot and persistent settings
   separately after installation.

## RC1 verification record

[GitHub Actions](https://github.com/denysvitali/ebyte-e890-openwrt/actions/runs/48965271797)
built [e890-v0.1.0-rc1](https://github.com/denysvitali/ebyte-e890-openwrt/releases/tag/e890-v0.1.0-rc1)
from commit `70f2727`. The downloaded assets matched the release checksums.

| Asset | Bytes | SHA-256 |
| --- | ---: | --- |
| initramfs kernel | 5,290,049 | `3abe782a92d50241c7efbcc336aba019ba3b3b200a4747572be60fce962edc0b` |
| SquashFS sysupgrade | 5,374,213 | `1ce97c39da3fe8828bf5049939e6850e5d7ba17c66d4d967ec5edc1c79d03ab2` |
| package manifest | 3,574 | `b4bb193759c3d552dec0ef311c8196ddf2328c180f3508633ecd75bb1d7fc1ed` |

The published images passed the offline checks and MIPS userspace smoke
test. The emulated LAN case selected `eth0`. Dropbear 2025.89 completed
loopback key exchange using its fallback after the host could not directly
re-execute the MIPS binary. See the [hardware observations](DEVICE.md#rc1-observations)
for the subsequent live SSH test and outstanding peripheral checks.
The RAM image expands to 9,737,146 bytes before unpacking the initramfs.
Confirm the bootloader can decompress this much data before a RAM test.

### Stock upgrade validation

The stock E890-868/915LG12-V1.1 web interface rejected the published RC1
sysupgrade file during its upload check (`sysupgrade -T`). The device
continued running Linux 4.14.91. That check performed no write.

The stock checker requires an exact board name in the image metadata.
The stock device tree lists `unielec,u7628-01-128m-16m` first, while RC1
declares only `ebyte,e890`. This mismatch is consistent with the generic
rejection message. Adding a shared UniElec identifier would advertise this
32 MiB layout to other boards. Keep the dedicated E890 identifier and
validate a RAM boot and recovery path before planning a stock migration.

### Hardware test status

A subsequent bench attempt used the published RC1 sysupgrade image with
fresh settings and the stock compatibility override. The web interface
reported the expected size and SHA-256 and acknowledged starting the
flash. The previous wireless management connection then dropped. The
operator subsequently confirmed that the gateway booted and displayed
OpenWrt 25.12.6. This is one reported hardware boot. Recovery and settings
persistence after another restart remain unverified. Do not treat this
attempt as an installation procedure.

RC1 sets up the Ethernet jack as LAN with a DHCP server. It has no LuCI
web interface and does not join the previous wireless network. For an
already installed unit, connect one computer directly to the gateway on
an isolated link. Request a DHCP lease or use `192.168.1.2/24` on that
computer. Check `ssh root@192.168.1.1` on the direct link. Set a new
password with `passwd` before connecting to a shared network. Check
`uname -r` for `6.12.112` and `cat /tmp/sysinfo/board_name` for
`ebyte,e890`. Keep raw output private.

From a computer on the isolated Ethernet link, run the following from the
repository root to check RC1 without changing settings.

```sh
ssh -T root@192.168.1.1 'sh -s' < scripts/check-boot.sh
```

The script prints fixed labels only. A `CHECK` line means the expected
value was absent. The overlay check confirms the mount type and flags.
Verify persistence separately by signing in again after a clean restart.
A device node alone cannot establish that the radio responds.

### Independent build comparison

A second build from the pinned archive on Debian with three parallel jobs
passed the same image checks and the loopback SSH smoke test. Its package
manifest and the device trees embedded in both images matched RC1 byte
for byte. The complete firmware images had different hashes.

- The extracted RAM filesystems and SquashFS file trees differed in three
  files each, the generated APK public key, the installed-package database
  and the package scripts archive. All 230 archived script bodies matched.
  The unprivileged SquashFS extraction omitted the console device node.
- The default compiler settings embedded the build account and hostname.
  After rebuilding with the same labels as the GitHub runner, only the
  20-byte GNU build ID differed in the decompressed sysupgrade kernel
  payload, including the appended device tree.

Builds from `main` after RC1 use fixed `builder` and `buildhost` labels to
keep local account and host names out of the kernel. Use the tagged source
for RC1 comparisons. Generate package signing keys locally and keep private
keys outside the repository.

These tests support confidence in the image contents. The board still has
a single firmware partition, and no working rollback path has been verified.
