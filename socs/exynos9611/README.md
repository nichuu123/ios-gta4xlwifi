# Samsung Exynos 9611

The SoC's layer, shared by every device with this SoC: the Galaxy A51 (`a51`) and the Galaxy Tab
S6 Lite (2020) Wi-Fi (`gta4xlwifi`). A device takes it with `soc exynos9611` in its `device.conf`
and `#include exynos9611.config` in its defconfig.

| File | What |
|---|---|
| `soc.conf` | what the SoC is: cores, GPU, and each block's state |
| `configs/exynos9611.config` | what is true of the SoC whatever device it is in |
| `include/` | not written yet: the numbers each block's driver needs, once a driver exists to need them |

## The facts this layer rests on

- **Cores**: 4× Cortex-A53 (MPIDR `0x000`–`0x003`) + 4× Cortex-A73 (`0x100`–`0x103`), ARMv8.0-A.
  The tablet's `cpuinfo` reports `0xd03` and `0xd09` parts; the chipid block reports `EXYNOS9610`
  rev 3, which is what the 9611 hides behind.
- **GIC-400 (GICv2)**, `arm,cortex-a15-gic`: GICD `0x12301000`, GICC `0x12302000` (8 KiB, so
  `GICC_DIR` is at `0x12303000` even though the device tree says 4 KiB), GICH `0x12304000`,
  GICV `0x12306000`. The common tree only has a GICv3 driver: a GICv2 path is required.
- **Timer**: `arm,armv8-timer`, 26 MHz (`CNTFRQ_EL0` reads `0x018CBA80` on the live tablet),
  PPIs 13/14/11/10 level-low; MCT at `0x10040000`.
- **PSCI** 0.2 over SMC: `CPU_ON 0xC4000003`, `CPU_OFF 0x84000002`, `CPU_SUSPEND 0xC4000001`.
  `SYSTEM_RESET`/`OFF` are unproven; the fallback is PMU `SWRESET` at `0x11860400`.
- **UFS** `samsung,exynos-ufs` at `0x13520000` — not Qualcomm's, so the common `HAKIOS_UFS` does
  not apply. Downstream quirks: byte-granular PRDT, broken `REQ_LIST_CLR`, 9610-specific PHY
  calibration (`PlatformUfsLib/UfsCal.c` in the A51 repo).
- **Display**: DECON-F `0x148B0000`, DSIM `0x148E0000`; S-Boot's handover framebuffer at
  `0xCA000000` (`s3cfb.bootloaderfb=0xca000000`, 20 MiB).
- **GPU**: Mali-G72 MP3 at `0x11500000`, Bifrost arch 6.2.2. Panfrost is the open driver;
  HakiosMetal speaks to it.
- **Power**: S2MPU09 on the SPEEDY bus (`0x11a10000`) + sub-PMIC S2MPB03, DVFS through ACPM
  (`0x11820000`).
- **Connectivity**: Samsung SLSI/SCSC `scsc_wifibt@0x119c0000` — not Broadcom, so the S9's
  `brcmfmac` path does not apply; the A51's `hakios.a51wifi.c` does.

## What the A51 already solved for this SoC

`AnkitChoudhary-1/Hakios-Galaxy-A515F` runs on the same silicon and is the reference for every
block above: `S5E9611Pkg` (UEFI), `ExynosDECON`/`ExynosDSIM`, `ExynosUFSHost`, `hakios.a51gpu.c`
+ `hakios.mali.cpp`, `hakios.a51wifi.c`, `hakios.a51audio.c`, `hakios.a51battery.c`, and
`device.conf` with its `a51gpu=8 a51gpu_keep=1` bring-up values. Sources and commits: `REFS.md`.
