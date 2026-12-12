# Ebyte E890 gateway

## Identification

The project device is identified as an Ebyte E890. Its full model suffix,
board revision and installed firmware have yet to be verified on hardware.

Ebyte describes the [E890 family](https://www.cdebyte.com/news/1323) as
eight-channel LoRaWAN gateways. The [manufacturer's manual index](https://www.cdebyte.com/Resources-Download)
lists E890-470LG12, E890-868LG12 and E890-915LG12 separately. Match the
label to the correct manual before using its specifications.

## First inspection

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
Review it locally and transfer only verified, non-identifying facts into
the table. Missing fields mean the script could not establish a value.

| Item | Device observation | How to verify |
| --- | --- | --- |
| Model and revision | Unknown | Compare label, board name and device tree |
| Host SoC and memory | Unknown | Check CPU model and usable RAM against board specifications |
| Firmware and kernel | Unknown | Compare release fields and running kernel version |
| Flash layout | Unknown | Check MTD names, sizes, erase sizes and offsets against the board description |
| Bootloader and recovery | Unknown | Verify board-specific documentation and boot messages privately |
| Gateway peripherals | Unknown | Identify the concentrator, bus, reset lines and network interfaces |
| Stock software | Unknown | Compare installed package versions and enabled startup entries |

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
