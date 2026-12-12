# Ebyte E890 OpenWrt

This project aims to document the stock gateway, build a minimal OpenWrt
firmware and Linux kernel from source, then add optional gateway features.
The experimental E890 LG12 32 MiB profile targets OpenWrt 25.12.6.
One E890 gateway booted RC1 and passed Wi-Fi client, DHCP and SSH tests.
[RC2](https://github.com/denysvitali/ebyte-e890-openwrt/releases/tag/e890-v0.1.0-rc2)
adds LuCI and SPI diagnostics. It passed the RC1 upgrade validator in
test mode. RC2 boot, LoRa operation, persistence and recovery still need
testing. Do not install these images from the stock web interface.

See the [build and test guide](BUILD.md) and
[GitHub prereleases](https://github.com/denysvitali/ebyte-e890-openwrt/releases).

See [DEVICE.md](DEVICE.md) for the inventory procedure and current evidence.
Read [AGENTS.md](AGENTS.md) before contributing.

## LuCI on RC2

On an isolated Ethernet connection, open [LuCI](https://192.168.1.1/).
The gateway generates a self-signed certificate. Verify it over the trusted
link and set a unique root password before connecting to a shared network.
Ridge follows the browser's light or dark preference. To switch back, use
**System → System → Language and Style → Design** and select Bootstrap.
Ridge uses local artwork and the installed Bootstrap templates.

The default web listeners are limited to LAN and loopback. To enable
HTTPS over Wi-Fi after completing the client setup below, reserve the
current DHCP address upstream and run this from the wired workstation.

```sh
ssh -T root@192.168.1.1 'sh -s' < scripts/wifi-https.sh
```

The helper adds a listener on the current lease and copies the SSH source
restriction into a separate IPv4 rule for TCP 443. It restarts uhttpd when
the wireless uplink comes up. If the lease or trusted source changes, update
the listener and firewall rule on the wired LAN. Plain HTTP stays off Wi-Fi.

## Join a Wi-Fi network on RC1 or RC2

The gateway acts as a **Wi-Fi client**. Use the exact SSID and password
of an existing 2.4 GHz network reachable from your management computer.
The gateway does not broadcast a new network.

From a workstation with the gateway connected directly by Ethernet,
run this in a local checkout. Keep the cable connected throughout.

```sh
ssh -t root@192.168.1.1 "$(cat scripts/wifi-client.sh)"
```

The [interactive helper](scripts/wifi-client.sh) expects the default LAN and radio settings.
It prompts for a root password if one is missing, the local country code,
a 2.4 GHz SSID, WPA2 or WPA3 Personal, a trusted SSH source and a hidden
Wi-Fi passphrase. Use WPA2 for a mixed WPA2/WPA3 access point. Enter
credentials only at the prompts. OpenWrt stores the Wi-Fi key on the gateway.

Use the IPv4 source address the gateway will see for SSH, accounting for
any NAT. A single address is preferable. Only use a CIDR if you trust all
hosts in it. The upstream subnet must differ from the wired LAN.
The helper leaves Ethernet and its SSH listener in place. It adds a DHCP
client and a separate firewall zone with no forwarding. The Wi-Fi SSH
listener accepts connections from the selected source through that zone.

To check visibility before setup or after rollback, run
`ssh -t root@192.168.1.1 "$(cat scripts/check-radio.sh)"`. On an idle
radio this briefly creates a managed interface, checks the requested SSID
without displaying network names, then removes the interface. Hidden
networks may be absent from scan results. An empty `iw dev` after rollback
is expected because it lists local interfaces.

The helper prints the DHCP address on success. Test SSH from the allowed
network before unplugging Ethernet. If the lease times out, the helper
attempts to restore the four network configuration files. A root password
set during setup remains in effect. Hardware association and firewall
behavior require live verification.

## Contributor setup

Inspect `mise.toml` and `.githooks/pre-commit`, then run these commands
from the repository root with [mise](https://mise.jdx.dev/) installed.

```sh
mise trust
mise install
mise run setup
mise run scan-history
```

Setup sets this clone's Git hooks directory to `.githooks`. The pre-commit
hook runs `mise run scan-staged` using Gitleaks. Review the entire staged
diff yourself too. Private identifiers and simple passwords can pass a scan.
