# Working on Ebyte E890 OpenWrt

## Project goals

1. Document the stock device in [DEVICE.md](DEVICE.md). Distinguish direct
   observations from published specifications and open questions. Tie each
   observation to the exact model and board revision when known.
2. Build a minimal upstream OpenWrt image, including the Linux kernel, from
   source. Keep any required board support changes small and documented.
3. Add optional features one at a time. Keep the baseline build available for
   comparison and record how to test each feature.

## Device work

- Start with read-only inspection. Record the board identity, SoC, RAM, flash
  layout, bootloader, kernel, firmware version and peripheral support where
  known. Leave unknowns explicit. A similar model name alone cannot establish
  image compatibility.
- Keep changes to a running device within the scope the user authorized.
  Before flashing, verify the partition boundaries, image format and
  size limits, preserve device-specific data privately and confirm a recovery
  procedure for that board.

## Source builds

- Pin the OpenWrt and feed revisions. Record the target, subtarget, device
  profile, configuration diff, patches and build commands. Identify any
  components that still require prebuilt binaries.
- Verify the build from a clean checkout. Record the image sizes, checksums
  and test results. Keep build success distinct from successful boot, working
  networking, persistent settings and recovery on hardware.

## Public repository

- Treat every commit, branch, message and attached artifact as public. Keep
  raw device output, backups, flash dumps, network captures, local settings,
  secrets and unique device identifiers outside the worktree. Publish only
  reviewed summaries and synthetic examples.
- On a new clone, follow the [mise setup](README.md#contributor-setup). Run
  `mise run scan-staged` before committing and `mise run scan-history` before
  pushing.
- Stage specific paths. Inspect `git status --short`, `git diff --cached` and
  `git diff --cached --check`. Review new files and metadata manually, even
  when Gitleaks passes. Leave anything questionable out.
- Run the relevant checks, commit the reviewed changes and push to the
  configured upstream. Verify the push. If a check fails, resolve it before
  publishing. Never bypass secret checks or force-push to hide a disclosure.
