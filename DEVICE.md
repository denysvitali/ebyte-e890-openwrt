# Ebyte E890 gateway

## Identification

The stock LuCI overview reports **E890-868/915LG12-V1.1** on a MediaTek
MT7628AN. The shared firmware label does not identify the fitted radio band
or PCB revision. Check the enclosure and board markings before selecting
a regional configuration.

Ebyte describes the [E890 family](https://www.cdebyte.com/news/1323) as
eight-channel LoRaWAN gateways. The [manufacturer's manual index](https://www.cdebyte.com/Resources-Download)
lists E890-470LG12, E890-868LG12 and E890-915LG12 separately. Match the
label to the correct manual before using its specifications.

### Antenna connectors

The [E890-868LG12](https://www.cdebyte.com/pdf-down.aspx?id=2173) and
[E890-915LG12](https://www.cdebyte.com/pdf-down.aspx?id=2174) manuals
list three SMA connectors on printed page 8. Ebyte labels item 8
`WIFI-M` (main, station mode), item 9 `WIFI-D` (auxiliary, AP mode)
and item 10 `LoRa`. These are the manufacturer's labels. Which antenna
paths the OpenWrt driver uses for each interface remains unverified.

## Stock firmware observations

The following details come from LuCI and an offline inspection of the
`firmware` MTD partition exported through System → Backup / Flash Firmware
→ Save mtdblock. The configuration backup is a separate archive. Keep both
types of export private, as the firmware partition can include writable data.

| Item | Evidence |
| --- | --- |
| Board profile | Kernel device tree lists `unielec,u7628-01-128m-16m` and `unielec,u7628-01` |
| Processor | LuCI reports MediaTek MT7628AN ver:1 eco:2 |
| Memory | Device tree declares 128 MiB of RAM |
| Build | OpenWrt SNAPSHOT, `ramips/mt76x8`, `mipsel_24kc`, empty upstream revision field |
| Kernel | Linux 4.14.91, MIPS legacy uImage, LZMA compression, timestamp 2021-11-03 UTC |
| Root filesystem | SquashFS 4.0, XZ compression, 256 KiB blocks, 8,444,380 bytes used |
| Software | 291 package records in the base image, including `lorawan` 1.0-1, `kmod-mt7603` and Mosquitto |
| Gateway | Stock packet forwarder configuration selects SPI on `/dev/spidev2.0` for an SX130x concentrator |

### Flash layout

**The board profile name says 16 MiB, but the stock device tree maps
32 MiB of SPI NOR.** LuCI reports matching partition sizes. Verify the
physical chip and bootloader limits before choosing an image profile.

| MTD | Partition | Flash offset | Size in bytes |
| --- | --- | ---: | ---: |
| 0 | bootloader | `0x0000000` | 196,608 |
| 1 | config | `0x0030000` | 65,536 |
| 2 | factory | `0x0040000` | 65,536 |
| 3 | firmware | `0x0050000` | 33,226,752 |

The first three partitions are marked read-only in the device tree.
MTD 4 (kernel, 1,693,506 bytes) and MTD 5 (rootfs, 31,533,246 bytes)
subdivide MTD 3. The SquashFS starts at byte 1,693,506 relative to the
firmware export. Both uImage header and payload CRCs verified. These
checks establish internal consistency only.

### Board support to verify

The stock device tree enables two GPIO-backed SPI buses and defines
WLAN, WAN, system, link and LoRa RX/TX LEDs. It also models LoRa and
4G reset outputs under `gpio-leds`. Check the SPI bus numbering, reset
polarity and timing on the actual board. The exact concentrator model remains
unverified.

The bootloader partition contains a U-Boot 1.1.3 version string dated
2020-05-23 and menu text for TFTP loading into SDRAM. Menu text alone
cannot confirm an accessible console, RAM load limits or successful
recovery. The partition map has one firmware slot.

The [868 LG12 manual](https://www.cdebyte.com/pdf-down.aspx?id=2173)
and [915 LG12 manual](https://www.cdebyte.com/pdf-down.aspx?id=2174)
list connector 5 as a USB debugging interface and button 6 as a factory
settings reset (PDF page 9). Neither manual confirms access to the boot
console over USB or a way to recover an unbootable image with the button.
See the [stock validation result](BUILD.md#stock-upgrade-validation) and
[hardware acceptance checks](BUILD.md#hardware-acceptance).

## RC1 observations

On the booted gateway, the operator confirmed that Linux registered
`phy0`, configured `radio0` for 2.4 GHz and completed MT7628 Wi-Fi
firmware initialization. The kernel also reported the firmware partition
from `0x50000` to `0x2000000`. A [Wi-Fi client](README.md#join-a-wi-fi-network)
on the test unit associated, obtained a DHCP lease and accepted SSH.
Live checks confirmed OpenWrt 25.12.6, Linux 6.12.112, board ID
`ebyte,e890` and a writable JFFS2 overlay. The wireless client and AP
configuration persisted across a subsequent boot. Recovery remains untested.

The test unit exposes only one Wi-Fi PHY. `iw phy phy0 info` lists only
2.4 GHz channels and the driver is `mt76_wmac`. The stock device tree
enables the integrated WLAN controller and disables PCIe. [MediaTek's
MT7628 specifications](https://www.mediatek.com/products/home-networking/mt7628k-n-a)
list 2.4 GHz 802.11n and describe a separate chipset for dual-band designs.
No 5 GHz radio was detected on this unit.

With a locally configured access point and the Wi-Fi uplink running
together, both interfaces used the same channel. Initially the AP and
Ethernet shared a bridge despite having separate DHCP pools. After moving
the AP to its own bridge, hostapd reported it enabled and the kernel
reported its port forwarding. A temporary virtual Ethernet client on
that bridge obtained an IPv4 lease with the expected subnet mask, router
and DNS server. DNS and Internet reachability were checked from the
gateway. A [wireless client test](README.md#check-an-existing-wi-fi-access-point)
is still needed to verify association and Internet forwarding over the air.

After an upstream disconnect, the AP bridge port went down and returned
when the station reconnected. On this unit both interfaces operated at
40 MHz despite the HT20 setting. Restricting the station alone left the
AP at 40 MHz because the upstream router advertised a secondary channel.
The [Wi-Fi patch](board/wifi-ht20.patch) applies HT20 to the station and
ignores that secondary channel for a 20 MHz AP on 2.4 GHz. After restarting
the Wi-Fi services, both interfaces reported 20 MHz. An enabled AP and
an advancing driver beacon queue cannot establish reception by a phone.

Linux registered `spi1.0` under `spi-aux` and `spi2.0` under `spi-lora`.
The `spidev` module was loaded, but neither peripheral had a bound driver
or a character device. The RC1 device tree uses `linux,spidev`, which
is absent from the 6.12.112 driver's device tree match table. On RC1 the new
[init service](package/e890-radio/files/e890-spi) created both character
devices via driver override after an explicit unbind. A second start
succeeded. Both device nodes were present after a subsequent boot.

The stock reset script pulses bank 0 line 11 high for 50 ms, then low for
50 ms. The stock configuration suggests two SX1250 radios. The Semtech HAL
read revision zero from the expected concentrator port before and after
reset. Both GPIO buses returned all zeros on common register reads, also
with manually clocked transfers. The pad selection test below resolved the
zero revision on SPI2.

LuCI was added to the running RC1 system after boot. Wired and wireless
HTTPS served the login form. A browser test over Wi-Fi reached the overview
and menus with Ridge at desktop and phone widths. The original RC1 images
omit LuCI.

After the uplink received a different DHCP address, SSH still worked but
uhttpd was listening on the previous address. Updating just the wireless
HTTPS listener restored access. A test using temporary UCI files on the
gateway verified that the updated hotplug script follows a changed lease
and preserves other listeners. No live lease change was forced.

The SPI NOR driver warned about unexpected reset recovery when entering
four-byte address mode. RC1 declares `broken-flash-reset`. Verify flash
reset wiring and bootloader handling before changing that property.

## LoRa pad selection and live tests

The [MT7628 guide](https://widora.cn/_media/zh/mt7628_datasheet_full.pdf#page=115)
describes a second pad selector in AGPIO_CFG. GPIO14 through GPIO17 share
Ethernet PHY1 pads. The RC1 GPIO mux was set correctly while the pads were
still analog. Enabling digital mode for PHY1 through PHY4 together left
PHY0 unchanged and made the concentrator respond on SPI2. These pins can
no longer serve as four additional Ethernet ports. Check the wired jack on
each board revision. Ethernet had no active cable during this test.

On the test unit a [compatibility module](compat/rc1/) applied just this
change to the running RC1 kernel. RC3 uses the OpenWrt pinctrl property
`ephy-digital` in the device tree instead. The module is excluded from
the build. Its startup helper checks the kernel, board, pad state and
inactive switch ports. The module was loaded after a subsequent boot.

The silicon revision read `0x10`. The model byte read `0x13` initially
and `0x00` after initialization, so the precise SX130x variant remains
uncertain. The Semtech HAL initialized two SX1250 chains and the hardware
counter advanced 200,427 microseconds during a 200 ms check. The EU868
eight-channel receiver ran and reported live statistics. A phone-width
browser test exercised probe, stop and start on the unit. A known LoRa
transmitter and a real network server are still needed for end-to-end
verification.

After that boot, three probes on revision `0x10` returned a model byte of
`0x22`, which stopped the original receiver before initialization. A
receive-only initialization test read `0x00` once the radio clock was
running. The updated receiver accepts `0x13` and `0x22` only before
initialization on this revision. It checks the model again after HAL
startup, then verifies channel tuning and clock progression. The updated
service started on the running RC1 system with message history enabled.
Phone and desktop browser tests reached the empty message list. A fresh
boot with the updated service remains untested.

With the post-RC4 diagnostics on the running RC1 unit, the multi-SF modem,
channel enables, clocks and spreading factor mask matched the eight-channel
EU868 plan. Over 40 minutes the raw signal readings varied on both radio
chains and the sync error counter increased. The chip reported no good
packets and the HAL returned no frames. A known uplink was unavailable, so
this observation cannot distinguish a quiet band from a reception problem.

The RC5 receiver on the same RC1 unit read back the expected channel
offsets, radio assignments and sync peaks, including IF8 at 868.3 MHz
with SF7 and 250 kHz bandwidth. The standalone two-minute FIFO check
returned four sync failure records without a parser error. A preliminary
test also returned sync failures. This confirms that the host can read
event records from the chip. Neither test demonstrated a valid uplink.

A temporary receive-only test sampled the raw channel RSSI registers
across the eight EU868 multi-SF channels. Moving the radio centers by
200 kHz in either direction while compensating the IF offsets changed
the pattern of readings at the same nominal channel frequencies. Those
values alone cannot establish channel occupancy. No packet was decoded
during the comparison. The receiver returned to its original plan.

In a subsequent run of about 24 hours on the original EU868 plan, the
RC5 receiver on RC1 fetched 98 frames. Of these, 89 passed the payload
CRC, five failed it and four carried no CRC. Every 125 kHz channel had
at least one CRC-valid frame. The separate 250 kHz receiver counted zero.
This confirms live 125 kHz reception. The test did not identify a known
transmitter, measure packet loss or verify server forwarding or downlinks.

## Optional running-system inventory

Record the model suffix and revision from the label without photographing
or copying unique identifiers into this repository. From a machine with
LAN access, verify the SSH host key against a trusted record and run the
following from the repository root. Enter credentials at the SSH prompt.

```sh
(
    umask 077
    report=$(mktemp /tmp/e890-inventory.XXXXXXXX) || exit 1
    ssh -T root@192.168.30.145 'sh -s' < scripts/inventory.sh > "$report" ||
        { rm -f "$report"; exit 1; }
    printf 'Private inventory saved to %s\n' "$report"
)
```

The [inventory script](scripts/inventory.sh) reads selected system files
without installing software or changing settings. Keep the report private.
Review it locally and add only verified, non-identifying findings here.
Missing fields mean the script could not establish a value.

## From inventory to a source build

1. Match the board to an [upstream OpenWrt](https://github.com/openwrt/openwrt)
   target and device profile. Confirm the device tree, partition boundaries
   and image format. MTD partitions may overlap, so their sizes alone cannot
   establish flash capacity.
2. Pin source and feed revisions, save a minimal configuration diff and
   build the toolchain, kernel and root filesystem from a clean tree.
   Document any required binary components and verify image size limits.
3. Verify recovery and privately preserve factory data before testing an
   image. Check boot, Ethernet, Wi-Fi and gateway hardware on the baseline.
4. Evaluate optional features such as local radio statistics and a gateway
   health page after the baseline works.
