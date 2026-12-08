# Plan — XNU/iOS on gta4xlwifi

Approved 2026-12-08. Order matters: each gate must work before the next means
anything, and boot debugging is wired in **before** the first boot so a hang is
readable instead of guessed at.

## What the research found

- **Same SoC and same GPU:** Galaxy A51 (SM-A515F, Exynos 9611, Mali-G72 MP3) —
  boot to Home Screen on Darwin 16.5, touch + buttons, **Wi-Fi (WPA2, iOS online)**,
  **Metal works**, GLES works, ~30–50 fps. Its repo carries the two pieces this
  tablet needs most: a complete `Silicon/Samsung/S5E9611Pkg` UEFI package (with
  `PlatformUfsLib` + `UfsCal`) and `hakios.a51gpu.c` + `hakios.mali.cpp` (Panfrost
  on Mali-G72 MP3, ACPM clocks, ~7.75 ms/frame).
- **Base:** Scion — native XNU on Exynos, boot chain
  `S-Boot → BOOT shim → UEFI → xnuloader → XNU`, installed from TWRP (no fastboot,
  which Samsung lacks). It already has `socs/exynos9810`/`exynos8895`, DECON
  zero-copy, ABOX, own UFS driver and the Mali/Metal path.
- **Mali reference:** Note8 (Exynos 8895, Mali-G71): 56 fps scroll with
  `fb_dpp=1 fb_zc=1`, HakiosMetal AIR→NIR→Panfrost. S9+ gives the Mali-G72 GLES
  install path.
- **UEFI silicon:** no 9611 in upstream Mu-Silicium; `Sota4Ever/Mu-Silicium` has
  `S5E9610Pkg`, and the A51 repo has the fuller `S5E9611Pkg`.
- **This tablet's own map:** `c12n/ios-gta4xlwifi` Gate 0 (addresses, GIC-400, UFS
  quirks, panel, touch bus, PMIC), now cross-checked against the live device.

Rejected bases: HackiOS (needs a 9611 UEFI package and a fastboot the tablet does
not have), ios-sweet (SM7150/Adreno, no Mali or SLSI Wi-Fi precedent), upstream
Mu-Silicium (no 9611).

## Order

| # | Step | Repos / files / commits | Risk |
| --- | --- | --- | --- |
| 0 | **Boot debugging first**: last-boot console on userdata, USB alive through a panic, UDP 5140 console; the `gta4xltool` wrapper | `patches/bootlog/*` (iOSPlus10 `0367-negroni-bootlog.patch`, `0360-negroni-panic-usb.patch`, `README-usb.md`, `usblog.sh`), `tools/gta4xltool` | none (host side) |
| 1 | **Memory map + board**: `socs/exynos9611` (soc.conf, configs, include), device repo `devices/gta4xlwifi` (device.conf, uefi/, shim/) | Scion `socs/exynos9810` as the shape; `S5E9611Pkg` + `a51Pkg` → `gta4xlwifiPkg`; `S5E9610Pkg` for the upstream diff; Samsung DTS `exynos9610.dts` at `23f87fb` for every address | **first BOOT write (Odin/Heimdall)**; TWRP backup of Boot/Recovery/EFS/EFS-sec first |
| 2 | **Display**: DECON-F `0x148B0000` + DSIM `0x148E0000`, HX83102E 1200×2000, `fb_dpp=1 fb_zc=1` | A51 `ExynosDECON.cpp`/`ExynosDSIM.cpp`; Scion `drivers/gpu/hakios.s6e3ha8.c`; Note8 DPP zero-copy (`82dc0fa`) | panel timings; a wrong DSIM sequence leaves a black screen |
| 3 | **Storage**: Exynos UFS `0x13520000` → HFS+ root → launchd | A51 `ExynosUFSHost`/`ExynosUFSBlockDevice` + `UfsCal`; ios-sweet's persistent log ring for recovery-side reading | UFS PHY calibration per board; a bad write to `userdata` destroys Android data |
| 4 | **Touch + buttons**: Himax on **SPI** `spi@13900000` CS0; keys via `exynos_keys` | new driver from the LineageOS himax tree (`hx83102e_gta4xl.fw`); Scion `drivers/input/hakios.exynos_keys.c` | A51's Melfas driver does not apply (different bus) |
| 5 | **GPU**: Panfrost GLES first, then HakiosMetal, then PanVK/metal2vulkan | A51 `hakios.a51gpu.c` + `hakios.mali.cpp` (`a51gpu=8 a51gpu_keep=1`, ACPM clocks/temp watch); Note8 AIR→NIR; S9+ GLES | known traps: white widgets need a hardware HEVC encoder for CMPhoto; black UI means a refused Metal path — keep widgets on the CPU path until Metal covers them |
| 6 | **Wi-Fi**: SLSI/SCSC WLBT | A51 `hakios.a51wifi.c` + `hakios.a51wpa.c`; firmware from `/vendor/etc/wifi`; `leman_s620_univ` | different from S9's brcmfmac — the A51 driver is the precedent, not the S9's |
| 7 | **Audio**: ABox + RT5665 + TAS2562 | A51 `hakios.a51audio.c` as the skeleton; S9 `abox=8` path | codec init ordering over I2C |
| 8 | **Battery/thermal**: SM5713 gauge, S2MPU09 rails | A51 `hakios.a51battery.c`; Scion `hakios.pmic.c` | none beyond wrong readings |
| 9 | *Stretch*: **S Pen** (Wacom W90xx on hsi2c) as a notable feature | device tree facts in `docs/hardware.md` | optional |

## Risks stated up front

- The bootloader is **already unlocked** and Knox is spent (`warranty bit 1`), so
  unlocking costs nothing further — but every BOOT write is done with
  **Odin/Heimdall or TWRP**, never fastboot.
- Installing an iOS root **erases Android's user data**. That needs an explicit
  yes at the time, plus a full off-device backup.
- 4 GB RAM: heavy wallpapers and blurs can exhaust GPU memory.
- **No modem**: calls, SMS and mobile data are not applicable on the Wi-Fi model.
- ARMv8.0 only: `arm64` OS profile, never `arm64e`.

## Evidence rules

Every tracker status names the phone model, the build, the date and the log line or
observation. A build or host test never marks an area `works`. Images and videos
are uploaded only after the user sees the file and caption.

## Where this stands (2026-12-08)

- **Base**: the tree is Scion's (`Scion-Project/scion-kernel`, every commit an ancestor) with this port on
  top; `socs/exynos9611` and `devices/gta4xlwifi` are in `devices/manifest.conf` and pass
  `tools/hakios-device.py check`.
- **Step 0**: done host-side — the boot-log/panic-over-USB patches, the usblog listener and
  `gta4xltool` (`doctor`, `bootlog`, `dtb`) are in the tree.
- **Step 1**: the firmware **compiles**. `devices/gta4xlwifi/uefi/apply.sh` onto Mu-Silicium (EDK2, CLANGPDB,
  LLVM 23.1.6) gives `PROGRESS - Success`, 62 images verified, and `Mu-gta4xlwifi.img` (2,238,464 bytes, boot
  image v2, page 2048) whose DTB section is this tablet's own Samsung DT table, byte-identical. Two real
  failures came out of it and are fixed in the tree (missing Mono for EDK2's NuGet step; HakiOS's
  `UsbDeviceBridgeDxe`, which upstream does not have and which is now ported into
  `devices/gta4xlwifi/uefi/files/Silicon/Silicium/`, so the firmware publishes Qualcomm's USB device protocol
  over Samsung's USBFN driver — 63 images verified, FVMAIN 99 % full). Nothing of that has been tried on real
  USB hardware. `devices/gta4xlwifi/uefi/README.md` has the details.
- **Not** done: nothing written to the tablet, no BOOT write, no flash. Next: TWRP backups of
  Boot/Recovery/EFS/EFS-sec, then the first BOOT write with Odin/Heimdall — each after an explicit yes.
- **The payload and the userland now exist on the host** (2026-12-08). `xnu/apply.sh` (Scion-Project/xnu at
  `745c2ea` + 130 drivers) and `xnu-deps/setup.sh` gave a kernel build: `hakios-kernel`, 15,525,248 bytes,
  Mach-O 64-bit arm64, `kernel.ver=2.1.13-scion-darwin22.5-exynos9611-gde83888c-dirty`. The board's config was
  corrected first: `configs/common_defconfig` is the Galaxy S9's, so `devices/gta4xlwifi/configs/gta4xlwifi.config`
  now turns off every part this tablet does not have (S6SY761/Goodix touch, BCM4361 Bluetooth, BRCMFMAC/ath11k
  Wi-Fi, MAX98512/ABox audio, the S6E3HA8 panel, Adreno, MAX77705, haptic, modem/QMI, microSD, PCIe, virtio), leaving
  17 drivers: UFS, EXYNOS_DPU, MALI, BUTTONS, EXYNOS_KEYS, SOCINFO, BT, BATTERY, CPUFREQ, PERFCTL, THERMAL, PMIC,
  EXYNOS_TMU, EXYNOS_POWEROFF, EXYNOS_HSI2C, EXYNOS_SPI, EXYNOS_ACPM. `sysimage/unpack.sh` on the user's own
  16.5 20F66 iPhone10,3 IPSW (6,165,698,198 bytes) and `REST=1 userland/build.sh` gave `root.apfs` (4 MiB) and
  `system.apfs` (2,638,110,720 bytes: 44,402 files + the 2.6 GB arm64 dyld shared cache). The loader was built from
  the IPSW's own device tree (`identity.h`, 186,040 bytes decoded), and `build/esp.img` is a 64 MiB FAT32 with
  `\EFI\BOOT\BOOTAA64.EFI` + `\EFI\hakios\payload.bin`. The firmware's FD grew to 3 MiB (FVMAIN_COMPACT now 15 %
  used, 2.65 MB free) so modules fit. `devices/gta4xlwifi/BOOT-CHAIN.md` has every size, SHA-256 and command.
- **Not** started: the XNU drivers for this board's own parts (DECON-F/DSIM, UFS calibration, Himax touch, SLSI
  WLBT, RT5665/TAS2562 audio, SM5713/S2MPU09 power). The kernel in the payload has the S9's drivers for those
  subsystems, which do not answer this board's registers: a boot now would reach XNU and stop early, not SpringBoard.
