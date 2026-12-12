# Ebyte E890 OpenWrt

This project aims to document the stock gateway, build a minimal OpenWrt
firmware and Linux kernel from source, then add optional gateway features.
The experimental E890 LG12 32 MiB profile targets OpenWrt 25.12.6.
One E890 gateway booted RC1 and reported OpenWrt 25.12.6. Radio operation,
persistence and recovery still need testing. Do not install it from
the stock web interface.

See the [build and test guide](BUILD.md) and
[GitHub prereleases](https://github.com/denysvitali/ebyte-e890-openwrt/releases).

See [DEVICE.md](DEVICE.md) for the inventory procedure and current evidence.
Read [AGENTS.md](AGENTS.md) before contributing.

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
