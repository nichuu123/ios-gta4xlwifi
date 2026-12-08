# Credits and provenance

This port stands on other people's work. Each entry names what was reused and
under which licence. See `REFS.md` for the exact commits.

## Base

- **Scion** (`Scion-Project/scion-kernel`, and `scion-starlte`, `scion-installer`)
  — the kernel tree, loader, `socs/`+`devices/` layout, DECON/ABOX/UFS drivers and
  the Mali/Metal path this port forks. MIT; its XNU patch series is APSL-2.0.
- **HakiOS** (`oosexgang/hakios-xnu-kernel`) — the project Scion itself is a fork
  of; the driver and config conventions come from here. MIT / APSL-2.0.

## Same SoC (Exynos 9611, Mali-G72 MP3)

- **Galaxy A51 port** (`AnkitChoudhary-1/Hakios-Galaxy-A515F`, and
  `speedyg2200/hakios-xnu-kernel` `a51-port`) — `Silicon/Samsung/S5E9611Pkg`
  (GpioBank, PlatformSec, PlatformUfsLib + UfsCal, PlatformUsbFn), `a51Pkg`,
  `ExynosDECON`/`ExynosDSIM`, `ExynosUFSHost`/`ExynosUFSBlockDevice`,
  `hakios.a51gpu.c` + `hakios.mali.cpp`, `hakios.a51wifi.c`/`.a51wpa.c`,
  `hakios.a51audio.c`, `hakios.a51battery.c`, `soc/configs/exynos9611.config`.
  Brought over under its own licences (MIT / APSL-2.0 per file).

## Mali / display

- **olivia-hye/scion-greatlte** (Galaxy Note8) — DECON `fb_dpp=1 fb_zc=1`
  zero-copy, 56 fps scroll, HakiosMetal AIR→NIR→Panfrost, GPU-fault recovery.
- **danstronics/ios-s9plus-exynos** (Galaxy S9+, Mali-G72) — the GLES/Panfrost
  install path and TWRP-preserving install discipline.

## UEFI

- **Project Silicium / Mu-Silicium** (`Project-Silicium/Mu-Silicium`, BSD-2-Clause-Patent)
  — Project Mu UEFI for ARM64 devices; `S5E9810Pkg` is the shape `S5E9610Pkg`
  follows.
- **Sota4Ever/Mu-Silicium** — `Silicon/Samsung/S5E9610Pkg` (Exynos 9610/9611).
- **`devices/gta4xlwifi/uefi/files/`** carries the A51 port's `Silicon/Samsung/S5E9611Pkg` verbatim and its
  `a51Pkg`'s DSC/FDF/build definition/keypad library adapted (names, panel size, SMBIOS, memory map,
  boot-image layout); `uefi/README.md` there lists every change.

## Device research

- **c12n/ios-gta4xlwifi** — Gate 0 hardware map for this exact tablet (addresses,
  GIC-400, UFS quirks, panel, touch bus, PMIC, SCSC). MIT (c12n Apps).
- **JexOpy/UniXNU-exynos9611-common** — exynos9611 SoC layer: `dts/exynos9611.dtsi`,
  `CONFIG_XNU_NATIVE_PAN=n`, GIC-400 and 26 MHz timer notes.
- **Samsung's downstream device tree**
  (`Exynos9611Development/android_kernel_samsung_universal9611`,
  `arch/arm64/boot/dts/exynos/exynos9610.dts`) — the source of truth for register
  values. GPL-2.0, used as a reference.
- **LineageOS** `android_kernel_samsung_gta4xl` and
  `android_device_samsung_gta4xlwifi` — the running board's panel, touch, audio and
  Wi-Fi wiring. GPL-2.0 / Apache-2.0, references.

## Tooling

- **akshaynexus/iOSPlus10** (MIT) — `op10tool`, and the boot-log / panic-over-USB
  patches and docs copied into `patches/bootlog/`.
- **akshaynexus/OneiOS** (MIT) — `oneios-tool` and the `oneios-*` Rust crates.
- **Mesa** (MIT) — Panfrost and PanVK, the open Mali driver this port drives.
- `clap` (MIT/Apache-2.0) for `gta4xltool`.

Nothing of Apple's and no vendor firmware is distributed here.
