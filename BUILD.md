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

For additional userspace testing install `qemu-user` or `qemu-user-static`,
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
