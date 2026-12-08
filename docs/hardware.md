# Hardware map — gta4xlwifi (SM-P610, Exynos 9611)

Read from the tablet over adb (recovery, LineageOS 23.2 / Android 16, build
`P610XXS7FYD1`) on **2026-12-08**, and cross-checked against Samsung's own base
device tree (`arch/arm64/boot/dts/exynos/exynos9610.dts`, reused for the 9611)
and the Gate 0 map in `c12n/ios-gta4xlwifi`. No serials, MACs or calibration data
are recorded here.

## Identity

| | |
| --- | --- |
| Model | SM-P610 (Galaxy Tab S6 Lite 2020, **Wi-Fi only**; LTE sibling SM-P615 is `gta4xl`) |
| Codename | `gta4xlwifi`, board family `gta4xl`, platform `universal9611`, `ro.hardware=exynos9611` |
| SoC | Exynos 9611 (chipid reports `EXYNOS9610` rev 0x3) |
| Bootloader | `P610XXS7FYD1`, SWREV 7, **unlocked** (`device_state=unlocked`, verified boot orange, warranty bit 1), `fastbootd=false`, Odin/Heimdall only |

## CPU, interrupts, timer

| | |
| --- | --- |
| CPUs | 4× Cortex-A53 (`0xd03`, MPIDR 0x0–0x3) + 4× Cortex-A73 (`0xd09`, 0x100–0x103) |
| ISA | ARMv8.0-A: no ARMv8.1 PAN, no ARMv8.3 PAC → `arm64` OS profile, `CONFIG_XNU_NATIVE_PAN=n` |
| GIC | **GIC-400 (GICv2)** `arm,cortex-a15-gic`: GICD `0x12301000`, GICC `0x12302000` (8 KiB, GICC_DIR `0x12303000`), GICH `0x12304000/0x2000`, GICV `0x12306000/0x2000` |
| Timer | `arm,armv8-timer`, 26 MHz (`0x018CBA80`), PPIs 13/14/11/10 level-low; MCT `mct@10040000` (`samsung,exynos4210-mct`) |
| PSCI | `arm,psci`, method `smc`: CPU_SUSPEND 0xC4000001, CPU_OFF 0x84000002, CPU_ON 0xC4000003; SYSTEM_RESET/OFF unproven, fallback PMU SWRESET @ `0x11860400` |
| UART | `samsung,exynos-uart`, debug UART `0x13820000` (ttySAC0) — **not** PL011 |

## Memory and storage

| | |
| --- | --- |
| RAM | 4 GB LPDDR4X, 3,776,424 kB visible to Android; banks `0x80000000`, `0xC0000000`, `0xE1900000`, `0x880000000` |
| Storage | **UFS 2.1** `ufs@0x13520000` (+`ufs-srpmb`), `samsung,exynos-ufs`; device tree pinctrl `13520000.ufs`; LUNs `sda`–`sde` |
| Size | 64 GB (124,928,000 × 512 B); `userdata` ≈ 52 GiB (`sda32`) |
| Partitions | boot `sda12`, recovery `sda13`, dtbo `sda10`, vbmeta `sda22`, super `sda25`, userdata `sda32` |
| UFS quirks | PRDT byte-granular, broken REQ_LIST_CLR, 9610-specific PHY calibration (see `PlatformUfsLib/UfsCal.c` in the A51 repo) |

## Display

| | |
| --- | --- |
| Blocks | `disp_ss@0x14810000`, **DECON-F `decon_f@0x148B0000`** (`samsung,exynos9-decon`, IRQ SPI 199), DSIM `0x148E0000` |
| Panel | **Himax HX83102E** TDDI, 1200×2000 TFT LCD, 10.4" |
| Framebuffer | S-Boot handover at `0xCA000000`, 20 MiB (`exynos,fb_rmem`, `s3cfb.bootloaderfb=0xca000000`) — the early-console target |
| S-Boot console | `console=ram`, `sec_disp_log=0x100000@0x91286000` |

## GPU

| | |
| --- | --- |
| GPU | **Mali-G72 MP3**, Bifrost arch 6.2.2 r0p1, `mali@11500000`, kernel DDK r38p1 (`Probed as mali0`) |
| PM domain / rails | `pd-g3d`, `vdd_g3d`, DVFS `dvfs_g3d` through ACPM |
| Open driver | Mesa **Panfrost** (GLES); PanVK for Vulkan; HakiosMetal (AIR→Panfrost) for Metal |
| Reference | A51 (same GPU): Panfrost GLES 3.1, ~7.75 ms/frame, ACPM clocks; Note8 (Mali-G71): 56 fps with DECON `fb_dpp=1 fb_zc=1` |

## Input

| | |
| --- | --- |
| Touch | **Himax** `sec_touchscreen` on **SPI** `spi@13900000` CS0 (`himax_ts@0`), IRQ GPA0-0, reset GPG1-4, panel coords 1200×2000, firmware `tsp_himax/hx83102e_gta4xl.fw` |
| S Pen | **Wacom W90xx** `wacom@56` on `hsi2c 0x11D40000` (i2c-8 addr 0x56) — notable feature, stretch goal |
| Buttons | `gpio_keys` (power, volume) via `exynos_keys` |

## Audio

| | |
| --- | --- |
| Block | **ABox** (`abox_rmem` `0xE9400000`, 40 MiB, IOMMU domain) |
| Codec | **RT5665** `rt5665 6-001b` (I2C) |
| Amp | **TAS2562** `tas2562 7-004c` (I2C 7) |
| Mic | DMIC absent (`no DMIC1`) |

## Power

| | |
| --- | --- |
| PMIC | **S2MPU09** (`speedy@11a10000` bus), sub-PMIC S2MPB03 `s2mpb03@56` |
| Charger / gauge | **Silicon Mitus SM5713** (`sm5713@49`), USB-PD `usbpd-5713@33` |
| Battery | 7040 mAh (`CHARGE_FULL_DESIGN=7040000`), `power_supply/battery` gives real mV/mA/% |

## Connectivity

| | |
| --- | --- |
| Wi-Fi + BT | **Samsung SLSI/SCSC** `scsc_wifibt@119c0000`, `slsi_wlan` / `wlbt`, platform `leman_s620_univ`, firmware in `/vendor/etc/wifi`; `wlan0`, `wlan1`, `p2p0`. **Not Broadcom** |
| Modem | **None** — `ro.radio.noril=true`. Calls, SMS, mobile data: not applicable |
| Sensors | SSP hub (`ssp_sensor`) + accelerometer, gyro, light, grip (ABOV A96T3x6), magnetometer |
| USB | `usb@13200000` DWC3 (USB 3), USB-C |

## Notes for the port

- Samsung has no `fastboot boot`: the boot chain is
  `S-Boot → BOOT (shim) → UEFI → xnuloader → XNU`, written with Odin/Heimdall or
  from TWRP. The S9 (Scion) uses the same shape.
- The tablet is ARMv8.0: an `arm64` OS profile (`ipados-17.7.x` / iOS 16.5
  `iPhone10,x` both fit), never `arm64e`.
- Only one of the 9610/9611 device-tree sources is authoritative for register
  values: Samsung's `exynos9610.dts` in the LineageOS 23.2 kernel tree.

## Read from the tablet's own device tree (2026-12-08)

`boot` (`sda12`) and `dtbo` (`sda10`) were pulled read-only from the running recovery and parsed. The base
DTB is `samsung,exynos9610` (`dtb-hw_rev` 0–0xff); `dtbo` holds five Samsung DT-table blobs, each with the
board overlays (`fragment@model`, `fragment@lcd`, the pinctrl fragments). Nothing from those images is
distributed with this repository; the facts below are what they say.

| | |
| --- | --- |
| RAM (`/proc/iomem`) | `0x80000000-0xBAAFFFFF`, `0xC0000000-0xDFFFFFFF`, `0xE1900000-0xFFFFFFFF`, `0x880000000-0x8FFFFFFFF` |
| `sec_debug_magic` | `0x80000000` + `0x1000` |
| `seclog_mem` | `0xC0000000` + `0x80000` |
| `abox_rmem` | `0xE9400000` + `0x2800000` |
| `modem_if` | `0xED000000` + `0x8A00000` — reserved by the firmware even though this board has no modem |
| `cp_ram_logging` | `0xF5A00000` + `0x1E00000` |
| `gnss_if` | `0xFB000000` + `0x800000` |
| `chub_rmem` | `0xFD000000` + `0x80000` |
| `debug_snapshot` | `0xF9000000` (`ess_setup=0xf9000000`), pstore for the loader's log |
| `sec_*` logs | `sec_avc_log` `0x40000@0x91202000`, `sec_tsp_log` `0x40000@0x91244000`, `sec_disp_log` `0x100000@0x91286000`, `sec_debug_next` `0x800000@0x91388000` |
| Secure camera | `0xE1900000` + `0x2000000` (`hx83102e` `secure_mem_info`) |
| Panel timing | `hx83102e`: `resolution = <0x4b0 0x7d0>` (1200×2000), `size = <135 226>` mm, h-porch 10/10/10, v-porch 18/60/4, `dsi-hs-clk` 1030, `dsi-escape-clk` 16, 4 data lanes, `pmsk = <2 0x13d 2 0>`, refresh 60 Hz |
| Panel power | `decon_board_hx83102e`: `gpio_con`, `gpio_ldo_en`, `gpio_buck_en`, `gpio_lcd_rst`; enable = LDO on, 5 ms, BUCK on, 5 ms; reset = high, 5 ms, low, 1 ms, high, 60 ms; the init sequence itself is in the overlays, not in this table |
| Buttons | `gpio_keys`: `KEY_VOLUMEUP` `gpa1-5`, `KEY_VOLUMEDOWN` `gpa1-6`, `KEY_POWER` `gpa1-7`, all active low (`samsung,pin-function = 0xf`) |
| Touch | `himax_ts@0` on `spi@13900000` CS0: `himax,panel-coords = <0 0x4b0 0 0x7d0>`, `himax,project_name = "GTA4XL" "P615"`, `himax,fw-path = "tsp_himax/hx83102e_gta4xl.fw"` |

`devices/gta4xlwifi/uefi/files/Resources/Configs/gta4xlwifi.toml` takes the boot-image layout from that
same boot partition (header v2, page 2048, base `0x10000000`, kernel `0x10008000`, ramdisk `0x11000000`,
tags `0x10000100`), and
`devices/gta4xlwifi/uefi/files/Platforms/Samsung/gta4xlwifiPkg/Library/MemoryMapLib/MemoryMapLib.c` is
this table turned into the firmware's map.
