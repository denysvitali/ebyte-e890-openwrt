# Ebyte E890 OpenWrt

This project aims to document the stock gateway, build a minimal OpenWrt
firmware and Linux kernel from source, then add optional gateway features.
The experimental E890 LG12 32 MiB profile targets OpenWrt 25.12.6.
One E890 gateway booted RC1 and passed Wi-Fi client, DHCP and SSH tests.
[RC2](https://github.com/denysvitali/ebyte-e890-openwrt/releases/tag/e890-v0.1.0-rc2)
adds LuCI and SPI diagnostics. It passed the RC1 upgrade validator in
test mode. [RC3](https://github.com/denysvitali/ebyte-e890-openwrt/releases/tag/e890-v0.1.0-rc3)
adds a mobile dashboard and a LoRa receiver with optional
Semtech UDP uplinks. [RC4](https://github.com/denysvitali/ebyte-e890-openwrt/releases/tag/e890-v0.1.0-rc4)
adds experimental scheduled EU868 downlinks, disabled by default.
[RC5](https://github.com/denysvitali/ebyte-e890-openwrt/releases/tag/e890-v0.1.0-rc5)
adds receiver diagnostics and an EU868 SF7/250 kHz channel. On a running
RC1 unit, the RC5 receiver [decoded 89 CRC-valid frames](DEVICE.md#lora-pad-selection-and-live-tests)
across all eight 125 kHz channels. Reception at 250 kHz and a controlled
uplink from a known node remain unverified. RC5 boot, persistent settings
and recovery require separate tests. Do not install these images from the
stock web interface.

See the [build and test guide](BUILD.md) and
[GitHub prereleases](https://github.com/denysvitali/ebyte-e890-openwrt/releases).

See [DEVICE.md](DEVICE.md) for the inventory procedure and current evidence.
Read [AGENTS.md](AGENTS.md) before contributing.

## LoRa on RC3 and later

Open **LoRa** in LuCI. On phones the bottom bar links directly to Overview,
LoRa and Wi-Fi. **More** opens the other LuCI pages. On the overview, tap a
device section to expand the underlying LuCI status tables.

1. With the receiver stopped, choose **Check radio** to read the silicon
   revision and model byte. Confirm the installed module band separately.
2. Select the correct region, sub-band where available and public or private
   sync word. **Start receiver** saves this plan and enables it at boot.
   **Stop receiver** disables startup and allows plan changes.
3. Watch channel counts, CRC results, RSSI, SNR, spreading factors and the
   last 15 minutes of activity. The histogram uses one-minute buckets
   including the current partial minute. Counters reset at receiver start.
4. To send uplinks, open **Network server**. Enter your server, UDP port,
   registered 16-digit hexadecimal gateway EUI, CRC filter and status interval.
   Enable forwarding, save, then stop and start the receiver. Stop the receiver
   first to end active forwarding immediately.

The receiver, message history and forwarding default to off. With history
off, the receiver keeps aggregate statistics and recent radio measurements
in RAM. Enabled forwarding sends packet data and metadata over
unencrypted Semtech UDP. Use a trusted path. No network server is preset.

RC3 supports uplinks only. In RC4, **Network server** also shows downlink
requests, rejections and observed transmissions. The transmit control stays
locked without a local power profile. No calibration or server is supplied.
The downlink path has only been tested with a simulated radio. See
[radio coverage and tests](BUILD.md#radio-support) and
[downlink limits](BUILD.md#experimental-eu868-downlinks).

### Message history

Builds after RC5 include **LoRa → Messages**. On **Receiver**, stop
listening, select **Keep message history**, then start the receiver.
The choice persists across boots. Frames stay in RAM and are cleared on
normal stop, restart or reboot. Enabling history cannot recover earlier
packets. Use this only for traffic you have permission to inspect.

Open **Messages** with management access. The newest page refreshes as
packets arrive. Use **Older** and **Newer** to browse the latest 128
frames. Tap a row to see raw hex, Base64, UTF-8, radio measurements and
the CRC result. Times use the gateway clock and the browser's time zone.
Invalid text is flagged and control characters are escaped. A failed CRC
means the bytes may be corrupt.

For frames that resemble [LoRaWAN](https://lora-alliance.org/wp-content/uploads/2020/11/lorawan1.0.3.pdf),
the viewer separates the device address, frame control flags, low 16 bits
of the counter, option bytes, port, ciphertext and message integrity code
(MIC). Addresses and counters appear in numeric order. Payload and MIC
bytes stay in transmission order. A confirmed uplink requests an
acknowledgment. The ACK flag acknowledges an earlier message.

The layout is a hint. The viewer does not verify the MIC or decrypt the
payload. Use your application server and device codec to interpret
encrypted sensor readings. The UTF-8 field covers the entire radio frame.
Invalid UTF-8 is normal for binary traffic, even with a valid radio CRC.

### Checking reception

**Listening** means the receiver is running. A quiet dashboard alone cannot
establish whether reception works. From RC5 on, open **LoRa →
Receiver → Packet activity → Receiver diagnostics**. The service samples the
modem and both radio chains every two seconds. See the
[diagnostic fields](BUILD.md#receiver-diagnostics).

Check the physical band label and LoRa antenna connection. Use a known
node on the same plan and sync word. For example, compare an EU868 public
LoRaWAN uplink on 868.1 MHz, SF7, 125 kHz against the **Valid** counter
and that channel's packet count at the same time. Forwarding is unnecessary
for this test. A network server is needed to confirm end-to-end delivery.

In the EU868 plan, 868.3 MHz appears twice. The eight multi-SF channels
use 125 kHz. An additional SF7 receiver on the same frequency supports
250 kHz uplinks (DR6). Each row has its own counters. See the
[standalone receive test](BUILD.md#receiver-diagnostics) for a way to
check the packet buffer without a network server.

## LuCI on RC2 and later

On an isolated Ethernet connection, open [LuCI](https://192.168.1.1/).
The gateway generates a self-signed certificate. Verify it over the trusted
link and set a unique root password before connecting to a shared network.
Ridge follows the browser's light or dark preference. To switch back, use
**System → System → Language and Style → Design** and select Bootstrap.
Ridge uses local artwork and the installed Bootstrap templates.

The default web listeners are limited to LAN and loopback. To enable
HTTPS over Wi-Fi after completing the client setup below, run this
from the wired workstation.

```sh
ssh -T root@192.168.1.1 'sh -s' < scripts/wifi-https.sh
```

The helper adds a listener on the current lease and copies the SSH source
restriction into a separate IPv4 rule for TCP 443. A hotplug script tracks
the listener it added. On uplink startup or a DHCP address change, it moves
that listener to the new address and restarts uhttpd. Plain HTTP stays off
Wi-Fi. A DHCP reservation is handy for keeping the same bookmark.

If SSH works but HTTPS fails after a lease change, compare the address
from `ifstatus wwan` with `uci get uhttpd.main.listen_https`. Older helpers
kept the original address. The new hook skips pending uhttpd edits and
leaves manually configured listeners alone. If your trusted management
source changes, review both firewall rules over Ethernet.

## Join a Wi-Fi network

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

## Check an existing Wi-Fi access point

The client helper above does not create an access point. If you also
configure an AP in LuCI, both interfaces share one 2.4 GHz channel. For a
separate client subnet, use a dedicated bridge with its own DHCP pool and
firewall zone. Check the running bridge membership after applying changes.

If the AP is missing from a phone's Wi-Fi list, check both 2.4 GHz
antenna connections, `WIFI-M` and `WIFI-D`. The
[connector table](DEVICE.md#antenna-connectors) lists a separate LoRa
connector. Confirm visibility from a nearby device
even when the gateway reports the AP enabled.

Run this read-only check over the management connection. It assumes one
bridged AP and the default OpenWrt IPv4 lease file. Substitute the current
gateway address.

```sh
ssh -T root@192.168.30.145 'sh -s' < scripts/check-ap.sh
```

Compare both channel widths and the uplink signal. Channel utilization
measures busy airtime over five seconds. It cannot identify the source
of interference. Some drivers omit the noise floor. When the upstream
connection drops, OpenWrt can pause the AP while looking for the uplink.
Choose the channel on the upstream router when using one shared radio.

Run the check again with a phone connected. A matching lease means the gateway
has an unexpired lease for an authorized station. A static address or
external DHCP server can leave this count at zero. For an Internet access
test, disable mobile data on the phone and open a fresh HTTPS page.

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
