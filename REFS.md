# REFS — every repository, branch and commit this port uses

Pinned for reproducibility. Clone the base and the references side by side under
`refs/` (gitignored) with `tools/sync-refs.sh`; `refs/PINS.lock` records the exact
commit each clone landed on. Licences are named so reuse is legal and credited.

| Repo | Branch / rev | Role | Licence |
| --- | --- | --- | --- |
| `Scion-Project/scion-kernel` | `main` **base** | the kernel tree we fork: loader, shared drivers, `socs/` + `devices/`, DECON/ABOX/UFS/Panfrost/Mali work for Exynos | MIT (XNU patch series APSL-2.0) |
| `AnkitChoudhary-1/Hakios-Galaxy-A515F` | `main` (**ported-from**) | same Exynos 9611 + Mali-G72 MP3: `Silicon/Samsung/S5E9611Pkg` UEFI (GpioBank, PlatformSec, **PlatformUfsLib + UfsCal**, UsbFn), `a51Pkg`, `ExynosDECON`/`ExynosDSIM`, `ExynosUFSHost`/`BlockDevice`, `hakios.a51gpu.c` + `hakios.mali.cpp` (Panfrost, ACPM clocks), `hakios.a51wifi.c` (SLSI/SCSC), `hakios.a51audio.c`, `soc/configs/exynos9611.config`, `device.conf` bring-up values | MIT / APSL-2.0 (per file) |
| `Sota4Ever/Mu-Silicium` | `832879febad7fa3893c9becdc113c35a97f15608` (**uses**) | `Silicon/Samsung/S5E9610Pkg` — Exynos 9610/9611 UEFI silicon package to upstream into Project Silicium | BSD-2-Clause-Patent |
| `Project-Silicium/Mu-Silicium` | `main` | upstream UEFI (Project Mu), `S5E9810Pkg`, `S5E9820Pkg`, `SamsungPkg` for comparison; `Status.md` has no 9611 | BSD-2-Clause-Patent |
| `Scion-Project/scion-starlte` | `main` (`devices/manifest.conf` rev `077d97f2…`) | S9 device repo shape: `device.conf`, `uefi/` platform, `mkxnuimg.py` packing | MIT-0 |
| `Scion-Project/scion-installer` | `main` | TWRP installer that writes BOOT and installs the iOS root (the install path this tablet will use) | see repo |
| `olivia-hye/scion-greatlte` | `main`, ref `82dc0fa830a98772904cdf44a58b183a75f72033` (**uses**) | Note8: `fb_dpp=1 fb_zc=1` DECON zero-copy at 56 fps, HakiosMetal AIR→NIR→Panfrost, GPU-fault recovery | see repo |
| `danstronics/ios-s9plus-exynos` | `main` (**uses**) | S9+ Exynos 9810 + **Mali-G72** GLES/Panfrost install, touch, battery, Wi-Fi bring-up, TWRP-preserving install | see repo |
| `dipa-studio/ios-sweet` | `main` (**uses**) | the ios-sweet boot shim shape and the persistent 4 MiB log ring read from recovery | see repo |
| `c12n/ios-gta4xlwifi` | `main` (**uses**) | **this exact tablet**: `research/HARDWARE-MAP.md` (addresses, GIC, UFS quirks, panel, touch, PMIC, SCSC), `PORTING.md` gates | MIT (c12n Apps) |
| `JexOpy/UniXNU-exynos9611-common` | `main` (**uses**) | exynos9611 SoC layer (Format 2): `dts/exynos9611.dtsi`, `CONFIG_XNU_NATIVE_PAN=n`, GIC-400/26 MHz notes | see repo |
| `Exynos9611Development/android_kernel_samsung_universal9611` | `23f87fb36310eee5e8ec5e27a3a0cd089209cbb4` | Samsung's downstream DT **source of register truth** (`arch/arm64/boot/dts/exynos/exynos9610.dts`) | GPL-2.0 (reference only) |
| `LineageOS/android_kernel_samsung_gta4xl` | `lineage-23.2` | the running kernel's tree: panel/touch/audio/Wi-Fi wiring for this exact board | GPL-2.0 (reference only) |
| `LineageOS/android_device_samsung_gta4xlwifi` | `lineage-23.2` | device tree: DTBO overlays (display, touch, haptics), partition layout | Apache-2.0 |
| `akshaynexus/iOSPlus10` | `main` | `op10tool` (bootlog, ctl, img2simg, ipsw-get, uefi-unpack, uefi-portpatch, im4p) + `patches/xnu/0367-negroni-bootlog.patch`, `0360-negroni-panic-usb.patch`, `README-usb.md`, `scripts/debug/usblog.sh`, `docs/usb-network.md` — copied into `patches/bootlog/` | MIT |
| `akshaynexus/OneiOS` | `main` | `oneios-tool` (session logs, `sym kernel` panic symbolizer) and the `oneios-*` library crates, imported as Cargo git dependencies where needed | MIT |

## Out of scope, kept for the record

| | |
| --- | --- |
| `Project-Silicium/Mu-Silicium` `Status.md` | Exynos families are 2400, 9830, 9820, 9810, 8895, 7885, 7870 — **no 9611** (checked 2026-12-08) |
| `turtle702914/ios-gta4xlve` | the 2022 tablet (SM-P613, Snapdragon 720G, Adreno 618): different SoC, same chassis/panel — only useful for panel/S Pen mechanics, not for drivers |

## Rules for reusing code

- GPL-2.0 Linux sources (kernel tree, DRM, ASoC drivers) are **references** for
  registers, firmware loading and power sequencing — not code to copy.
- MIT/APSL sources (Scion/HakiOS, A51 port, iOSPlus10, OneiOS) can be reused with
  attribution in `NOTICE`/`CREDITS`.
- Mu-Silicium is BSD-2-Clause-Patent: reuse with its notice.
- Every imported Rust crate stays a dependency, never vendored source.
