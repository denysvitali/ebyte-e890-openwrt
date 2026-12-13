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
`r33311-981c978eff`) and [two feeds](scripts/feeds.sh) from that release.
The packages revision is `093d551675b1119a06ef224d419905e8d6b2af1a` and
LuCI is `75a306df84a020c57a631ef5b4c02ace56d93387`. The script checks
both archives against pinned hashes. OpenWrt builds the cross-toolchain, Linux 6.12.112, packages and
filesystems. The mt76 driver package includes upstream prebuilt MT7628
Wi-Fi microcontroller firmware. No file from a device dump is a build input.

The [config fragment](board/config) selects `ramips/mt76x8` and
`ebyte_e890`. [Preparation](scripts/prepare.sh) installs the device tree
and image recipe, selects a single Ethernet LAN and binds Dropbear to that
LAN. The stock Wi-Fi configuration is absent. The console is configured
for 57600 baud. SPI2 hosts the concentrator. The use of SPI1
remains unknown. Cellular provisioning is absent. No password or access key is embedded.

## RC2 additions

Use the RC1 tag for the minimal baseline. RC2 includes LuCI Light, local
certificate generation, the [Ridge theme](theme/) and an E890 SPI service.
The service checks the board and both sysfs paths before binding spidev.
It leaves the flash controller alone. No radio process starts at boot.

The [radio package](package/e890-radio/) builds the host code from the
pinned [Semtech SX1302 HAL V2.1.0](https://github.com/Lora-net/sx1302_hal/tree/V2.1.0).
It includes upstream precompiled concentrator microcode. The local patch
skips the reference design's I²C temperature sensor on the half-duplex
diagnostic path. No I²C bus was observed. This does not implement temperature
compensation or packet reception.

On an idle, matching board, `e890-radio probe` checks the revision on
`/dev/spidev2.0` before selecting the model ID register. An unrecognized
revision stops the test. Only on a confirmed EU868 module, use
`e890-radio init-eu868` to pulse reset, check identification and request
receive-only initialization on 868.1, 868.3 and 868.5 MHz. Success requires
a running concentrator counter. RC2 alone did not pass the identification step.
The pad selection fix is included from RC3 onward.

## Radio support

The kernel uses [OpenWrt's MT76x8 pinctrl support](https://github.com/openwrt/openwrt/blob/v25.12.6/target/linux/ramips/patches-6.12/809-pinctrl-mtmips-allow-mux-SDXC-pins-for-mt76x8.patch)
to route SPI2 to digital pads. The receiver uses the same pinned HAL as
RC2. The half-duplex path also skips the temperature read with zero RSSI
temperature correction. See [live checks](DEVICE.md#lora-pad-selection-and-live-tests).

The receiver supports 125 kHz multi-SF LoRa channels. EU868, US915, AU915,
AS923-1, and IN865 have eight channels per plan. KR920 and RU864 have seven.
US915 and AU915 support sub-bands 1 through 8. Presets use
[The Things Network frequency plans](https://github.com/TheThingsNetwork/lorawan-frequency-plans)
and the Semtech AS923 SX1250 example. Confirm these match the local server.
RC5 adds the [EU868 standard LoRa channel](https://github.com/Lora-net/sx1302_hal/blob/V2.1.0/packet_forwarder/global_conf.json.sx1250.EU868)
on IF8 at 868.3 MHz, SF7 and 250 kHz for reception. IF1 still receives
125 kHz at the same frequency. Both use radio 1. The wider receiver does
not change the downlink limits.
There is no 500 kHz, FSK, GPS or fine timestamp support.

The [LuCI app](package/luci-app-e890/) calls a scoped rpcd service. The
receiver owns an exclusive lock and updates counters in RAM. The optional
forwarder sends Semtech UDP v2 PUSH_DATA and counts matching PUSH_ACK
responses. Sent includes periodic status messages. An active socket alone
does not prove delivery. Test a known node by comparing the channel, CRC
and packet count with the server and checking the acknowledgment counter.
Keep real gateway EUIs, packets and server settings private.

After RC5, optional [message history](README.md#message-history) stores 128
frames in a fixed ring. The worker updates a root-only RAM snapshot at most
once per two-second status interval when new frames arrive. A write failure
sets a status flag and leaves reception running. The history RPC requires
write permission for the LoRa app and returns at most 12 frames per request.
Regular status polls never include payloads. An unclean exit may leave the
snapshot in RAM until the next start or reboot. The RPC checks for a running
receiver before returning frames.

Run the host tests and, after building, the MIPS tests with QEMU. The
tests use loopback, synthetic payloads and a simulated radio. They check
CRC filters, status reports, acknowledgments, malformed requests, timing
across counter wrap, power checks and airtime limits across restarts.
`test-rx.py` links the production channel configuration and patched
Semtech HAL. It substitutes SPI reads to check channel readback and
passes synthetic FIFO records through `lgw_receive()` on both RF chains.

```sh
sh package/e890-radio/tests/test-monitor.sh
node package/luci-app-e890/tests/messages.mjs
for test in package/e890-radio/tests/test-*.py; do
    python3 -B "$test" "$work/openwrt-25.12.6"
done
```

### Receiver diagnostics

After RC4, the worker samples read-only values through the pinned
[Semtech register map](https://github.com/Lora-net/sx1302_hal/blob/V2.1.0/libloragw/src/loragw_reg.c).
`e890-radio status` returns these under `diagnostics` in the RAM snapshot.
Missing readings are reported as null.

| Reading | Interpretation |
| --- | --- |
| Modem | The multi-SF modem is enabled and the channel, clock and spreading factor masks match the plan |
| Raw RSSI A and B | Minimum and maximum decimator readings since start, in raw units. Variation can reflect noise |
| Sync errors, payload errors, good packets | Current 8-bit multi-SF chip counters. They can reset and exclude the separate SF7 receiver |
| HAL packets | Packets returned to the worker before modulation, channel and CRC checks |

Compare changes during a known uplink. If the chip counts good packets
and the HAL count stays flat, check the path between the FIFO and the
worker. If HAL packets increase but channel counts stay flat, check the
channel and packet type. With no known traffic, neither changing RSSI nor
sync errors alone confirms that the antenna path works.

RC5 checks the chip's channel offsets, radio assignments and sync settings
at startup. For EU868 it also verifies the service modem's enable bit,
bandwidth and SF. A read error or mismatch stops startup with `tuning`.
These checks cannot establish the physical band or antenna performance.

On an idle EU868 unit, `e890-radio check-fifo-eu868` runs a two-minute
receive-only test on the public plan. Stop the receiver first in LuCI.
The command takes the same exclusive lock, resets the concentrator and
temporarily enables sync and header failure metadata. It counts records
read from the chip's FIFO without logging payloads or opening a network
socket. It restores the normal metadata settings and stops the HAL on
exit. Restart the receiver in LuCI to resume normal operation.

Failed sync records show that the host can read hardware events. Other
events can include frames with bad or absent CRC. An empty buffer is
inconclusive. Use a known uplink with the normal receiver to verify CRC,
frequency and packet counts.

## Experimental EU868 downlinks

RC4 implements a subset of [Semtech UDP v2](https://github.com/Lora-net/sx1302_hal/blob/V2.1.0/packet_forwarder/PROTOCOL.md).
The gateway sends PULL_DATA every ten seconds to a separate IPv4 UDP port
on the uplink host, counts matching PULL_ACK responses and answers PULL_RESP
with TX_ACK. UDP provides no server authentication or encryption. Use only
a protected path to a trusted server. A server with access can request RF
transmission. Keep it disabled on unverified hardware.

The scheduler accepts one packet at a time on RF chain 0, timestamped
80 ms to 10 s ahead of the concentrator clock. It supports inverted LoRa
SF7–12 at 125 kHz, coding rate 4/5, explicit header and 6–16 preamble symbols.
Immediate, GPS, other regions and unlisted frequencies are rejected.
**Accepted** means the HAL accepted the schedule. **Sent** counts observed
TX_EMITTING states, which polling may miss. Neither proves delivery.

Before a bench test, verify the module band, antenna path, calibrated gain
table for this exact board, network plan and applicable local operating
limits. Use a suitable RF test setup. The image contains no transmit
profile. Stop the service before changing its local configuration.
The private, root-only UCI file `/etc/config/e890_tx` requires a
`config transmitter 'main'` section with all fields below.

| Field | Meaning |
| --- | --- |
| `enabled`, `region` | Explicit `1` and `EU868` |
| `antenna_gain` | Nonnegative antenna gain in dBi, rounded up |
| `max_eirp` | Site limit in whole dBm, capped at 14 |
| `duty_permille` | Aggregate airtime fraction in thousandths, 1 to 10 |
| `list frequency` | One integer Hz per allowed channel from the EU868 receive plan or 869525000 |
| `list gain` | Measured conducted dBm, PA gain (0 or 1) and SX1250 power index (0–22) separated by colons, in strictly increasing power order |

`e890-radio tx-profile` validates the format without accessing hardware.
It cannot verify calibration. The server's requested EIRP minus antenna gain
must exactly match a nonnegative gain row. All rows must respect the cap.
A global airtime reservation in RAM survives service restarts and clears
on reboot. These limits cannot establish regulatory compliance.

With the receiver stopped and EU868 saved, enable forwarding in **Network
server** and separately authorize downlinks. Save and start the receiver.
Revoking downlinks in LuCI stops the service and disables automatic startup.
Check pull acknowledgments and compare accepted requests with measurements
on a suitable receiver. No real downlink or end-to-end join has been verified.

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

## RC5 verification record

[GitHub Actions](https://github.com/denysvitali/ebyte-e890-openwrt/actions/runs/49006977099)
built [e890-v0.1.0-rc5](https://github.com/denysvitali/ebyte-e890-openwrt/releases/tag/e890-v0.1.0-rc5) from
`b89b6e4`. All four downloads matched GitHub's SHA-256 digests. Both
images and the manifest matched `SHA256SUMS`.

| Asset | Bytes | SHA-256 |
| --- | ---: | --- |
| initramfs kernel | 5,747,556 | `ef93d80c4822c45b141f40db96c2fd82a94be46e19a277db926a48f3ab27af9e` |
| SquashFS sysupgrade | 5,832,965 | `3f245e91305bce43e783355cf153fd4c7ee78bc949dea7962777161588cfc70a` |
| package manifest | 4,568 | `c78286f2be2294f9c1700b8980fa81cd1e1e029640da274fe01a1152429f5d2c` |

The local and published images passed MIPS userspace, receive plan,
loopback SSH and `sysupgrade -T` checks. The published initramfs kernel
expands to 10,188,723 bytes. Device trees, radio binaries, service scripts,
radio defaults, rpcd code, Ridge script and LoRa UI files matched across
builds. Only the generated `luci-base` version differed in the manifests.

The running RC1 unit received the radio and LoRa UI updates. The live
phone and desktop views showed separate 125 and 250 kHz rows at 868.3 MHz.
The [FIFO checks](DEVICE.md#lora-pad-selection-and-live-tests) produced
sync failures only. Reception from a known node remains unverified.
No transmission, physical RC5 boot, persistence or recovery test was performed.

## RC4 verification record

[GitHub Actions](https://github.com/denysvitali/ebyte-e890-openwrt/actions/runs/49000018817)
built [e890-v0.1.0-rc4](https://github.com/denysvitali/ebyte-e890-openwrt/releases/tag/e890-v0.1.0-rc4)
from `f7db1e5`. The clean build passed the MIPS userspace and simulated
radio tests. All four downloaded assets matched GitHub's SHA-256 digests.
The three payloads matched `SHA256SUMS`.

| Asset | Bytes | SHA-256 |
| --- | ---: | --- |
| initramfs kernel | 5,746,714 | `7c5465d3060c3d4d21e04b6da4b75fbca6e4cc39d6f3ff27bdd708ddf4a45909` |
| SquashFS sysupgrade | 5,832,965 | `e577efb390614c77c3ee3b777b40abc96a39aee17270ce64cd160f2b096c3941` |
| package manifest | 4,568 | `7ab1f48968e42cdbfebc764a14c69d0edde5ccad09102f72f4d758c95644d1bf` |

Local and published images passed offline checks, the MIPS smoke test,
loopback SSH key exchange and the running RC1 unit's `sysupgrade -T` check.
The published initramfs kernel expands to 10,187,475 bytes. Device trees,
radio executable, SPI and radio services, radio defaults, rpcd code, Ridge
script and LoRa scripts and styles matched across builds. The manifests
differed only in the generated `luci-base` version.

The running RC1 unit received updated userspace files only. No transmitter
profile or network server was configured. RF downlinks were not exercised.
RC4 has no physical boot, persistence or recovery test. The additional
[receiver diagnostics](#receiver-diagnostics) in `e6d9f22` postdate RC4.

## RC3 verification record

[GitHub Actions](https://github.com/denysvitali/ebyte-e890-openwrt/actions/runs/48988842607)
built [e890-v0.1.0-rc3](https://github.com/denysvitali/ebyte-e890-openwrt/releases/tag/e890-v0.1.0-rc3)
from `4bd4fea`. All four downloaded assets matched GitHub's digests.
The three payloads matched `SHA256SUMS`.

| Asset | Bytes | SHA-256 |
| --- | ---: | --- |
| initramfs kernel | 5,741,691 | `1517d1ae3ba2375b344975afa2c1dc1c2847ff414a188b71efa7dcdf39c362b2` |
| SquashFS sysupgrade | 5,832,965 | `2372729adafed4d9f3eedfa76f890348d7826bf31e2bc35546a669abd8b0797a` |
| package manifest | 4,568 | `d340808b3b3185b70ba8593eaa9cad9ed1c21af2465605fc625a8fd81fef6cf0` |

Both local and published builds passed the offline checks, MIPS smoke test,
loopback SSH key exchange and the running RC1 unit's `sysupgrade -T` test.
The published initramfs kernel expands to 10,182,867 bytes. Both device trees,
the radio executable, SPI and radio services, rpcd code, Ridge and LoRa scripts
and styles matched across builds. The manifests differed only in the
generated `luci-base` version as in RC2.

The updated components ran on RC1 with the compatibility module. During
a 40-minute EU868 observation the receiver reported no errors and counted
zero packets. The synthetic MIPS UDP loopback test passed. No external
uplink server was configured. The RC3 image itself has no physical boot,
Ethernet, persistence or recovery test yet.

## RC2 verification record

[GitHub Actions](https://github.com/denysvitali/ebyte-e890-openwrt/actions/runs/48981761376)
built [e890-v0.1.0-rc2](https://github.com/denysvitali/ebyte-e890-openwrt/releases/tag/e890-v0.1.0-rc2)
from commit `53b346c`. All four downloaded assets matched GitHub's digests.
The three payloads also matched `SHA256SUMS`.

| Asset | Bytes | SHA-256 |
| --- | ---: | --- |
| initramfs kernel | 5,724,249 | `f019772717d493001799eeb41781d07d8ddf974857750fb671f5a63cf2f6afcb` |
| SquashFS sysupgrade | 5,832,965 | `2c92b963c6d4e46b1679eca3d0712d75b5d734be2be31d13dc34e6ba142a2fd0` |
| package manifest | 4,545 | `b5d26c6bcf9d8f3c5da63ef1f21bcd7c54383f025677aa72084f60e4043501dc` |

Both local and published builds passed the offline checks, MIPS userspace
test and loopback SSH key exchange. The running RC1 gateway accepted both
sysupgrade images with `sysupgrade -T`. This checks image compatibility
without writing flash. RC2 boot, persistence and recovery remain untested.
The published initramfs kernel expands to 10,165,498 bytes.

The device trees, radio tool, SPI service, uhttpd configuration and Ridge
assets matched between the two builds. The complete images differed.
Only the `luci-base` version differed in the manifests. LuCI's source
archive fallback derives this value from file timestamps, including
host tools generated under `modules/luci-base/src`. Both builds used the
same pinned LuCI archive. The larger mobile menu targets on `main` landed
after the RC2 tag.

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
