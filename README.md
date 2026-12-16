# ios-gta4xlwifi — Apple's XNU / iOS 16.5 on the Galaxy Tab S6 Lite (2020) Wi-Fi

A port of Apple's open-source XNU kernel (iOS 16.5 line, xnu-8796.121.2) to the
Samsung Galaxy Tab S6 Lite 2020 Wi-Fi: **SM-P610 (`gta4xlwifi`)**, Exynos 9611,
4 GB RAM, 64 GB UFS 2.1, 10.4" 1200×2000 TFT, Mali-G72 MP3. The Wi-Fi-only board
has no modem (`ro.radio.noril=true`).

The tablet boots Apple's Darwin 16.5 userland to the SpringBoard UI. This is a
research bring-up, not a daily ROM: there is no installer, no ready-made image,
and no Apple files or vendor firmware are in this repository.

Tracker: **https://hackios.appaiproxy.com/device/tab-s6-lite**
Detailed per-run log: [`devices/gta4xlwifi/BOOT-CHAIN.md`](devices/gta4xlwifi/BOOT-CHAIN.md)
Hardware map: [`docs/hardware.md`](docs/hardware.md) · Plan: [`docs/plan.md`](docs/plan.md)

## What this is

Samsung's boot chain is `S-Boot → BOOT (UEFI + BootShim) → xnuloader → XNU`.
There is no `fastboot boot` on this tablet; images are written with
Odin/Heimdall or from TWRP/Lineage recovery. The port keeps Android's GPT and
carves a `SYSTEM` APFS partition from the end of `userdata` for the Darwin system
volume. The small Darwin root (`root.apfs`) loads as `md0`; the system image
(`system.apfs`) is mounted from `userdata`/`SYSTEM`.

The iOS files are not shipped here. The builder obtains an IPSW themselves
(iPhone10,3 / 16.5 / 20F66 is the build the tree is tested with) and lays out the
userland locally; the loader identity comes from that IPSW's device tree. The
tablet is presented as an iPad (`ipad=1`, root model `iPad7,5`, idiom `pad`) on a
1200×2000 panel.

## What works (seen on the tablet, SM-P610)

| Part | State and evidence |
| --- | --- |
| Boot chain | S-Boot → UEFI → xnuloader → XNU boots end to end; Darwin 22.5.0 runs launchd, backboardd, SpringBoard, wifid, lsd. |
| Window server / UI | The window server presents frames on the CPU into the bootloader framebuffer at 1200×2000 (400×666 pt @3x). A framebuffer screenshot (`oem screenshot`) shows iOS's Settings page and clock. |
| Screen light | Panel brightness through DCS `0x51` over DSIM0 works (the panel's own code table, larger = brighter). `backlight=1 panel_br=128` keeps the panel lit. Owner confirmed "normal and bright". |
| Touch | Himax HX83102E on SPI6 (`0x13900000`, mode 3) with Samsung's TCON/ADC wake step reports fingers; samples reach `/dev/hakios-touch`; multi-touch and home-screen taps answered. |
| Audio (program path) | ABOX UAIF2 → two TAS2562 amplifiers on `hsi2c_3` (0x4c left, 0x4d right), 48 kHz/16-bit/I2S. A program on iOS wrote tones to `/dev/hakios-audio`; the owner heard them (esp-214, esp-230). |
| GPU (bring-up) | Mali-G72 MP3 (`0x11500000`) initialised with the A51 driver: reset, shader cores, MMU, interrupts 97–99, jobs that write `0xc0ffee11` (kernel) and `0xc0ffee01` (`mali_test`). PLL_G3D raised by hand to 572 MHz. |
| CPU | 7 of 8 cores online (`cpus=8`, core 0 waits for the kernel's own UFS mode `ufs=3`). |
| Storage | Loader-provided UFS (`ufs=2`) mounts the APFS system image; `/private/var` is in memory for now. |
| RT5665 codec | Detected on a bit-banged I2C bus at `0x1b` (`vendor ID 1 0x10ec`, `device ID 0x6451`). |
| Buttons | `exynos_keys` starts and reads GPA1 pins 5/6/7 every 10 ms (no press proven yet). |

## What does not work yet

- **iOS's own audio server.** `mediaserverd` starts, finds the HAL device tree and
  stops; `AudioQueue` waits for a session no service completes. Only the direct
  `/dev/hakios-audio` path plays.
- **GPU rendering.** No Mesa/Panfrost or Metal path is wired; the compositor is
  CPU-drawn. ACPM DVFS does not answer, so the GPU clock is set by hand.
- **Display ownership.** No DEcon/DSIM/panel driver owns the scanout; it is still
  S-Boot's framebuffer at `0xCA000000`. No sleep/wake or iOS brightness slider
  (`backlight=2` asks CoreBrightness and blanks the panel).
- **Wi-Fi / Bluetooth.** The S620 firmware loads, `en0` attaches and a passive
  scan returns 12 networks, but the service loop makes the firmware panic after
  ~58 s (`tx 0 rx 0`). No association yet.
- **S-Pen.** Wacom W9019 driver exists; its I2C/CMGP clock block is unclocked, so
  the bus stays silent.
- **Battery gauge.** SM5713 on I2C `0x49` is not driven; iOS shows a red battery.
- **8th CPU core**, CPU DVFS, sensors/rotation, camera, thermal, haptics, and
  keeping `/private/var` on flash are not done.
- **iOS 26 line.** An `ios26` branch / `OS_PROFILE=ios-26` experiment exists in
  the tree; no iOS 26 kernel has booted on this tablet.

## How it was built

Base: [Scion](https://github.com/Scion-Project/scion-kernel). This tree is a fork
of Scion with the 9611 SoC layer (`socs/exynos9611`) and the device repo
(`devices/gta4xlwifi`) on top. Reused work and pinned commits are in
[`REFS.md`](REFS.md):

- Scion for the loader, UFS, display, audio and Metal path shapes.
- A51 port (`AnkitChoudhary-1/Hakios-Galaxy-A515F`, same Exynos 9611 and Mali-G72
  MP3) for `S5E9611Pkg` UEFI, DECON/DSIM, `hakios.a51gpu.c` + `hakios.a51mali.cpp`,
  `hakios.a51wifi.c` (SLSI/SCSC) and ACPM.
- Mu-Silicium `S5E9610Pkg` (`Sota4Ever/Mu-Silicium`) for UEFI silicon.
- `c12n/ios-gta4xlwifi` hardware map, LineageOS kernel/device trees for register
  truth (GPL-2.0, reference only), and `akshaynexus/iOSPlus10` for boot-log/panic
  patches and `op10tool`.

Build steps on the host (details, sizes and hashes in
[`devices/gta4xlwifi/BOOT-CHAIN.md`](devices/gta4xlwifi/BOOT-CHAIN.md)):

```sh
# 1. UEFI (Mu-Silicium + gta4xlwifi platform) -> boot image
. .venv-uefi/bin/activate
export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-
devices/gta4xlwifi/uefi/apply.sh

# 2. XNU kernel (xnu-8796.121.2 + this port's patches and drivers)
xnu/apply.sh
xnu-deps/setup.sh
make gta4xlwifi_defconfig
tools/make-kernel.sh -j8          # -> hakios-kernel

# 3. Userland from your own iPhone10,3 16.5 20F66 IPSW
SYSIMAGE=../sysimage SYSTEM=1 ALONE=1 RC=rc.launchd userland/build.sh
#    -> userland/root.apfs, userland/system.apfs

# 4. Loader identity from the same IPSW, then payload + FAT32 ESP
xnuloader/mkidentity.sh <IPSW>     # identity from DeviceTree.d22ap.im4p
make loader
python3 xnuloader/mkpayload.py -o build/payload.bin kernel=hakios-kernel \
    ramdisk=userland/root.apfs --cmdline "$(cat devices/gta4xlwifi/configs/cmdline-ipad.txt)"
python3 tools/mkesp.py build/esp build/payload.bin
```

The working boot command line is in
`devices/gta4xlwifi/configs/cmdline-ipad.txt`. Debugging goes through
`tools/gta4xltool` (wraps `op10tool` / `oneios-tool`), `tools/hkfb` (loader
fastboot over USB), and the live USB log (`usb_log=1`, `fastboot oem log` +
`get_staged`). The loader can also write a raw log at 63 MiB of userdata.

## Ground rules

- Only claim what a build, log, capture or screenshot shows. Unproven is `unknown`.
- Never commit Apple files, vendor firmware, serials, IMEIs, MACs or EFS data.
- Ask before flashing or wiping the tablet. Keep TWRP backups of Boot, Recovery,
  EFS and EFS-sec before any BOOT write. Installing the iOS root erases Android's
  user data.
- Rust for new host tools, loaders and daemons; C/C++ only where Rust cannot go
  (XNU, IOKit, vendor ABIs). No Python that ships to the device.

## Licence and credit

Port files: MIT unless a file says otherwise. Imported and reused code keeps its
own licence: Scion/HakiOS MIT with the XNU patch series under APSL-2.0,
Mu-Silicium BSD-2-Clause-Patent, Mesa MIT, Linux/LineageOS drivers GPL-2.0 as
references only. See `REFS.md`, `CREDITS.md`, `NOTICE`, `LICENSES.md` and
`THIRD_PARTY_LICENSES.md`. This is an independent research project; it is not
affiliated with or endorsed by Apple or Samsung.
