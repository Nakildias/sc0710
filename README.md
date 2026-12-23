# Linux driver for Elgato SC0710 capture cards

[![Kernel Compatibility](https://img.shields.io/badge/Kernel-6.12%20--%207.0%2B-blueviolet)](https://github.com/Nakildias/sc0710)
[![AUR version](https://img.shields.io/aur/version/sc0710-dkms-git?logo=arch-linux)](https://aur.archlinux.org/packages/sc0710-dkms-git)
[![Status](https://img.shields.io/badge/Status-Maintained-success)](#)
[![GitHub last commit](https://img.shields.io/github/last-commit/Nakildias/sc0710)](https://github.com/Nakildias/sc0710/commits/main)

[![License: GPL v2](https://img.shields.io/badge/License-GPL%20v2-blue.svg)](https://github.com/Nakildias/sc0710/blob/main/LICENSE)
[![GitHub stars](https://img.shields.io/github/stars/Nakildias/sc0710?style=flat)](https://github.com/Nakildias/sc0710/stargazers)
[![GitHub issues](https://img.shields.io/github/issues/Nakildias/sc0710)](https://github.com/Nakildias/sc0710/issues)

High-performance, multi-client Linux driver for the Elgato 4K60 Pro MK.2, 4K Pro, and Cam Link Pro PCIe capture cards. Engineered for stability on modern kernels (6.12 through 7.0+).

*For older kernels, use the original [stoth68000/sc0710](https://github.com/stoth68000/sc0710) repository (MK.2 only).*

## Supported cards

| Card | Subsystem ID | Notes |
|------|-------------|-------|
| **Elgato 4K60 Pro MK.2** | `1cfa:000e` | Plug-and-play after driver load. No FPGA firmware step. |
| **Elgato 4K Pro** | `1cfa:0012` | Requires **ECP5 FPGA firmware** programming on every **cold boot**. Handled automatically by the installer and the AUR package; manual `insmod` builds need extra steps (see below). |
| **Elgato Cam Link Pro** | `1cfa:0011` | Experimental. Four HDMI inputs captured at once, each at its source's native size (4K NV12, 1080p YUYV); 3x 4K30 + 1x 1080p60 tested live together at full rate. Hot-plug recovery and cold-boot firmware loading tested on attached hardware. |

All three cards share the same `12ab:0710` PCI device ID but use different board profiles in the driver.

### Elgato 4K60 Pro MK.1

The first-generation **4K60 Pro MK.1** (`12ab:0371`, four YUAN MZ0380 chips behind a PCIe switch) is a
completely different design and has its own driver: **[mz0380](https://github.com/Nakildias/mz0380)**.
You don't need to pick the right one yourself: **the install command of either repository installs the
driver your card needs** (see [Automatic installation](#automatic-installation-recommended)).

| Card | PCI ID | Driver |
|------|--------|--------|
| Elgato 4K60 Pro MK.2 / 4K Pro / Cam Link Pro | `12ab:0710` | **sc0710** (this repository) |
| Elgato 4K60 Pro MK.1 | `12ab:0371` | [mz0380](https://github.com/Nakildias/mz0380) |

## Kernel compatibility

| Distribution | Status | Notes |
|--------------|--------|-------|
| **Arch Linux** | Stable | DKMS via AUR (`sc0710-dkms-git`) or manual build. Includes `sc0710-cli` and ECP5 firmware helpers (see below). |
| **Fedora / RHEL** | Stable | DKMS via the automatic installer. |
| **Debian / Ubuntu** | Stable | **Warning:** distro OBS packages may crash; prefer Flatpak OBS. |
| **Fedora Atomic** (Bazzite, Bluefin, Aurora, Silverblue) | Stable | Boot-time build service at `/var/lib/sc0710`. No DKMS. ECP5 firmware support included. |
| **NixOS** | Supported | Flake module builds the driver and installs `sc0710-cli`; ECP5 cards need a one-time `extract-firmware.sh` run (see below). |

Tested on kernel **6.12 through 7.0+**. Newer kernels may work but are not guaranteed until tested.

## Installation

### Automatic installation (recommended)

Unified installer — auto-detects atomic vs standard distros. Supported on Arch, Debian/Ubuntu, Fedora, and Fedora Atomic (Bazzite, Silverblue, Bluefin, Aurora).

```bash
sudo bash -c "$(curl -fsSL https://raw.githubusercontent.com/Nakildias/sc0710/main/scripts/install-sc0710.sh)"
```

**Works for both drivers.** The installer checks which card is in the machine first:

| Card found | What happens |
|------------|--------------|
| MK.2 / 4K Pro / Cam Link Pro | Installs sc0710 |
| 4K60 Pro MK.1 | Hands over to the [mz0380](https://github.com/Nakildias/mz0380) installer |
| Both | Installs sc0710, then mz0380 |
| None (card not installed yet) | Installs sc0710; add `--driver mz0380` (or `--driver both`) to choose |

To pass the option through the one-liner:

```bash
sudo bash -c "$(curl -fsSL https://raw.githubusercontent.com/Nakildias/sc0710/main/scripts/install-sc0710.sh)" _ --driver mz0380
```

The mz0380 repository's install command behaves the same way. The AUR packages are per driver
(`sc0710-dkms-git`, `mz0380-dkms-git`); the sc0710 package prints a note if it finds an MK.1.

**Standard distros** get DKMS (optional) or a manual module build, `sc0710-cli`, and boot-time module loading via `modules-load.d`.

**Atomic distros** get:
- Driver source at `/var/lib/sc0710/` (persists across `rpm-ostree` updates)
- `sc0710-build.service` — rebuilds and loads the module on each boot
- `sc0710-cli` with atomic-specific commands (`--rebuild`, etc.)

**4K Pro and Cam Link Pro** additionally need their card-specific volatile ECP5 firmware. `extract-firmware.sh` obtains it from the matching official Elgato Windows driver and verifies pinned checksums for both the installer and extracted firmware. Downloads always require consent.

### ECP5 firmware (4K Pro and Cam Link Pro)

These cards have a Lattice ECP5 FPGA whose configuration is **volatile** and is lost after full power-off. The driver uploads the matching firmware during probe and refuses to bind if the file is missing or the upload fails. It never writes these runtime files to the card's persistent flash.

**If the card didn't bind:**

```bash
sudo dmesg | grep sc0710              # shows why the probe failed
sudo bash scripts/extract-firmware.sh # if the firmware file is missing
sudo sc0710-cli --restart
```

### Arch Linux (AUR)

```bash
yay -S sc0710-dkms-git
```

The AUR package installs:

- **DKMS kernel module** — rebuilds automatically on kernel updates
- **`sc0710-cli`** at `/usr/bin/sc0710-cli` — same management tool as the automatic installer
- **ECP5 firmware helpers** under `/usr/lib/sc0710/` (`extract-firmware.sh`, `sc0710-firmware-lib.sh`)

**MK.2 users** can load with `sudo modprobe sc0710` (or enable `/etc/modules-load.d/sc0710.conf` for boot load) and manage the driver with `sc0710-cli`.

**4K Pro and Cam Link Pro users**: when either card is present at install or upgrade time, the package hook:

1. Extracts the matching firmware if the official Elgato installer is already on disk. The package hook never downloads because pacman runs it non-interactively. Run `sudo bash /usr/lib/sc0710/extract-firmware.sh` in a terminal to approve a download.
2. Configures boot module loading via `modules-load.d` and `modprobe.d` softdeps
3. Loads the driver (which programs the ECP5 during its probe)

After a **cold boot**, the driver programs the ECP5 when the module loads — no services involved. If the card didn't bind (no `/dev/video*`):

```bash
sudo dmesg | grep sc0710
sudo sc0710-cli --restart
```

If the card was added **after** the AUR install, extract the firmware manually:

```bash
sudo /usr/lib/sc0710/extract-firmware.sh
sudo sc0710-cli --restart
```

**Removing the AUR package** — firmware files under `/lib/firmware/sc0710/` are not removed by `yay -R`; use `sc0710-cli --remove` for a full cleanup.

**Upgrading from an older package version** — old versions created `sc0710-firmware.service`/`sc0710-firmware-verify.service` outside the package (the driver programs the ECP5 itself now, so they no longer exist). The package upgrade removes those leftovers automatically; the [removal check script](#verify-complete-removal) flags any stragglers.

Cam Link Pro support was developed and tested on attached hardware. Reports from other machines and multi-input setups are welcome through `sc0710-cli --dump`.

### NixOS (flakes)

Add `github:Nakildias/sc0710` as a flake input and import `sc0710.nixosModules.default`:

```nix
{
  inputs = {
    # ...
    sc0710.url = "github:Nakildias/sc0710";
  };

  outputs = { self, nixpkgs, sc0710 }: {
    nixosConfigurations.<your-hostname> = nixpkgs.lib.nixosSystem {
      modules = [
        # ...
        sc0710.nixosModules.default
      ];
    };
  };
}
```

Host configuration:

```nix
#  kernel module + sc0710-cli (CLI is enabled by default)
hardware.sc0710.enable = true;

# Optional: pin a specific kernel. The driver builds against it automatically.
# boot.kernelPackages = pkgs.linuxPackages_6_19;

# Optional: override the driver package (defaults to driver.nix built against boot.kernelPackages).
# hardware.sc0710.package = config.boot.kernelPackages.callPackage ./my-sc0710-driver.nix { };

# Optional: override the CLI package (defaults to cli.nix).
# hardware.sc0710.cli.package = pkgs.callPackage ./my-sc0710-cli.nix { };

# Optional: install only the kernel module, without the sc0710-cli helper.
# hardware.sc0710.cli.enable = false;
```

**Note:** The NixOS module builds the driver and installs `sc0710-cli`. **4K Pro and Cam Link Pro users on NixOS** additionally run `scripts/extract-firmware.sh` once as root from a repo checkout. It installs the matching ECP5 firmware to `/lib/firmware/sc0710`, which the kernel firmware loader reads directly. MK.2 capture works without a firmware file. The driver programs the FPGA at every module load and refuses to bind if it cannot, so no boot service is needed.

### Manual compilation

For development or unsupported distros.

1. **Install dependencies**
   - **Arch:** `sudo pacman -S base-devel linux-headers git`
   - **Debian/Ubuntu:** `sudo apt install build-essential linux-headers-$(uname -r) git`
   - **Fedora/RHEL:** `sudo dnf install kernel-modules-$(uname -r) kernel-devel kernel-headers gcc make git`

2. **Build and load**
   ```bash
   git clone https://github.com/Nakildias/sc0710
   cd sc0710
   make
   sudo insmod build/sc0710.ko
   ```

3. **4K Pro and Cam Link Pro only**: `insmod` alone is not enough on cold boot. You also need:
   - The matching firmware in `/lib/firmware/sc0710/` (extract with `scripts/extract-firmware.sh`)
   - Reload the module after cold boot so the driver can program the ECP5, or use the automatic installer

## Driver management (`sc0710-cli`)

Installed by the automatic installer, the AUR package, and the NixOS module. Provides real-time control on both atomic and standard distros.

Also available as **`capture-card-cli`** (and the GUI as **`capture-card-gui`**). These generic names
are shared with the [mz0380](https://github.com/Nakildias/mz0380) driver tools: each installer creates
them only if they are free or already point to its own driver, and never replaces the other driver's.
On a machine with both drivers, use `sc0710-cli` / `mz0380-cli` directly.

| Command | Alias | Description |
|---------|-------|-------------|
| `--status` | `-s` | Module state, card info, signal format, ECP5 status, DKMS or build service status |
| `--load` | `-l` | Load the module and verify ECP5 programming when required |
| `--unload` | `-u` | Unload the module (PCI unbind; PipeWire keeps running). If an app still holds the card, it is listed and the card stays usable |
| `--restart` | | Full reload. On ECP5 cards, runs firmware programming with retries |
| `--debug` | `-d` | Toggle verbose `dmesg` logging |
| `--image-toggle` | `-it` | Toggle No Signal images vs colorbars |
| `--procedural-timings` | `-pt` | Cycle timing mode: merge → procedural-only → static-only |
| `--keep-audio-alive` | `-kaa` | Toggle always-on audio capture (off by default). See below |
| `--update` | `-U` | Pull latest source, rebuild, reload, and reprogram ECP5 firmware when required |
| `--rebuild` | | *(Atomic only)* Force rebuild the module for the running kernel |
| `--dump` | | Save a debug report to the Desktop (`dump-DD-MM-YYYY.txt`) for GitHub issues |
| `--remove` | `-r`, `-R` | Uninstall driver, CLI, services, config files, and ECP5 firmware |
| `--version` | `-v` | Show installed driver version |
| `--help` | `-h` | Show all options |

After `sc0710-cli --remove`, verify everything is gone:

```bash
bash -c "$(curl -fsSL https://raw.githubusercontent.com/Nakildias/sc0710/main/scripts/check-sc0710-removal.sh)"
```

### Verify complete removal

Same command as above. It checks the module, DKMS, CLI, systemd units, config files, logs, and ECP5 firmware. No clone or sudo required. Exits `0` when fully clean.

## Features

* **Multi-client support** — multiple apps (e.g. OBS + Discord) can open the device simultaneously
* **DKMS integration** — automatic rebuilds on kernel updates (standard distros)
* **Atomic / immutable support** — boot-time rebuild via `sc0710-build.service` (Bazzite, Silverblue, etc.)
* **ECP5 auto-programming**: card-specific firmware extraction at install time; the driver programs the FPGA at load and refuses to bind if it cannot
* **Cam Link Pro four-input capture**: four V4L2 video nodes and four ALSA inputs, demuxed in software from the single DMA stream that carries all four HDMI inputs; each node runs at its source's native size, so mixed 4K and 1080p sources capture together at full rate
* **Status images** — storage-efficient No Signal / No Device screens
* **Connection sensing** — distinguishes unplugged cables from signal loss (not 100% reliable)
* **Video formats** — 4K60, 1440p144, 1080p240. **EDID Source control (Internal/Display/Merged) on both cards** via the `EDID Source` V4L2 control (`v4l2-ctl --set-ctrl=edid_source=N`). **Custom EDID read/write on both cards** via `VIDIOC_G_EDID`/`VIDIOC_S_EDID` — the 4K Pro through its EEPROM (`edid=` boot param, profiles from `scripts/extract-firmware.sh`), the MK.2 through its MCU (runtime only). The graphical **EDID Config app** (`sc0710-cli --edid-config`) manages this for both cards and can fetch Elgato's official EDID profiles
* **Mode-switch stability** — DMA resync, restart validation, and watchdog recovery during resolution/refresh changes; apps are told to renegotiate via `V4L2_EVENT_SOURCE_CHANGE`
* **Timing controls** — runtime modes (`merge`, `procedural-only`, `static-only`) via CLI
* **HDR (MK.2 and 4K Pro)** — MCU **hardware tonemap** via `hw_tonemap` / MCU `0x11`, host PQ→SDR tonemap on **YUYV and BGR24**, native BGR24 HDR passthrough with BT.2020/PQ tags, or **10-bit `P010`** (4K Pro)
* **Driver manager GUI** — `sc0710-cli --gui` (load/unload/restart, toggles, EDID/HDR config launchers, dump + HDR tests)
* **Debug dumps** — `sc0710-cli --dump` collects distro, kernel, `lspci`, driver version, and service state for issue reports

### Pixel formats

The 4K60 Pro MK.2 and 4K Pro offer two capture formats, and the 4K Pro a third. Pick one per app over V4L2, with no reload:

* **`YUYV` (default)** — packed 4:2:2, 2 bytes/pixel. Lowest bandwidth, always available.
* **`BGR24`** — native **4:4:4**, 3 bytes/pixel: the card's full-chroma mode (Elgato markets
  it "RGB24 8-bit 4:4:4"; the bytes are BGR-ordered). ~50 % more PCIe/RAM bandwidth than
  YUYV, so it is opt-in. Reported as **full-range sRGB** for SDR, or **BT.2020 / PQ** when
  HDMI is HDR and host tonemap is off.
* **`P010`** (4K Pro only) — **10-bit 4:2:0**, 3 bytes/pixel (16-bit words, 10 bits
  MSB-aligned; Y plane then interleaved CbCr). The format for HDR capture: with the
  default `hw_tonemap=-1` (or `0`) it carries the source's PQ signal, tagged BT.2020 /
  SMPTE 2084 / limited range. Never host-tonemapped. Progressive sources only.
  At high pixel rates (4K60, 1440p120/144) the card sends it bit-packed over PCIe, which
  saves 37.5 % bandwidth; apps still get plain `P010`. `p010_packed` controls this
  (`0` never, `1` always, `2` auto, the default) from the next stream start.

```bash
v4l2-ctl -d /dev/video0 --list-formats                     # YUYV + BGR3 (+ P010 on the 4K Pro)
v4l2-ctl -d /dev/video0 --set-fmt-video=pixelformat=BGR3   # select 4:4:4
# OBS / ffmpeg pick it via the normal format menu / -pixel_format bgr24
```

ffmpeg's V4L2 input does not know `P010` yet (it falls back to YUYV without saying so), so
ffmpeg-based apps cannot open it directly. `v4l2-ctl` can feed mpv through a pipe:

```bash
v4l2-ctl -d /dev/video0 --set-fmt-video=pixelformat=P010 --stream-mmap=4 --stream-to=- | \
  mpv - --demuxer=rawvideo --demuxer-rawvideo-w=3840 --demuxer-rawvideo-h=2160 \
    --demuxer-rawvideo-mp-format=p010 --demuxer-rawvideo-fps=60 --untimed \
    --vf=format:colormatrix=bt.2020-ncl:primaries=bt.2020:gamma=pq:colorlevels=limited
```

The Cam Link Pro exposes one video node per HDMI port and one ALSA card with a stereo capture
PCM per port (PCM 0-3 = HDMI 1-4). The card streams all four inputs through one DMA channel
at all times; the driver demuxes it in software (`lib/sc0710-4port.c`), so each node follows
its own source: 3840x2160 sources are delivered as `NV12`, 1920x1080 sources as `YUYV`, each
at the source's frame rate. Each node reports its input through
`VIDIOC_QUERY_DV_TIMINGS`, and a mode change raises `V4L2_EVENT_SOURCE_CHANGE`. Other source
modes, BGR24 and multiview are not implemented for that card.

`clp_demux=0` (module parameter, read at load) selects the earlier conveyor capture path
instead: `NV12` on every port, native 3840x2160 and 2560x1440 delivery with the rest scaled
to a shared size, and one ALSA card per input. Native 2560x1440 delivery requires this path;
the demux path (`clp_demux=1`, the default) has no QHD framing. Mixed inputs are not supported
on this path: a QHD source should be the only active input of the card.

Both cards have an onboard HDR→SDR tonemap in the MCU, switched by `hw_tonemap`
(`0` off, `1` auto while HDMI is HDR-PQ, `2` force, `-1` card default). The **4K Pro** powers
up with it enabled, and its default depends on the capture format: auto for `YUYV` / `BGR24`
(frames are already SDR, tagged as such, and the host tonemap stays off them), off for `P010`
(untouched HDR10). Set `hw_tonemap=0` to get the PQ signal in the 8-bit formats too. The
**MK.2** default is off.

With the onboard tonemap off, HDR mode can also auto-select the format while idle:

* **`sw_tonemap=1` (default)** + HDMI HDR-PQ → host PQ→SDR preview: **BGR24** luminance-preserving RGB (preferred); **YUYV** limited-range Y LUT + mild chroma pull. SDR tags.
* **`sw_tonemap=0`** + **`hdr_bgr24=1` (default)** + HDMI HDR → prefer **BGR24**, BT.2020/PQ tags (a `P010` selection is left alone)
* SDR → leave format alone / YUYV default; no tonemap

Use `sc0710-cli --gui` for the manager, `--hdr-config` (`-hc`) for tonemap presets, or `--hdr-toggle` to cycle modes.

The format is device-wide (one card, one DMA pipeline) and can only be changed while no app
is capturing or holding buffers (a change attempt then returns `EBUSY`). Interlaced sources
are YUYV-only: a `BGR24` request is clamped to YUYV, and if a signal turns interlaced
mid-session under `BGR24` the driver delivers no frames until the format or signal changes.
For **bit-accurate** RGB capture, also present an RGB-only EDID (below): on a YCbCr wire the
card round-trips RGB→YCbCr→RGB and loses ~2 codes; on an RGB wire it captures within ±1 of
bit-perfect.

### Always-on audio capture

On the 4K60 Pro MK.2 and 4K Pro, audio DMA starts and stops with video streaming by default:
the ALSA capture device only produces samples while something captures video. The Cam Link
Pro's four ALSA inputs are always standalone, matching the card's multi-input use: opening an
HDMI audio input starts the shared DMA session even when no video app is open.

`keep_audio_alive=1` decouples the two. An ALSA client then holds the audio session open on
its own, so the input stays live with no video capture in progress. Video is unaffected
either way.

```bash
sc0710-cli --keep-audio-alive     # or -kaa; toggles and persists to modprobe.d
```

It can also be set directly, or at load time:

```bash
echo 1 | sudo tee /sys/module/sc0710/parameters/keep_audio_alive
# or:  modprobe sc0710 keep_audio_alive=1
```

The value is read when an audio client starts the PCM, so a change applies the next time
something opens the capture device — not to a stream already running. `/proc/sc0710-state`
reports the current hold under `aud users`. Off by default, since holding the DMA session
open keeps the card's pipeline running when nothing is capturing.

### Choosing the presented EDID

The card presents an EDID to the HDMI source; changing it changes what the source outputs
(resolution, and RGB vs YCbCr). Two ways:

* **`edid=<name>` module param** — loads `/lib/firmware/sc0710/edid/<name>.bin` at module
  load (profiles installed by `extract-firmware.sh`), e.g. `edid=1440p`.
* **`VIDIOC_S_EDID` at runtime** — `v4l2-ctl --set-edid`. For a **raw binary** EDID file add
  `,format=raw`; the default expects the hex-text format that `--get-edid` produces:

```bash
v4l2-ctl -d /dev/video0 --get-edid                          # dump current (hex text)
v4l2-ctl -d /dev/video0 --set-edid=file=my-edid.bin,format=raw   # write a raw .bin
```

An RGB-only EDID (color-encoding bits `00`, no YCbCr flags) makes the source output RGB
4:4:4 — the wire to pair with `BGR24` for bit-accurate 4:4:4 capture. The source
renegotiates ~8–10 s after a write (a brief re-detect of the old mode first is normal).

### Low-latency capture

* **Interrupt-driven completion (`irq_service=1`, default)** — the card's MSI wakes
  the DMA service when a frame completes, replacing the 2 ms completion polling;
  completion latency drops to interrupt latency and the idle polling load goes away.
  Polling survives as a 100 ms watchdog tick: completed work the watchdog finds that
  no interrupt announced is logged and counted (`irq:` line in `/proc/sc0710-state`),
  and three consecutive misses drop the session back to 2 ms polling with a KERN_ERR
  in dmesg. `irq_service=0` restores classic polling; failed MSI allocation logs a
  warning and falls back to polling. (`thread_dma_poll_interval_ms` remains as an
  override for the service tick; the default auto-selects.)
* **`zero_copy=1` (experimental)** — DMA frames straight into the capturing app's buffers, skipping
  the per-frame copy (~1.5–3 ms at 4K). **Strict single-client mode**: one streaming
  app per video node (a second gets `EBUSY`). Load-time only. The DMA descriptor fetcher is credit-gated in this mode —
  early hardware testing caught it consuming stale (pre-rewrite) descriptors and
  writing into already-delivered buffers; with credits a chain is only fetchable after
  its rewrites, and a permanent writeback sentinel trips loudly (and falls back to the
  copy path) if a stale fetch ever happens anyway. Validated on hardware: a userspace
  mutation checker (checksumming app-owned buffers) runs clean, with zero sentinel
  events across long captures. For full engagement keep more buffers queued than the
  DMA ring has chains (5+, e.g. `--stream-mmap=8`; most players do) — a thin queue
  routes starved laps through the copy path (`zc frames:` in `/proc/sc0710-state`
  shows the direct/copied split). Buffers can be exported as dmabufs
  (`VIDIOC_EXPBUF`) for GPU-direct consumers. `zero_copy=0` (the default) keeps the
  vendor's free-running ring, byte-identical.

**Zero-copy buffer eligibility:** a frame is DMA'd directly into a buffer when the
buffer's DMA segments fit the chain's descriptor budget (`zc_split=`, default 8, max
32); the frame is tiled across the buffer's own segments, so fragmentation within the
budget is fine. Buffers over the 32-segment hard limit are refused at QBUF with a
`zero-copy: buffer memory too fragmented` dmesg line; buffers between the budget and
the limit are accepted but served through the copy path (visible in the `zc frames:`
split — raise `zc_split=` to widen the budget). If buffers are too fragmented, fixes,
best first:

```bash
# Give ONLY the capture card a translating IOMMU domain (runtime, reversible,
# no reboot; resets to the boot default on reboot). VFIO passthrough and every
# other host device are unaffected.
G=$(basename $(readlink /sys/bus/pci/devices/<BDF>/iommu_group))
echo <BDF> | sudo tee /sys/bus/pci/devices/<BDF>/driver/unbind
echo DMA-FQ | sudo tee /sys/kernel/iommu_groups/$G/type
echo <BDF> | sudo tee /sys/bus/pci/drivers_probe
# or: defragment and retry
sudo sh -c 'echo 1 > /proc/sys/vm/compact_memory'
```

## Troubleshooting

| Problem | What to try |
|---------|-------------|
| **4K Pro or Cam Link Pro: no `/dev/video*` after cold boot** | `sudo dmesg \| grep sc0710` for the probe error; if firmware is missing run `extract-firmware.sh`, then `sudo sc0710-cli --restart` |
| **Module won't unload** (app in use) | `sc0710-cli --unload` lists the processes still holding the card; close them (OBS/etc.) and retry |
| **CachyOS EAC kernel** (`…-cachyos-eac`): "headers missing", module won't load | Not supported: this kernel only loads modules signed by CachyOS. Boot the regular `linux-cachyos` kernel to use the card ([CachyOS wiki](https://wiki.cachyos.org/configuration/easy_anti_cheat/)) |
| **Atomic: module not built after kernel update** | `sudo sc0710-cli --rebuild` or check `journalctl -u sc0710-build.service -b` |
| **Driver still present after `--remove`** | Run `sudo sc0710-cli --remove` again, then the [removal check script](#verify-complete-removal) |
| **4K60 tearing / frame shifts** at max bandwidth | Under investigation; try lower resolution/refresh or close extra consumers in the meantime |

For GitHub issues, attach output from `sc0710-cli --dump`.

## Known limitations / roadmap

* **CachyOS Easy Anti-Cheat kernel** (`linux-cachyos-eac`) — not supported and cannot be: it only loads modules signed by CachyOS, so DKMS/self-built drivers never load on it. Boot the regular kernel to capture; the installer and `sc0710-cli` explain this when they detect the EAC kernel
* **4K60 DMA tearing** — horizontal tears or frame shifts at 4K60 (~995 MB/s) under heavy load; **under active investigation**
* **10-bit formats** — `P010` on the 4K Pro only (untested on the MK.2); 4:2:2 `P210` is not implemented
* **Cam Link Pro source modes**: 3840x2160 and 1920x1080 sources are tested (4K30 and 1080p60, live together); other resolutions and HDR metadata are not handled yet.
* **Cam Link Pro EDID control**: per-input EDID routing is not mapped yet, so the Cam Link Pro nodes do not expose the EDID controls available on the 4K60 Pro MK.2 and 4K Pro.

## Help wanted

Maintainer **[Nakildias](https://github.com/Nakildias)** only has an **Elgato 4K60 Pro MK.2** available for hands-on testing. That limits how much can be validated on other hardware.

Contributions and testing help are especially welcome for:

* **Elgato 4K Pro** — ECP5 cold-boot behavior, atomic/Bazzite installs, and general capture stability
* **Elgato Cam Link Pro**: two or more simultaneous live HDMI sources, especially mixed 4K/1080p modes and their independent audio
* **Unsupported cards** — other `12ab:0710` subsystem IDs (e.g. HD60 Pro) that are not yet fully supported
* **Open issues** — bugs that need reproduction on hardware the maintainer does not own (4K60 tearing, edge-case distros, etc.)

If you can test, debug, or submit patches for any of the above, please [open an issue](https://github.com/Nakildias/sc0710/issues) or a pull request. Include `sc0710-cli --dump` output when reporting problems.

## Credits and copyright

This fork is maintained by **[Nakildias](https://github.com/Nakildias)** (`nakildiaspro@gmail.com`).

* Based on original reverse engineering by **[Steven Toth (@stoth68000)](https://github.com/stoth68000)** and subsequent work by **[@Subtixx](https://github.com/Subtixx)**.
* Thanks to **[Onhil (@Onhil)](https://github.com/Onhil)** for his work on the Elgato 4K Pro 1cfa:0012.
* Thanks to **[JerwuQu (@JerwuQu)](https://github.com/JerwuQu)** for his work on the Elgato 4K Pro EDID 1cfa:0012 Flashing & BRG24 Support.
* Thanks to **[jakeart123 (@jakeart123](https://github.com/jakeart123)** for adding initial support for the Elgato Cam Link Pro 1cfa:0011.

The kernel module is a derivative of Steven Toth's sc0710 driver (GPL v2). Original copyright notices are preserved in source files; modifications in this fork are attributed separately. Installer scripts are original work in this repository. See **[COPYRIGHT](COPYRIGHT)** for details.

This project is not affiliated with or endorsed by Elgato, Magewell, or Kernel Labs.
