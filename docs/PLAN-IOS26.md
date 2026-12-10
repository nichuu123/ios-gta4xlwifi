# Plan: iOS 26 on the Galaxy Tab S6 Lite (2020) Wi-Fi

Written 2026-12-10. Nothing in the port has been changed yet: this page is the plan.

## 1. The device, read from the tablet

`adb shell getprop` with the tablet in Lineage recovery:

| Property | Value |
| --- | --- |
| `ro.product.model` | **SM-P610** |
| `ro.product.device` | **gta4xlwifi** |
| `ro.soc.model` | **Exynos 9611** (`ro.soc.manufacturer` Samsung) |
| `ro.board.platform` | `universal9611` |
| `ro.build.version.release` | 16 (LineageOS, in recovery now) |

Brand and model: Samsung Galaxy Tab S6 Lite 10.4" (2020), Wi-Fi only. The Wi-Fi model has **no modem**
(SM-P615 is the LTE one).

## 2. Hardware

| Part | What it is | Source |
| --- | --- | --- |
| SoC | Exynos 9611 (10 nm), Samsung `S5E9611`, octa: 4× Cortex-A73 to 2.3 GHz + 4× Cortex-A53 to 1.7 GHz, **ARMv8.0 (no pointer authentication)** | postmarketOS wiki, LineageOS wiki, GSMArena |
| GPU | **Mali-G72 MP3**, Bifrost (v6) → Mesa **Panfrost** (GLES 3.1, Vulkan 1.3) | Mesa driver table, tracker |
| RAM / storage | 4 GB LPDDR4X, 64/128 GB UFS 2.1, microSD | Nura wiki, LineageOS |
| Display | 10.4", 1200×2000 TFT LCD, 60 Hz, panel `s6e3ha8`-class with the tablet's own brightness table | Lineage kernel tree |
| Touch | **Himax HX83102E** on SPI `0x13900000` CS0, IRQ `gpa0-0`, reset `gpg1-4` | this port's driver, Samsung's GPL driver |
| Wi-Fi / BT | Samsung LSI **SCSC S620** (`leman_s620_univ`), block at `0x119c0000`, firmware `mx140.bin` | tablet's Android defconfig |
| Audio | Exynos 9610 **ABox** `0x14A50000` + **RT5665** codec (i2c_6 `0x1b`) + TAS2562 amps | this port's log |
| Power | PMIC S2MPU09 + SM5713 fuel gauge, both behind **ACPM** (`0x11900000`) | this port's log |
| Bootloader | Samsung S-Boot: **Odin/Heimdall, no `fastboot boot`**; unlockable; TWRP works | README, e.foundation |
| "fastboot boot" | no; the ESP is a GPT partition written from recovery | this port's nights |
| Mu-Silicium UEFI | **no upstream 9611 port** (families 2400/9830/9820/9810/8895/7885/7870); this port uses `Sota4Ever/Mu-Silicium` `S5E9610Pkg` | `Status.md` |

## 3. What the tracker says (https://hackios.appaiproxy.com/device/tab-s6-lite)

You are already the maintainer of `tab-s6-lite`, and the page already records real work:

| Area | State | What it says |
| --- | --- | --- |
| touch | **works** | HX83102E reports fingers, backboardd sees the contact, the owner saw the home screen answer |
| brightness | in-progress | DCS `0x51` code `0x0BD6` (3030) = normal and bright, owner confirmed |
| boot | in-progress | launchd, SpringBoard, backboardd run; window server stops after one frame (hooks on the wrong table) |
| gpu | in-progress | A51 GPU driver: domain, clock and SMC answer; the register read needs `exynos9610_acpm_fvp.fw` + `_tmu.fw` |
| wifi | in-progress | S620 firmware loads, `MM_START_IND`, `ADD-VIF`, en0 attached; 12 networks scanned; the shared-memory drains panic the firmware |
| audio, keyboard, stability | in-progress | codec found on i2c_6; keys read but never pressed; 7 CPUs |

Close ports, best first:

- **Galaxy A51 (SM-A515F), same Exynos 9611 and same Mali-G72 MP3** — HackiOS: boot to home screen (Darwin 16.5
  `20F66`), Metal **and** GLES work, Wi-Fi works, touch and buttons work, 30–50 fps; audio, battery, BT, modem broken.
  Repos `speedyg2200/hakios-xnu-kernel` branch `a51-port`, `AnkitChoudhary-1/Hakios-Galaxy-A515F`. This is the driver
  donor (GPU, Wi-Fi, DECON/DSIM, UfsCal).
- **Galaxy S9 (Exynos 9810, Mali-G72) — Scion's iOS 27 line**: the same non-PAC problem solved (arm64e userland on a
  CPU without pointer authentication), CoreAnimation on the GL renderer over Mesa Panfrost, 56 fps on the Note8
  (`olivia-hye/scion-greatlte`). This is the **method** donor for iOS 26 on our board, not a driver donor.
- **Galaxy S20 (Mali-G77)** — trackers' only native-Metal record on Mali: AIR → NIR → Panfrost.
- No porting record for `gta4xlwifi`; no Mu-Silicium 9611 upstream.

Known graphics failures to expect (from `gpu-issues`): white widgets = HEIC snapshot needs a hardware HEVC encoder
(CMPhoto −12900, codec `hvc1`) → own it in the `video-encode` area; black UI = a failing Metal path; GPU faults must
be recovered and logged, not hung.

## 4. The port already exists — do not start a new one

`~/Desktop/openios` is the port: base **Scion**, 45 commits on `main` that are **not on GitHub** (`origin`
`nichuu123/ios-gta4xlwifi` and `ipados` both answer "Repository not found"). It runs iPadOS 16.5 (`Darwin 22.5.0
iPad7,5`) to the home screen with touch and brightness on the tablet, and `REFS.md` + `refs/` already hold every
reference repo pinned beside it (42 GB, `refs/PINS.lock`).

So the work is: **add an iOS 26 line to this tree**, keep `main` (16.5) bootable, and fix the repo and the tracker
first.

## 5. What iOS 26 needs, and where it comes from

| Piece | Choice | Evidence |
| --- | --- | --- |
| Kernel | `OS_PROFILE=ios-26`: Apple's **xnu-12377.121.6** (Darwin 25.5.0), branch `scion/xnu-12377` at `296d251e` | `profiles/ios-26.conf` |
| Machine layer | `VMAPPLE` is not available on a phone: build **`SCION_NATIVE_PAC=1`** (patches 0090–0095) plus the S9's arm64e trap work | `docs/two-bases.md` |
| arm64e on ARMv8.0 | kernel emulates the trapping PAC/LSE instructions; user space lowered with `tools/ios27/a64e` (rewrite + LSE hotpatch) | `docs/ios27-starlte.md` |
| Userland | **iPadOS 26.x restore image for iPad 8th gen (`iPad11,6`, A12)** — Apple supports iPadOS 26 on iPad 8th gen and later; a tablet canvas suits the 1200×2000 panel | apple.com/ipados, Wikipedia |
| Cache hooks | keep the runtime discovery (`wsvt=1`, `wshook=1`) instead of hard-coded offsets — that is what unblocked the 16.5 night | `devices/gta4xlwifi/BOOT-CHAIN.md` |
| GPU | CoreAnimation **GL renderer** (`sbca`) over Mesa Panfrost on Mali-G72 first; Metal later | `docs/ios27/GPU-PATH.md` |

A `ios-26` boot on any phone has not been claimed on the tracker; the profile says "nothing built from this profile
has booted". Treat every iOS 26 step as `unknown` until a log shows it.

## 6. Order of work, with the risk at each step

0. **Publish and claim.** Create `nichuu123/ios-gta4xlwifi`, push `main` (45 commits). The tracker claim (#63) and
   the device page already exist, so `repo-add` is not needed; `repo-lineage --base Scion-Project/scion-kernel
   --relation fork-of` and `--relation uses` for the A51 port are.
   *Risk:* the repo is the only copy of a night's work — push before anything else.
1. **Branch.** `ios26` from `4ac8a8f3`; `main` stays the working 16.5 line.
2. **Kernel.** `OS_PROFILE=ios-26 make kernel SCION_NATIVE_PAC=1` with the board's `socs/exynos9611` header and
   `devices/gta4xlwifi/configs/gta4xlwifi.config`; UFS, keys, UART, loader log only — everything else off, so a first
   boot reads a 9611 map and not the 9810's (the mistake of the first 16.5 kernel).
   *Risk:* a panic before the log starts; the loader's `early_log` and the ESP log ring must be on.
3. **Debug channel first.** `gta4xltool boot-log`, `log --follow`, `panic` wired into the first image;
   `patches/bootlog/0367-negroni-bootlog.patch`, `0360-negroni-panic-usb.patch` re-read against 26's kernel.
   *Risk:* none to the tablet; this is the step that makes a hang readable.
4. **Userland.** `sysimage-ipad26/`: decrypt the iPadOS 26 images (`oneios-image` / `fetch-apple-inputs.sh`), lower
   arm64e with `tools/ios27/a64e`, patch the cache words `tools/ios27/speed` names, build the root with
   `ALONE=1 RC=rc.launchd`.
   *Risk:* wrong build = wrong addresses; keep Apple's files out of the repo.
5. **Board details.** RAM map, GPT, `system_apfs` partition (already carved), payload command line.
6. **Screen.** DECon window 0 + DSIM, then the present path (`MiniIOMobileFramebuffer` → `0xCA000000`), then the
   window-server hooks found at run time.
   *Risk:* a wrong register write is a black panel; only the owner can say what the glass shows.
7. **Touch, buttons, storage.** Already proven on 16.5; carry them and re-prove with a log on 26.
8. **GPU.** `exynos9610_acpm_fvp.fw` + `_tmu.fw` (the user's own Exynos 9610 `/vendor/firmware`) → ACPM G3D clock →
   Panfrost (`hakios.mali` + `hakios.a51mali.cpp`) → `sbca` GL renderer.
9. **Wi-Fi.** Bisect the drain bits 1/2/4 (`a51wifi_aux=`), then association. Firmware `mx140.bin` is the user's own.
10. **Audio.** ABox + RT5665 after ACPM (the same door as the GPU clock).

## 7. Debug entry point

`tools/gta4xltool` already wraps `op10tool` (native/UEFI: USB UDP 5140 console, `ctl` 5141, staging) and
`oneios-tool` (adb logs, symbolizers): `doctor`, `boot-log`, `log --follow`, `panic`, `ctl`, `phone`. Every session
goes through it; nothing gets a second CLI.

## 8. Tracker after this

- `status-set tab-s6-lite boot in-progress` after the first 26 boot attempt, with the log as `--source`;
- `gpu-issue-add` for each graphics symptom actually seen (not predicted);
- `status-set ... video-encode` when widgets show white, not before;
- images only after a yes, one at a time.
- `~/.config/iosonand/agent-prefs.json` already says `auto` for `nichuu123/ios-gta4xlwifi tab-s6-lite`.

## 9. Risks, said plainly

- Writing the ESP or the iOS root **wipes Android's user data**; every write needs an explicit yes and a TWRP backup
  of Boot, Recovery, EFS and EFS-sec.
- The ESP must be under 48 MiB and is written **from Lineage recovery**; `oem esp` + `stage` wedges the loader.
- Vendor firmware files (`mx140.bin`, `wlcfw`, the two ACPM plugins) are the owner's to supply and never go in the
  repo.
- arm64e user space on a CPU without pointer authentication is slow by design (traps per second); frame rate will be
  measured, not promised.
- iOS 26's Liquid Glass materials may need the Metal path; the GL renderer has no shader for some of them.

## First build attempt, 2026-12-10 (branch `ios26`)

`OS_PROFILE=ios-26 make gta4xlwifi_defconfig && OS_PROFILE=ios-26 make kernel` on this Linux host
(config written with `kernel.ver=2.1.13-scion-darwin25.5-exynos9611-ga5e46ba0`, log
`build/ios26-kernel.log`). It stopped before the compiler, and it found two gateways:

1. **The driver config builds nothing on the 26 base.** `hakios-config: kernel: 0 of 65 drivers built
   in`. Each driver's `drivers/*/conf` names the XNU bases it builds on (`bases xnu-8796 ...`); only
   `drivers/core/conf` names `xnu-12377` today, and a driver whose conf names none is built on
   `xnu-8796` only. So the 26 line needs each board driver declared for 12377 **and compiled** against
   it — that is the first real porting work, not a config change to make blind.
2. **The toolchain step wants an iPhoneOS 26 SDK.** `xnu-deps/setup.sh` failed (exit 2): for
   `ios-26` it needs `xnu-deps/sdk/iPhoneOS26.xnu.sdk`, made from an iPhoneOS SDK of 26 or later —
   on macOS Xcode's, on Linux `$THEOS/sdks/iPhoneOS26*.sdk`, which `theos/sdks` does not publish.
   The tree has `iPhoneOS16.5` only. So a 26 kernel build on this machine waits for an iPhoneOS 26
   SDK the owner supplies; nothing of Apple's goes in the repo.

The xnu-12377.121.6 source did fetch (`xnu-src/xnu-12377.121.6`, `scion/xnu-12377` at `296d251e68ea`,
139 drivers applied), so the base is in place.

## Second build attempt, 2026-12-10, afternoon (branch `ios26`)

The SDK gateway is open: `iPhoneOS26.0.sdk` came from the public mirror `xybp888/iOS-SDKs`
(sparse checkout, 290 MB, Apple's files unchanged) into `$THEOS/sdks/`, and the DriverKit headers
from `joseluisq/macosx-sdks` release `26.0` and `26.1`. `xnu-deps/setup.sh` now finishes both stages
(`sdk/iPhoneOS26.xnu.sdk`, `libfirehose_kernel.a`).

Host fixes the 12377 tree needed to build with Linux clang 23 (all in
`patches/ios26/0001-linux-host-build.patch`): `/proc/meminfo` for `hw.memsize`, `nproc` for
`hw.physicalcpu`, `xcrun`, `codesign` and `plutil` from `PATH` instead of `/usr/bin`,
`#!/usr/bin/env -S csh -f` for `SETUP/config/doconf`, and the 4-argument `__ptrauth` of
`OS_PTRAUTH_SIGNED_PTR_AUTH_NULL` without its `"authenticates-null-values"`. Two more shims live
outside the tree: `xnu-deps/hostinc/xnu_clang_compat.h` reports the type summary as
`PADDING|DATA` (what `OSData`'s static_assert of 12377 wants), and `xnu-deps/host/bin/iig` writes an
empty header for a class the SDK lacks (`TestDextRematch`).

Drivers: the tablet's 11 drivers and every `standard` file now name `xnu-12377`, and
`xnu/apply-series.sh` copies the `hakios.*.h` headers of the 8796 tree (and the generic
`hakios.exynos_soc.h`) into a later base's tree. What the compiler then asks for, in order: the
`kmem_alloc_contig`/`KMA_*` API moved to `<vm/vm_kern_xnu.h>` (six drivers now include it when it
exists), `bsd/miscfs/apfs` is not in the 12377 tree at all (`hakios.image.c` includes its header),
`proc_update_label()` is gone (`hakios.exec.c` left on 8796 until it has a shim).

Where it stops now: the link of `mach.development` with the tablet's drivers. The missing symbols
show what is still VMAPPLE's and not a phone's: GIC v3 SPI (`gic_v3_spi_*`), MiniIOSurfaceCopy/Drop
and `IOExtensiblePaniclog::Dispatch` (the iig shim generates empty implementations), APFS
(`apfs_nx_open` and friends: the tree has no APFS sources), `hakios_loader_core_take`,
`hakios_esslog_start` and the LLVM profile runtime. None of them is about the SoC.

## The wall, said plainly

iOS 17 and later carry **arm64e only** system binaries; iOS 26 is arm64e only, and so is iPadOS 26.
arm64e needs FEAT_PAuth in the CPU. The Exynos 9611 is ARMv8.0 (Cortex-A73/A53): `PACIA`, `RETAB`,
`BLRAA` and `LDRAA` are undefined there and trap. So an iPadOS 26 user space cannot run on this
tablet, whatever the kernel does — the only known route is Bergamota's rewrite of the arm64e user
space for a CPU without PAC (SDM845), which is a project of its own.

What can boot on this tablet today is the arm64 line that already reached the home screen:
iPadOS 16.5 (`Darwin 22.5.0 iPad7,5`), with its window-server and GPU work unfinished.
