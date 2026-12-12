# gta4xlwifi — the boot chain, and what of it exists today

`S-Boot → BOOT (boot image) → UEFI (SILICIUM_UEFI.fd + BootShim) → xnuloader → XNU`

The chain is built end to end on the host. **None of it has run on the tablet**: nothing has been
written to the BOOT partition, no partition has been created, and no image has been flashed. Every
file below is the output of a build on this machine, and each is checked by size and SHA-256, not by
a boot.

## The four files

| File | Bytes | SHA-256 | What it is |
| --- | --- | --- | --- |
| `uefi/Mu-gta4xlwifi.img` | 3,287,040 | `4c9d8fcc9a674f5c80e9d2e9e027ef0d9e629fb0d1e49264e9edd76305012e0a` | Android boot image v2: BootShim + `SILICIUM_UEFI.fd` (3 MiB FD), this tablet's own Samsung DT table (`d7b7ab1e…`) in the DTB section. `devices/gta4xlwifi/uefi/apply.sh`. |
| `build/esp.img` | 67,108,864 | `719e2657ced025c24e683c24128b3fe883f1657babcc6637f7a7ddfb21c3339e` | FAT32, label `HAKIOS`, 64 MiB: `\EFI\BOOT\BOOTAA64.EFI` (the loader, 158,720 B) and `\EFI\hakios\payload.bin` (15,382,312 B). `tools/mkesp.py` + `mkfs.vfat`/`mcopy`. |
| `userland/root.apfs` | 4,194,304 | `51e4b686bf7bf37b524952f4c1a5e5d2578a3695b910e5732733176196aa03f3` | The writable root (1,024 blocks of 4,096; 598 free). |
| `userland/system.apfs` | 2,638,110,720 | `81bdc6fb346c7906e0267674e84e37ed50363ac5244ff7fda6ba21eb7838bb26` | The Darwin system: 44,402 files (3.1 GB) chosen out of the IPSW's root filesystem, plus the OS cryptex, the App cryptex and the arm64 dyld shared cache (2.6 GB, 43 files). |

The kernel itself is `hakios-kernel` (15,382,104 B, Mach-O 64-bit arm64, SHA-256
`8a22aa399abf5194283bfeeebef0363515c11e36bbb73d4e8f5c6e585ad9f5a9`, `kernel.ver=2.1.13-scion-darwin22.5-exynos9611-gc0568f3b-dirty`).
It is inside `payload.bin` (SHA-256 `c1aa4950e5fc14ad8096828f0917b80ac8b87540508b75982f2ce2bcc4483a6b`), so `build/esp.img` carries it.

## How the parts are made

```sh
# the firmware (uefi/ = Mu-Silicium; see uefi/README.md)
. .venv-uefi/bin/activate
export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-
devices/gta4xlwifi/uefi/apply.sh

# the kernel: Scion-Project/xnu at the ios-16.5 profile's commit + 130 drivers
xnu/apply.sh            # (a local clone of the fork will do: XNU_FORK_URL=file://…/xnu-src/fork-745c2ea772bd)
xnu-deps/setup.sh       # theos cctools + iPhoneOS16.5.sdk, mig/tcsh/unifdef, the two static libs
make gta4xlwifi_defconfig
make kernel             # -> hakios-kernel

# the userland: Apple's own files, out of the user's IPSW, into APFS images
sysimage/unpack.sh <iPhone10,3,iPhone10,6_16.5_20F66_Restore.ipsw>   # 6,165,698,198 bytes
REST=1 userland/build.sh

# the loader (identity from the IPSW's DeviceTree.d22ap.im4p) and the payload
xnuloader/mkidentity.sh <the same IPSW>
make loader
python3 xnuloader/mkpayload.py -o build/payload.bin kernel=hakios-kernel \
    --cmdline "cpus=4 ufs=2 touchscreen=1 wifi=1"
python3 tools/mkesp.py build/esp build/payload.bin
```

The IPSW itself is **not** in this repository and never will be (it is Apple's). `sysimage/ipsw/`
is git-ignored; `sysimage/unpack.sh` refuses any file whose size is not 6,165,698,198 bytes, because
that is the only build (`16.5`, `20F66`, `iPhone10,3/10,6`) whose files the tree is written to select.
It came from `https://updates.cdn-apple.com/2023SpringFCS/fullrestores/032-85130/…` (the URL
api.ipsw.me/v4/device/iPhone10,3 gives for 16.5 20F66; it is unsigned, which does not matter for files
read out of it).

## What an install would do on the tablet

Four writes, in this order, each one a chance to stop:

1. **Backup first** (TWRP): `Boot`, `Recovery`, `EFS`, `EFS-sec` — read twice, hashed twice.
2. **BOOT**: `Mu-gta4xlwifi.img` into the `boot` partition. This is the first write to the tablet and
   it needs an explicit yes at the time. S-Boot starts it; a wrong image leaves a tablet that boots
   nothing until TWRP writes a good `boot` back.
3. **A FAT partition**: `build/esp.img` needs a FAT volume the firmware's own `Fat.inf` + `UfsDxe`
   can mount (the DXE set has DiskIo, PartitionDxe, UfsDxe, Fat and BdsDxe). The tablet has no ESP, so
   this is one new partition — carved off the end of `userdata`, which destroys Android's user data
   there and must be an explicit yes with a backup.
4. **The Darwin partition**: `root.apfs` and `system.apfs`, written by the guarded writer, read back
   and compared (`docs/install.md`: rules 1–7).

Until 2–4 have happened, `make esp`'s tree and the images are host artifacts, and that is all they
are.

## What is still missing before SpringBoard

The kernel compiles and links for this board, with 17 drivers built in. The parts this tablet needs
that **have no driver in this tree** (so a boot now would reach XNU and stop early, or run without
them):

| Part | State |
| --- | --- |
| Display (DECON-F `0x148B0000` + DSIM `0x148E0000`) | `hakios.exynos_dpu.c` is the Galaxy S9's (Exynos 9810) DECON; the 9610's DECON-F register map is not in it. The panel driver (`hakios.s6e3ha8.c`) is the S9's panel, not this tablet's Himax HX83102E. |
| Touch (Himax HX83102E on SPI `0x13900000` CS0) | no driver; `S6SY761` (S9) and `GOODIX` are the only touch drivers in the tree and neither is this panel |
| UFS (`0x13520000`) | `hakios.ufs.c`/`hakios.ufshc.c` are the S9's Exynos UFS host; the 9610's UniPro/PHY calibration (the A51's `UfsCal`) is not carried over |
| GPU (Mali-G72 MP3) | `hakios.mali.c` is built in; it is the Exynos 9810's ACPM/Mali path and has not been tried on a 9611 |
| Wi-Fi/BT (SLSI/SCSC `0x119c0000`) | no driver (the A51's `hakios.a51wifi.c` is the precedent, not ported) |
| Audio (ABox + RT5665 + TAS2562) | not built: no RT5665/TAS2562 driver |
| Power/fuel (SM5713, S2MPU09) | `hakios.pmic.c` is the S9's; the board's rails/gauge are not modelled |

Each of those is a real port against the A51 (same SoC) — `refs/hakios-a51` has the drivers in
`hakios.a51gpu.c`, `hakios.a51wifi.c`, `hakios.a51audio.c`, `hakios.a51battery.c` and the UEFI-side
`ExynosUFSHost`/`UfsCal`. Nothing above is claimed to work: the tablet has never run any of it.

## The 9611's numbers, and why the first kernel was wrong

A build with `CONFIG_SOC=exynos9611` and no `socs/exynos9611/include/hakios.<soc>_soc.h` does not fail: `sys/hakios.exynos_soc.h`
falls back to the **9810's** header ("those kernels take the 9810's numbers to compile"). The first kernel this port built
therefore had the Galaxy S9's blocks baked in — DECON `0x16030000`, UFS `0x11120000`, PMU `0x14060000`, and the keys on
GPA0/GPA2 rather than this board's GPA1. Nothing would have caught that but a boot log.

`socs/exynos9611/include/hakios.exynos9611_soc.h` now gives the 9611's own numbers, each with where it came from (the
firmware package `S5E9611Pkg`, this tablet's map in `docs/hardware.md`, or the A51's 9611 drivers):

| Block | 9611 | Source |
| --- | --- | --- |
| UFS 2.1 HCI / vendor / UniPro / M-PHY PMA | `0x13520000` / `0x13521100` / `0x13510000` / `0x13524000` | `S5E9611Pkg` |
| USB DWC3 / controller | `0x13200000` / `0x131D0000` | `S5E9611Pkg` |
| PMU | `0x11860000` | `S5E9611Pkg` |
| CMU TOP / FSYS / USB | `0x12100000` / `0x13400000` / `0x13030000` | `S5E9611Pkg` |
| SYSREG FSYS (+ UFS coherency at `+0x700`) | `0x13410000` | `S5E9611Pkg` (coherency offset derived from the 9810's pair) |
| DECON-F / DSIM0 | `0x148B0000` / `0x148E0000` | tablet DT, A51 |
| Mali-G72 MP3 | `0x11500000` | tablet DT |
| keys' bank | GPA1 (`0x040`) | tablet DT: keys on `gpa1-5/6/7` |

Two things the header deliberately does **not** answer, and the code respects:

- **DECON-F's register map is not the 9810's.** The driver in the tree writes `GLOBAL_CONTROL`/`IDMA`/`DPP`; the 9611 is
  programmed through `VIDCON`/`WINCON`/`VIDOSD` (A51's `ExynosDECON.h`). The header names the base and sets
  `HAKIOS_SOC_HAS(DECON_PA) 0`, so the driver keeps its hands off it.
- **The 9611's PMU has no verified offset for the UFS PHY.** `hakios.ufshc.c` used to read `EXYNOS_UFS_PMU_PHY_PA`
  unconditionally; it now compiles that step out when the SoC does not define the address (`EXY_NO_PMU_PHY`), because the
  loader has already brought the PHY out of isolation.

What this build has in it, then: **UFS, SOCINFO, EXYNOS_POWEROFF, BUTTONS, EXYNOS_KEYS**. Everything else that is the 9810's alone (DECON,
Mali/ACPM, PMIC/fuel gauge, TMU/thermal/DVFS, HSI2C/SPI, keys, touch, audio, modem, Wi-Fi) is off in
`devices/gta4xlwifi/configs/gta4xlwifi.config`, each with the reason, so that a first boot reads a 9611 register map rather
than another SoC's.

### The keys, ported

`hakios.exynos_keys.c` knew two banks — GPA0 for volume and Bixby, GPA2 for power — which is the Galaxy S9's arrangement.
This tablet puts all three keys on **GPA1** (pins 5, 6, 7). The driver now takes the banks and the pin table from the SoC
header (`EXYNOS_KEYS_BANK_A/B`, `EXYNOS_KEYS_ALL_ON_BANK_A`), with the 9810's arrangement as the default so every other
board builds unchanged, and the per-minute summary walks this board's table instead of indexing four fixed keys. Pins and
active-low level are the tablet's own DT (`gpa1-5` volume up, `gpa1-6` volume down, `gpa1-7` power).

Next, in this order: DECON-F as an A51-derived driver (its `VIDCON`/`WINCON` map, not the 9810's), the Himax HX83102E
touch driver on SPI `0x13900000`, the A51's `UfsCal` for this board's PHY, then Mali/ACPM and the SLSI Wi-Fi.

## First kernel boot on the tablet (9 December 2026)

The loader reached the kernel, and the kernel ran. Evidence: the loader's live log over USB
(`fastboot oem log` + `get_staged`), 19,213 bytes, ending at `cpu_start() cpu: 0` after
`bsd_init`, `IOKit`, `MiniIOMobileFramebuffer` and `pe_arm_init_interrupts`.

The blocker was `osfmk/arm64/hakios_start_checkpoint.h`: `LOADER_CHECKPOINT n` compared the
slot's checkpoint word with `n` but never tested it for 0, so a normal boot (0) fell through and
returned to the loader at checkpoint 1, and every requested checkpoint was skipped. Adding
`cbz x10, 1f` fixed it; the kernel then ran `[c10][c11][c30]...[c19]` and into `bsd_init`.

The kernel then waits for a root device: the payload had no ramdisk (`ramdisk 884274000..884273fff`,
empty). Next: `ramdisk=userland/root.apfs` with `rd=md0`, plus `loader_return_after` so a waiting
kernel hands control back.

Also found: `fastboot stage` of a 19 MB payload wedges the loader's USB stack (no answer after
the transfer starts); keep the staged payloads smaller, or write the ESP from recovery.

## The APFS root mounts; launchd is what is missing (9 December 2026)

With `ramdisk=userland/root.apfs` and `rd=md0` the kernel mounted it:

    BSD root: md0, major 1, minor 0
    apfs: volume 0 "redwood" of container 0 (at 0 MB): 510 files, 66 directories, 340 blocks of 4096 used
    bsd_init: calling mountroot_post_hook
    panic: Process 1 exec of /sbin/launchd failed, errno 2

So the chain works end to end up to `execve("/sbin/launchd")`, and `root.apfs` is only the
4 MB test root "redwood", without launchd. The real root is `system.apfs` (2.64 GB), which is
`md0`/the root in Scion's layout and must live on flash (`system_apfs=ufs_SYSTEM`) because it
does not fit the 63 MiB payload. That needs a GPT partition named SYSTEM.

Second fault fixed: the return stubs executed `msr PAN, #0` / `msr UAO, #0`, which do not exist
on a Cortex-A53/A73 (ARMv8.0), so the return after a panic faulted again with
`Undefined kernel instruction: pc=0xa1002004 instr=d500409f`. They now check
ID_AA64MMFR1/2 first (`cpu_has_pan`, `cpu_has_uao`).

## iOS runs on the tablet (9 December 2026)

With a SYSTEM partition on the flash, `system.apfs` as the root and process 1 handed to Apple's
launchd, the tablet ran iOS to the window server. The evidence is the loader's live log over USB
(`fastboot oem log` + `get_staged`, 221,368 bytes):

    -- the system image on /dev/ufs_SYSTEM as the root --
    [ ok ] mount the system image read only
    [ ok ] the system image is the root, this image on /redwood
    Darwin 22.5.0 iPhone10,3
    memory 2016 MB, page size 16384, 1 cpu
    ...
    backboardd[16:209] [Display] StartWindowServer: initial screen size:{1125, 1875} scale:3
    backboardd[16:209] [Display] StartWindowServer: main display info:...LCD 1125x1875>
    backboardd[16:209] [Common]       window server ready in 6.55791s. overall 9.25689s
    hakios: window server hooks installed

`IOMobileFramebufferCreateDisplayList: All Display Instances enumerated successfully - FB Count = 1`,
and SpringBoard's own hooks report the status bar, activation, battery and the lock screen. No
panic. The framebuffer is the one the firmware left on the panel
(`initialize_screen: b=CA000000, w=000004B0, h=000007D0, r=000012C0`), 1200x2000 at 3x.

### The table the tablet really has

This phone's GPT is in **4 KiB blocks**: the header is in block 1 (byte 4096) and the table in
blocks 2..5, so a read of 512-byte block 1 finds zeros. 32 entries, `userdata` last, ending 1275
blocks short of the last usable block -- which `tools/userdata-carve.py` used to refuse (it wanted
userdata to reach the end). It takes that table now, in `--wipe` mode: the new partition ends where
userdata did and the 1275 blocks stay free. Two entries change and nothing else:

| entry | was | now |
| --- | --- | --- |
| 32 `userdata` | lba 1931008..15614719 | lba 1931008..14828031 (49.20 GiB) |
| 33 `SYSTEM` | -- | lba 14828032..15614719 (3.001 GiB), type APFS container |

Both copies were sealed (table CRC then header CRC), written (table before header, primary then
backup) and read back byte for byte. The originals of both copies are kept in
`~/gta4xlwifi-backups/gpt/`. Under Android's kernel the new entry is `sda33`.

`system.apfs` (2,638,110,720 B) was streamed into the unit at 512-byte LBA 14828032 (57,922 MiB,
`dd bs=1M seek=57922`) and read back: SHA-256 `81bdc6fb346c7906e0267674e84e37ed50363ac5244ff7fda6ba21eb7838bb26`, equal.

`root.apfs` is now the ALONE build (`ALONE=1 RC=rc.launchd userland/build.sh`): init is its
`/sbin/launchd`, and its `etc/rc` is `exec /sbin/launchd.darwin`, which exists on the system
volume. Payload command line:

    bootcpu=1 cpus=4 ufs=2 wifi=1 early_log=1 usb_log=1 rd=md0 system_apfs=ufs_SYSTEM
    loader_return_after=120 -v

### The wall of text and the freeze (9 December 2026)

The screen filled with

    process lsd[33] denied attempt to escape CPU monitor (missing required entitlement).

once a second, and the run stopped around `[  149.542907]`. Neither was a fault of the kernel:

- **The line is a warning.** `osfmk/kern/task_policy.c` (`proc_set_task_ruse_cpu`) clamps a
  requested per-thread CPU limit to the global caps and only prints. The caps are
  `max_cpumon_percentage` (50) and `max_cpumon_interval` (180 s) unless the boot-args or the
  device tree say otherwise, and lsd asks for more. `max_cpumon_percentage=100
  max_cpumon_interval=86400` takes the line away (seen: 0 occurrences in the next run).
- **The stop was the loader's own budget.** `loader_return_after=120` is how long the kernel is
  given the core: 120 s after the kernel started (about 30 s after power on) the loader takes it
  back, and nothing runs after that. `149.542907` is that moment. With 420 the same boot was alive
  at 151 s and still going -- `cputop: 151 s: 67% in all: SpringBoard[7] 30% backboardd[16] 20%
  chronod[31] 7%` -- with SpringBoard, Spotlight, ContextService and runningboardd in it. The
  image now says 86400 (a day); the log of a running kernel can be read meanwhile (`oem log` +
  `get_staged` work while the kernel runs, so the return is not needed to get a log).
- `-v` is off now, so the panel is not covered in text while it boots.

### One CPU, and the PSCI version

`cpus=4` still gives `hw.ncpu: 1`. The loader lists only cores that PSCI says are off, and on
this tablet every call answered `0xFFFFFFFF`:

    core 2 is not off (the firmware says 4294967295): not the kernel's to take
    cores for the kernel, in the order it takes them: 1

The function asked for was `PSCI_AFFINITY_INFO` in its 64-bit form, `0xC4000004`, which is
PSCI 1.0. The Exynos 9611's own tree (`refs/unixnu-exynos9611/dts/exynos9611.dtsi`) says
`compatible = "arm,psci-0.2"`: in 0.2 the same functions are the 32-bit
`0x84000004`/`0x84000003`, and the 64-bit form answers `NOT_SUPPORTED`. So the next try is the
32-bit IDs (both in `xnuloader/ufs_service.c`'s `psci_call` users and in the kernel's
`psci_smp.c`), with the entry point below 4 GB -- which the kernel already arranges with a
trampoline for the Galaxy A51.

### What is still open

- **Only one CPU.** `hw.ncpu: 1` with `cpus=4`: the other three cores do not come up yet.
- **The panel is the firmware's framebuffer.** DEcon is not a driver yet, so nothing of the port
owns the display; the window server draws into the address the bootloader left scanning out.
- **Touch, Wi-Fi, audio** are the same list as before: Himax HX83102E on SPI `0x13900000`, SLSI
  Wi-Fi at `0x119c0000`, RT5665/TAS2562.
- **Reading the framebuffer through `oem peek` wedges the loader.** A peek of `0xca000000` left
  the device enumerated in `fastboot devices` but answering nothing; a power cycle is needed to
  get the cable back. The log above was taken before that, so a screenshot this way is not yet a
  reliable check -- do it from a driver, or one 4 KB peek at a time.
- A JB image and a data volume on the flash are still the S9's (`root_apfs=`, `var_hfs=`); this
  tablet boots the system image alone, from RAM, with `/private/var` in memory.

## The home screen (9 December 2026)

The tablet reached SpringBoard: the home screen was on the panel, with the status bar. The owner saw it.
With the ESP `41272df0…` that has `loader_return_after=86400` and no `-v`, the run does not end at 149 s.

What the owner found at the home screen, and what each one is:

| What it does | Why |
| --- | --- |
| Battery shows red (low) | There is no fuel gauge driver. `hakios.battery.c` only reads a cache that the Qualcomm firmware fills (redwood's PM7325). This board's gauge is the SM5713 at I2C 0x49 (`refs/kernel-gta4xl/drivers/battery_v2/sm5713_fuelgauge.c`), and this SoC has no HSI2C driver yet. iOS gets no readings, so it draws the empty battery. |
| Touch does nothing | There is no Himax HX83102E driver. The panel's touch controller is on SPI `0x13900000` CS0; `CONFIG_TOUCHSCREEN` is not set, so `/dev/hakios-touch` has no producer. |
| Volume and power keys do nothing | The keys driver is built in (`CONFIG_HAKIOS_EXYNOS_KEYS=y`, GPA1 pins 5/6/7) but it only starts with `exynos_keys=1`, and the running command line did not have it. `build/esp.img` `f21cfc109…` adds it. |
| Power press does not sleep or wake; a minute later the screen is black but lit | There is no backlight, panel-power or sleep/wake control. The display is still the loader's framebuffer: iOS blanks its own image and nothing turns the light off or brings the image back. |
| Then a wall of text starting `== KERNEL LOG ==` | That is the loader, not iOS: `echo_kernel_log()` (`xnuloader/log.c`) prints the last run's kernel log on the console after the kernel has returned. So the kernel had ended; the log it printed is the one to read. |

Next, in order: `exynos_keys=1` (built, needs flashing), the HX83102E touch driver on SPI, the SM5713
gauge with the 9611 HSI2C bus, and panel/backlight control for sleep and wake.

## The touch screen (9 December 2026)

`drivers/input/touch/hakios.hx83102.c` is the port of the panel's touch controller, a Himax HX83102E. It is built
into the kernel and stays off until `hx83102=1`, so it cannot change a boot that does not ask for it.

Where each number comes from:

| What | Value | Source |
| --- | --- | --- |
| SPI master | `0x13900000`, FIFO 64, mode 0 | the tablet's DT: `spi_6`, `USI_PERI_SPI0` |
| USI mode word | `0x10011030` (2 = SPI) | the tablet's DT: `usi_peri_spi_0` |
| Bus pins | `gpp2-0..3` function 2, at `0x139B0000` + `0x040` | the tablet's DT: `spi6_bus` |
| Reset | `gpg1-4`, at `0x139B0000` + `0x0E0` | the tablet's DT: `himax,rst-gpio` |
| IRQ | `gpa0-0`, at `0x11850000` + `0x020` | the tablet's DT: `himax,irq-gpio` |
| Report layout | 4 bytes a finger (x, y, high byte first), the finger count four bytes from the end | Samsung's GPL driver, `himax_parse_report_points` |
| Protocol | write `F2 <cmd> <data>`, read `F3 <cmd> 00` then the bytes; a register read writes the address to command `0x00`, `0x0C=0`, then reads command `0x08` | Samsung's GPL driver, `himax_platform_SPI.c`, `himax_ic_HX83102.c` |

The driver's four steps are in its log: 1 map and report the registers, 2 power the bus, reset the chip and read its ID
and firmware versions, 3 one report as raw bytes, 4 watch the IRQ pin and post fingers to `/dev/hakios-touch`.

## The touch chip was silent because of the SPI clock's phase (9 December 2026)

For the first time the drivers ran on the tablet. `build/esp.img` `1d0902ff…` was written to `userdata` from Lineage
recovery, read back with the same SHA-256 and booted, and its log (`fastboot oem log` + `get_staged`, 226,131 bytes)
says what the new code found:

    exynos_keys: power: bank 0x40 pin 7, CON 0 (input), released
    exynos_keys: volume-up: bank 0x40 pin 5, CON 0 (input), released
    exynos_keys: volume-down: bank 0x40 pin 6, CON 0 (input), released
    exynos_keys: watching every 10 ms: 3 keys
    hx83102: gpp2 CON 00000000 PUD 11111111, gpg1 CON 00001101 (reset is pin 4), gpa0 CON 00000000 DAT 0000004d (irq is pin 0)
    hx83102: CID major at 0xe802: ff
    hx83102: firmware major at 0xe805: ff
    hx83102: report (56 bytes): ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff
    hx83102-spi: CH_CFG 00000000 MODE_CFG 1ff80000 SLAVE_SEL 00000001 INT_EN 00000000 STATUS 02000000 … 36 transfers, 0 errors
    hx83102: a minute: 1 looks, 1 reports, 0 errors, IRQ high

Read: the keys driver starts and looks at the right bank every 10 ms; the SPI block shifts all 36 transfers (0 errors)
and the bus pins are in function 2 by then, so the controller clocks and selects; but every byte the chip sends back is
`0xff`, the level of a line nothing drives, and its IRQ stays high. The chip was not answering.

**The cause, and the fix:** Samsung's own driver sets the bus to SPI mode 3 (`spi->mode = SPI_MODE_3;`,
`himax_platform_SPI.c`, `himax_spi_probe`) and its device tree says nothing about it, so the first port's mode 0 was a
guess. Mode 0 samples on the rising edge; this chip drives its answer on the falling one, so every read came back
`0xff`. `hakios.hx83102.c` now uses mode 3, logs the reset line's own level while it is held low and high, and logs
the pins' registers after the setup (the `0x2222` in `gpp2` CON is the four bus pins in function 2).

What the same log says about the rest of the run: `hw.ncpu` is still 1, the display is still the loader's framebuffer,
and no key was pressed in that minute (0 presses on all three), so the keys are started but not yet shown to work.

## The picture fits the panel pixel for pixel (9 December 2026)

The first boot's window server said `initial screen size:{1125, 1875} scale:3`: iOS drew 1125 x 1875 and the
framebuffer stretched it to the panel's 1200 x 2000, so every edge was soft and the picture did not sit on the panel's
pixels. That is `fb_native`'s default (`iokit/Kernel/MiniIOMobileFramebuffer.cpp`, `chooseDisplaySize`): on a panel
wider than 1125 pixels whose shape is not the iPhone's, it keeps the iPhone's 375 points wide and gives as many points
tall as the panel's 3:5 shape makes — 375 x 625 points, 1125 x 1875 pixels, 6.7 % smaller than the panel in both
directions.

`fbwidth=1200 fbheight=2000` gives the size outright: 400 x 666 points at 3, 1200 x 2000 pixels, one pixel of the
picture for one pixel of the panel and no scaling at all. `fbscale` stays 3, so text keeps its size in points. The
status bar has no provider of its own at 1200 pixels wide, as at the panel's 1080; `userland/src/inject_sb.c` answers
the fallback with the iPhone's 1125-pixel provider for any width that is not 1080 (it was 4 November's fix).

## What sound needs (9 December 2026)

No audio driver is built for this board, and the reason is the route, not the code size:

- The tablet's audio is the Exynos 9610's **ABox** at `0x14A50000` (`reg`, `sysreg` `0x14810000`, `sram` `0x14B00000`,
  its GIC at `0x14AF0000`, RDMAs at `0x14A51000` + `0x100 n`) — the same kind of block as the Galaxy S9's, which
  `drivers/audio/abox/hakios.exynos_abox.c` drives in bypass mode (no DSP firmware: the AP programs RDMA0 itself).
  A port needs the 9611's ABox CMU registers, which this SoC keeps behind **ACPM**, not in the AP's clock controller.
- The codec is Realtek RT5665 with TAS2562 amplifiers, on an I2C bus the AP reaches through the **Speedy** controller
  (`speedy@11a10000`, `i2c-speedy-address`), which is also behind ACPM (`acpm-ipc-channel = <2>`).
- So the first piece of sound, and of the battery's SM5713 gauge at 0x49 on the same kind of bus, is **the ACPM
  mailbox** (`drivers/soc/exynos/hakios.exynos_acpm.c` is the S9's M3 mailbox, not this one). Until ACPM answers, no
  codec can be configured and no rail can be switched.

## The second run: the picture is 1200 x 2000, the chip is still silent (9 December 2026)

`build/esp.img` `15a15738…` was written from recovery, read back with the same SHA-256 and booted. Its log (223,208
bytes) has both answers:

    hx83102: reset low: gpg1 CON 00011101 DAT 0000000c (bit 4 low)
    hx83102: reset high: gpg1 CON 00011101 DAT 0000001c (bit 4 high)
    hx83102: after setup gpp2 CON 00002222 PUD 11110000 (0x2222 is function 2 on pins 0..3), gpa0 CON 00000000 DAT 0000004d
    hx83102: CID major at 0xe802: ff          (and every other register read: ff)
    backboardd[16:216] [Display] StartWindowServer: main display info:...size:{1200,2000} scale:3 ...LCD 1200x2000>

- **The display is the panel's own size now.** iOS lays itself out at 1200 x 2000 at 3 pixels a point (400 x 666
  points) and the window server reports `LCD 1200x2000`, so nothing is scaled. The log does not say how it looks: only
  the owner can say that.
- **The reset line really moves.** CON `00011101` is pin 4 an output; DAT goes `0c` (bit 4 low) and then `1c` (bit 4
  high), so the 20 ms low and 50 ms high reach the chip. `gpp2` CON `00002222` is the four bus pins in function 2, and
  `PUD 11110000` is the four of them with no pull.
- **The chip still answers `0xff` at SPI mode 3**, with the bus clocking (36 transfers, 0 errors) and its IRQ high. The
  mode was not the only thing. What is left is the chip itself: its supply or its power-on, which this board switches
  through the PMIC (the S2MPU09, behind ACPM's Speedy channel 2).

## ACPM, the block under the PMIC, the codec and the audio clocks (9 December 2026)

The Exynos 9810's ACPM driver (`drivers/soc/exynos/hakios.exynos_acpm.c`, 881 lines) speaks the ACPM mailbox protocol
(channel table, four-word requests, PMIC registers, DVFS). Its numbers come from the SoC header, so the 9611 gets them
from its own device tree and is now built in:

| What | Value | Source |
| --- | --- | --- |
| AP2APM mailbox | `0x11900000` | `acpm_ipc`, `reg` |
| APM SRAM / size | `0x02039000`, `0x15000` | `acpm_ipc`, `reg` |
| Firmware table | `SRAM + 0x6F00` | `acpm_ipc`, `initdata-base` |
| fvmap (DVFS table) | `SRAM + 0x6000` | `acpm`, `fvmap_offset` |
| PMIC channel | 2 | `s2mpu09mfd`, `acpm-ipc-channel` |

`CONFIG_HAKIOS_EXYNOS_ACPM=y` with `acpm=1` makes `hakios_input_init()` ask the firmware once and read the PMIC's
registers `0x00` and `0x01`, and write nothing. The bus and DVFS clients stay off: they need `bus_max`/`bus_log` and
`cpufreq_lit`/`cpufreq_big`. `build/esp.img` `0054ccee…` is that image; its log says whether the firmware answers,
which is the gate for the PMIC's rails, the RT5665 codec on the Speedy bus and the AUD clocks of the ABox.

### ACPM answers on the tablet (9 December 2026)

`build/esp.img` `0054ccee…` was flashed and booted, and its log has 13 `bus: DVFS` lines that no earlier log has — the
firmware's table in the APM's SRAM, read over the mailbox, one line a domain:

    bus: DVFS 2 (CPUCL0): 16 levels, the boot's level 10; 2054000/1293750 … 403000/581250
    bus: DVFS 3 (CPUCL1): 20 levels, the boot's level 12; 2704000/1181250 … 728000/618750
    bus: DVFS 4 (G3D):    11 levels, the boot's level 10; 1053000/950000 … 260000/581250
    bus: DVFS 0 (MIF):    10 levels …   bus: DVFS 9 (AUD): 1 level, 1000000 kHz

Those are this tablet's own rates (a 9611: 4 A53 to 2054 MHz, 4 A73 to 2704 MHz, a G72 MP3), so the mailbox at
`0x11900000`, the SRAM at `0x02039000` and the firmware table at `+0x6F00` are right, and the PMIC's channel (2) can
be asked. Domains 10 to 12 (IVA, SCORE, CP) are not this SoC's and read as nonsense; nothing writes them.

The `acpm:` line this log does not have is the probe's own: its boot-arg gate is gone now, so `build/esp.img`
`8fbdeb85…` asks ACPM at every start and prints the PMIC's registers `0x00` and `0x01` it gets back.

Still not working: **touch** (the chip answers `0xff` to every read though the bus, the reset and the pins are
right) and **audio** (nothing plays; the codec and the ABox are not driven). ACPM is the door both need.

The order for the next runs: the PMIC's answer, then the touch chip's supply, then the codec and the ABox.

## Touch reports, and six more cores (9 December 2026)

The chip was not unpowered: it answered `a5 5a 0a 17` (CID major `0xe802`) as soon as safe mode was left properly.
Samsung's `hx83102_sense_off` also resets the scan engines, which this port skipped: a pulse of 0 and then 1 to
`0x80020020` (TCON) and `0x80020094` (ADC), then 150 ms before the first report. Without the trailing 1 the chip scans
nothing and every report reads `0xff`. The log of that run shows fingers:

    hx83102: finger 0 down at 754,1506 (of 1)
    hakios: input: sample type 1 finger 0 at 41212 49372

So the panel's coordinates (1200 x 2000, `X_MAX`/`Y_MAX`) are scaled to 0..65535, the samples reach
`/dev/hakios-touch`, and the owner saw the home screen respond and multi-finger work. Gestures are not smooth yet.

Two changes since, neither seen on the tablet yet:

- the driver no longer posts a MOVE for a finger whose position did not change. The chip answers the same 56 bytes at
  every 8 ms poll, and a MOVE for each of them gave UIKit 125 identical points a second per finger, which its gesture
  recognizers weigh as travel. Only a changed position or a changed state becomes a sample now.
- the loader asks PSCI `AFFINITY_INFO` in 32 bits first, then 64, and treats `0xFFFFFFFF` as "not supported". Secondary
  cores start through a trampoline in the loader, because the kernel runs at `0x883450000` and a PSCI 0.2 entry register
  holds 32 bits. The log showed `hw.ncpu 7, hw.activecpu 5` and a core that fails no longer panics.

`build/esp.img` `c9a0e3a3…` (kernel `1449a720…`, payload `36ab70f8…`) carries both, with the command line of the
seven-core boot (`bootcpu=1 cpus=8 …`).

Still not working: **audio**, **Wi-Fi/Bluetooth**, **GPU**, **brightness and sleep/wake** (no DEcon, DSIM, panel or
backlight driver), and the battery gauge. The display is still S-Boot's framebuffer at `0xCA000000`.

## The codec answers: RT5665 on i2c_6 (9 December 2026)

`build/esp.img` `17442e67…` was written to `userdata` from Lineage recovery, read back with the same SHA-256 and booted.
Its log (1,326,108 bytes, `/tmp/log12.txt`) has the codec's own numbers:

    rt5665: gpp1 CON 000000 DAT 00003c PUD 111f11: SDA high, SCL high
    rt5665: 0x1b answers: vendor ID 0x0000, vendor ID 1 0x10ec, device ID 0x6451
    rt5665: the vendor ID 1 read again: 0x10ec (the same)
    rt5665: address 0x1a on the same bus is silent / 0x1c is silent / 0x39 is silent

Vendor ID 1 `0x10ec` is Realtek's, and only address `0x1b` answers, so the codec is found and the bus is ours: a
software I2C master on SDA gpp1-4 and SCL gpp1-5 (bank gpp1 at TOP pin controller +0x020, from Samsung's bank table),
100 kHz, 16-bit registers with 16-bit values.

The first two tries read one byte of a two-byte value and got `0x00` and `0x10`; the register is 16 bits wide
(`.val_bits = 16` in Samsung's regmap), which is why the third try reads both bytes.

The same log shows the input path still working while the codec was read: `hx83102: finger 0 down at 831,1141` and
`backboardd[16] [TouchEvents] contact 1 presence: touching`, then `none`, and `hw.ncpu 7`.

Audio is not playing: nothing yet drives the ABox (0x14A50000) or the codec's clocks and routes.

## The A51's GPU and Wi-Fi drivers run, but say nothing yet (9 December 2026)

Both are compiled in (`CONFIG_HAKIOS_A51GPU`, `CONFIG_HAKIOS_A51WIFI`) and each is called from `hakios_input_init()`.
Two runs say where it stands:

- `a51gpu=8 a51wifi=1` (ESP `a61f03c8…`): the tablet did **not** reach iOS; it came back to Lineage recovery.
- `a51gpu=1 a51wifi=1` (ESP `793ba92a…`): iOS boots, and the log has one line from each driver:

      a51gpu: entry: a51gpu=1 (parsed 1)
      a51wifi: entry: a51wifi=1 (parsed 1)

So the boot argument is parsed and the driver's own function is entered. What came after it did not appear, and the
reason is in the drivers: their step lines go through `printf()`, which does not reach the loader's live log on this
board (the platform layer's own `printf()` lines are missing too). They now go through the report helper that also
writes the loader log, so the next run says what step 1 read.

`a51gpu=8` is the run that powers the G3D domain on, asks the secure monitor to restore its protection settings, resets
the GPU, starts its cores and runs a job. It did not come back to iOS, so the first step that must be isolated is step
2 (the power domain), then 3 (the secure monitor), then 4 (the GPU's registers).

## The GPU's domain, clock and secure monitor answer; its registers do not (9 December 2026)

Bisected on the tablet with `a51gpu=N`, each run a flash of `build/esp.img` from Lineage recovery and a read of
`fastboot oem log`:

| N | What it adds | The tablet |
| --- | --- | --- |
| 1 | reads the PMU's G3D domain and CMU_G3D | iOS boots |
| 3 | adds step 2 (domain on) and step 3 (SMC restore) | iOS boots |
| 4 | adds the GPU's own registers | **does not boot**; falls to Lineage recovery |
| 8 | the reset, the cores and a job | does not boot |

The lines from the `a51gpu=3` run:

    a51gpu: G3D_CONFIGURATION f, G3D_STATUS 3000f (on: low 4 bits all set)
    a51gpu: CMU_G3D: SWITCH_USER mux 0, PLL_G3D con0 a0a00412, BUSD mux 0, BUSP div 3
    a51gpu: step 2: the power domain is on already
    a51gpu: step 3: SMC 0x82000410 (wake, 0x11410204, runtime pm): the domain's protection settings restored
    a51gpu: the secure monitor answers 0

So the G3D domain is on and clocked at boot, and the secure monitor accepts the restore request the tablet's own device
tree names (`pd-g3d@11864060`, `need_smc = <0x11410204>`, from `exynos9610-pm-domains.dtsi`). The GPU itself is at
`0x11500000` on this SoC too (`mali@11500000`), so the address is not the difference. What stops the boot is the first
read of a GPU register. Next: ask ACPM for the G3D clock before that read (`a51gpu_clock=1`), because a block whose
gates are shut is the first thing to suspect.

Wi-Fi's step 1 also ran (`a51wifi=1`):

    a51wifi: PMU: WLBT_CTRL_NS 2804a0, WLBT_CTRL_S 0, WLBT_STAT 0, WLBT_DEBUG 0,
             CENTRAL_SEQ_WLBT_CONFIGURATION 10000, STATUS 0 (sequencer state 0)
    a51wifi: mailbox: INTMR0 0, INTSR0 0, ISSR0..7 0 0 0 0 0 0 0 0
    a51wifi: step 1: PMU WLBT_CTRL_NS 2804a0 CTRL_S 0 STATUS 0; waiting for the small image for the firmware

The radio's block is powered (its PMU control word is set) but its sequencer is idle at state 0: it is waiting for the
firmware image, which this port does not have yet (the phone's own files, which are not in this repository).

## The tablet's Wi-Fi is the same SLSI S620 family, but its firmware is missing (9 December 2026)

The tablet's own Android kernel config says which radio it has
(`refs/kernel-gta4xl/arch/arm64/configs/exynos9611-gta4xlwifi_defconfig`):

    CONFIG_SCSC_CORE=y
    CONFIG_SCSC_WLBT_CONFIG_PLATFORM="leman_s620_univ"
    CONFIG_SCSC_CORE_FW_LOCATION="/vendor/etc/wifi"

So the Model 9611's Wi-Fi in this tablet is the same Samsung SLSI "SCSC" design as the A51's, and the A51 driver
(`drivers/wifi/a51/`) is the right family. What is model-specific is the SCSC platform name, `leman_s620_univ`, and the
firmware and configuration files that the Android system kept in `/vendor/etc/wifi`.

Neither file is on this machine: `mx140.bin` (the firmware the driver loads as `fw/mx140.bin`) and the keep-alive patch
`wlbt_ka_patch.bin` are not in the repository or in `userland/fw`, and the tablet's own copy is gone (its Android
partitions are wiped; a search over the mounted recovery filesystems for both names found nothing). Without the
firmware the radio's sequencer stays at state 0, which is exactly what step 1 read.

So Wi-Fi cannot be finished here: it needs `mx140.bin` and `wlbt_ka_patch.bin` from an A51 (or another S620 device)
Android `/vendor/etc/wifi`, put in `userland/fw/`. Nothing in the code can replace them.

## What the final image needs in `userland/fw` (9 December 2026)

The A51's SCSC driver loads four files from the small image's `fw/` (`hakios_image_file("fw", ...)`, which reads an APFS
volume, so the files must be inside the image, not only on the computer). `userland/build.sh` now copies them from
`../fw-wifi-a51` or straight from `userland/fw`, and the driver names the ones that are missing in the loader log:

    a51wifi: fw/mx140.bin missing (it is the firmware of this S620 radio): copy it into userland/fw
    a51wifi: fw/mx140_wlan.hcf missing (it is the WLAN configuration of this S620 radio): ...
    a51wifi: fw/mx140_wlan_sw.hcf missing (it is the software configuration of this S620 radio): ...
    a51wifi: fw/wlbt_ka_patch.bin missing (it is the keep-alive patch of this S620 radio): ...
    a51wifi: 4 of the 4 files the firmware needs are missing: the sequencer will stay at 0

All four come from an S620 device's Android `/vendor/etc/wifi` (the A51's, for example). They are the vendor's and never
go into this repository.

## The small image must be built with ALONE=1 (9 December 2026)

`userland/build.sh` with no options leaves out `/sbin/launchd`; that program exists only in the `ALONE=1` build, where
it is our `init` (`build.sh`: "ALONE=1: the kernel starts this image's /sbin/launchd as process 1 (rd=md0)"). A rebuild
without it booted the kernel and then panicked:

    load_init_program: attempting to load /sbin/launchd
    panic(cpu 3 caller 0xfffffff0077f8414): Process 1 exec of /sbin/launchd failed, errno 2 @kern_exec.c:6960

The image for this tablet is therefore built as `ALONE=1 ./build.sh`, and the ESP from it. The four radio files are in
it (`build.sh: fw/: 4 files`), so the driver's "missing" lines are gone.

## The tablet's own S620 firmware loads and starts, then goes quiet (9 December 2026)

The final image of the day (`a51gpu=3 a51wifi=8`, ESP `b574a4f5…`, built `ALONE=1`) booted iOS and ran `a51wifi=8`
with the tablet's own four radio files. What the log shows, in order:

    a51wifi: firmware mx140.bin: 1835952 bytes, magic smxf, header v1.0, API v0.2, header 420 bytes,
             constant part 420, runtime 3504072, entry point 1a9; build "O|9548|2023-07-04 15:50:07 UTC|
             leman_s620|S620_E9610_R3-1_Y23W27A"; header CRC ok, constant CRC ok, firmware CRC ok
    a51wifi: step 2: the firmware into the core's memory, the mailboxes, power, reset release, start
    a51wifi: started: WLBT_CTRL_NS 2804a0 -> 2c04a0, CTRL_S 1; waiting for CFG_REQ
    a51wifi: CFG_REQ answered: TZPC SMC 0, CHIP_VERSION_ID a4800000 -> a4942824,
             dbus window onto 8871c0000, 232 bytes of patch
    a51wifi: after 10 ms: PMU STATUS 0 CTRL_NS 2804a0 DEBUG 0; mailbox INTSR0 0 INTSR1 0
             ISSR0..3 2222000c 358000 bcdeedcb 0
    a51wifi: step 3: no message from the firmware (to-AP ring indices 0/0, mailbox INTSR0 410000
             ISSR0 11110011); its panic record at 24398c: 0 0 0 0 0 0 0 0

So the firmware is this radio's own (`leman_s620`), its three CRCs pass, the core comes out of reset (the start bit
cleared `WLBT_CTRL_NS` to `2c04a0`), and it asks for its configuration, which we answer (the secure monitor accepts the
TZPC request and the core reads back `CHIP_VERSION_ID a4942824`). After that the boot ROM's start bit is clear again
(`CTRL_NS` back to `2804a0`) and the firmware never sends `MM_START_IND`: the to-AP ring stays at 0/0 and its panic
record is eight zeros. That is where Wi-Fi stands: hardware and firmware proven to load and start, no service yet.

`en0` was not attached by the driver either:

    a51wifi: EN0 HAS A LINK ALREADY: the radio is not Darwin's Wi-Fi

`hakios_net_attach` returned false. The `net:` lines that would say which check failed go through `printf`, which does
not reach this board's live log, so the reason is not yet known; they are the next thing to send through the log path.

## en0 was never refused, and the radio was started twice (9 December 2026)

The run of ESP `b574a4f5…` (`/tmp/log22.txt`) was read again for the two open questions, and it answers both:

- **`en0` is attached.** No line in that log says `attached on` because `printf` does not reach the loader's live log
  on this board, but `EN0 HAS A LINK ALREADY` is the net layer's `n->link != NULL`: en0 was made, on this radio, by
  the first start of the driver.
- **The radio is started twice.** `a51wifi_init()` is reached from the kernel's `STARTUP(EARLY_BOOT)` hook *and*
  from `hakios_input_init()` (`drivers/input/hakios.input.c`), so two threads wait for `fw/mx140.bin` and each starts
  the core. The log's second pass says so itself: step 1 finds `CTRL_S 1` (the start bit of the first pass), and step 2
  stops with `the core is not as step 1 found it`. The second pass then calls `svc_attach_interface()` and prints the
  `EN0 HAS A LINK ALREADY` line, which is why it looked like an attach failure.

What was changed, all of it in the drivers and none of it seen on the tablet yet:

| Where | Change |
| --- | --- |
| `drivers/net/hakios.net.c` | every `net:` line goes through a `net_say()` that also calls `loader_log_line()`, so the live log carries what the net layer does (this was the first item of the Wi-Fi plan) |
| `drivers/wifi/a51/hakios.a51wifi.c` | `a51wifi_init()` runs once (`wifi_begun`), so one start, one `en0`; the attach message now says that the net layer's own line names the link | 
| same | step 2 takes back a start bit left set by an earlier pass when the sequencer is idle (`CTRL_S 1`, state 0) instead of stopping |
| same | the `wifi_dump` tail was written to the loader log three times; once now |
| `drivers/gpu/mali/hakios.a51gpu.c` | `a51gpu_init()` runs once (`gpu_begun`), as above |

### The GPU's clock had to come first, but did not

`a51gpu=4 a51gpu_clock=1` was the planned order for the GPU's registers: ask ACPM for the G3D clock, then read. In the
code the ask was a `thread_call` one second away, and the register read came straight after it, so the read always won:
the boot would have stopped at `a51gpu: step 4` again, whatever ACPM answered. Two changes make the order real:

- step 4 waits (at most 5 s) for the clock thread to reach its step 3, where the DVFS levels are asked for, and says
  whether it got there and whether the GPU's own clock tree answered (`PLL_G3D` read back);
- with `a51gpu_clock=1`, a clock that did not get raised stops step 4 with a line saying so instead of reading a gated
  block. `a51gpu_regs=1` reads it anyway.

Built on 9 December: kernel `2.1.13-scion-darwin22.5-exynos9611-g7e6377ed-dirty`, 15,520,040 bytes; ESP
`f8b8b00e…`, payload 19,923,712 bytes, command line `… a51gpu=4 a51gpu_clock=1 a51wifi=8 …`. The three drivers
(`hakios.net.o`, `hakios.a51wifi.o`, `hakios.a51gpu.o`) compiled without a warning and the kernel linked; only the
kext symbol-set steps failed, as they always do here. **None of it has run:** the image still has to be written from
Lineage recovery (`dd if=/tmp/hakios-esp.img of=/dev/block/by-name/userdata bs=1M`), and that write needs the owner's
yes.

## The radio's WLAN service starts, and the firmware panics 30 s later (9 December 2026)

ESP `f8b8b00e…` (kernel `g7e6377ed-dirty`, command line `a51gpu=4 a51gpu_clock=1 a51wifi=8`) was written to
`userdata` from Lineage recovery, read back with the same SHA-256, and booted. The log is `/tmp/log24.txt` (83,869
bytes, taken with `fastboot oem log` + `get_staged` while the kernel ran).

### Wi-Fi: the single start changed everything

    net: en0 attached on the Galaxy A51's radio (Samsung WLBT) (a radio), link down
    a51wifi: step 3: MM_START_IND from the firmware: channel 0, message 0, arg 0 (raw 00 00 00 00 00 00 ff ff); ring indices were 0/1
    a51wifi: step 4: SM_MSG_START_CFM, WLAN started (channel 1, service 1, message 1); the firmware took config version 4:
             SAP MLME e07, MA e01, debug d03, test e00, build 0, patch 0, headroom 248, tailroom 26; MIB 3602 bytes
    a51wifi: step 5: MLME-ADD-VIF.cfm: vif 1, result 0 (SUCCESS); signals seen: 8301 8301 8301 8301 8301 8301 8301 2107
    a51wifi: service: the radio is Darwin's Wi-Fi (en0); headroom 248, tailroom 26

`MM_START_IND`, the to-AP ring (0/1, and it moved), `SM_MSG_START_CFM`, the MIB of 3,602 bytes, `ADD-VIF` and the
en0 attach are all in that log. The earlier run's silence (`to-AP ring 0/0`, panic record zero) was the double start:
the second pass wrote the firmware image into the core's memory again and started the core while the first firmware
was running. Both open questions are answered — `en0` was attached all along, and `MM_START_IND` comes when the radio
is started once.

### Then the firmware asserts

About 30 s after `WLAN started`, four times in a row (61 s, 93 s, 131 s, 173 s):

    a51wifi: radio recovery: validated firmware panic; attempt 1/3, tx 0 rx 0 mailbox 0
    a51wifi: radio reset confirmed: sequencer 0x80
    ... (restart; same sequence) ...
    a51wifi: radio recovery exhausted (3 restarts); reboot required

Its panic record has real words now (`00000002 000000d4 000b50ff 25002a02 016e56fe …`, PC-looking `801c0ed8`
`801c065b`), so its own fault handler ran; its log ring is all zeros. Nothing was transmitted (`tx 0 rx 0`), so the
firmware died before any frame. What is proven: the crash is repeatable and happens after the service starts, not
during the boot ROM's CFG_REQ.

The next test is the one that tells the two apart: `a51wifi=5` (boot ROM, CFG_REQ, `MM_START_IND`, `START_CFM`,
`ADD-VIF`, then stop and leave the firmware alone) against `a51wifi=8` (the service loop runs). If it panics at 5 too,
the firmware needs something the AP must do all the time; if only at 8, the service's own traffic is the cause.

### The GPU's order fix worked: nothing was read, and the boot went on

    a51gpu: the G3D clock through ACPM first
    a51gpu: clock step 1: ACPM's plugins (6 at SRAM 5970) and channels
    a51gpu: ACPM plugin 1: id 1 base c401 size 8c00 attached 1 stay 1 file "plugin_DVFS_0_0_0.fw"
    a51gpu: ACPM plugin 2: id 2 base 9001 size 1400 attached 0 stay 1 file "exynos9610_acpm_fvp.fw"
    a51gpu: ACPM plugin 4: id 4 base a401 size 1400 attached 0 stay 1 file "exynos9610_acpm_tmu.fw"
    a51gpu: the ACPM clock thread did not reach its step 3 in 5 s (GPU clock tree not readable)
    a51gpu: step 4 not taken: the GPU's clock was not raised, and reading a gated block stops this boot (a51gpu=4)

The old code read the GPU's registers before that thread could run; this run did not touch them and the tablet booted
to iPadOS (`Darwin 22.5.0 iPad7,5`, `init: process 1, started as /sbin/launchd`, `=== 38 checks, 0 failed ===`). The
clock cannot be raised without two files this image does not have: `fw/exynos9610_acpm_fvp.fw` (the DVFS plugin) and
`fw/exynos9610_acpm_tmu.fw` (the thermal plugin), 0x1400 bytes each, from an Exynos 9610 Android `/vendor/firmware`.
`plugin_DVFS_0_0_0.fw` is attached already (by the boot loader), so the DVFS channel exists but has no handler for a
request. The clock thread now asks for its files once instead of waiting two minutes, and step 4 waits 2 s.

## The firmware is fine without the service: a51wifi=5 survives (9 December 2026)

ESP `410bd120…` (kernel `g2b44e4d9`, command line `a51wifi=5`, otherwise the same) was written from recovery, read
back, and booted. Log: `/tmp/log25.txt` (56,403 bytes, 951 lines).

    a51wifi: step 3: MM_START_IND from the firmware: channel 0, message 0, arg 0 ... ring indices were 0/1
    a51wifi: step 4: SM_MSG_START_CFM, WLAN started ... MIB 3602 bytes
    a51wifi: step 5: MLME-ADD-VIF.cfm: vif 1, result 0 (SUCCESS)
    (and the same step 5 line again, once a minute, with no recovery line anywhere)

**Zero `radio recovery` lines in that log.** With the boot ROM, CFG_REQ, `START_CFM` and `ADD-VIF` done, the firmware
lives on with nobody talking to it; the panic needs the service loop that `a51wifi=8` runs (`svc_run()`), and the log
of the `=8` run has no `step 6` line, so the scan was not sent by the driver's own step either.

So the crash is in what the service does while Darwin is up: `configd`'s scan through `svc_op_scan()`, or the HIP
traffic the loop answers. The next boot isolates it: `a51wifi=6` sends the driver's own passive scan (`wifi_step6`, all
37 channels) and stops there. If the firmware dies at 6, the scan request's layout is the cause; if it lives, the
service loop's own traffic is.

Prepared: `build/esp-a51wifi6.img`, `9c61ed13…`, kernel `g2b44e4d9` — not written to the tablet.

## Wi-Fi scans on the tablet: twelve networks (9 December 2026)

The `a51wifi=6` image (`9c61ed13…`, kernel `g2b44e4d9`) was booted twice. The second boot is `/tmp/log27.txt`
(65,082 bytes, still growing: the kernel was alive and the loader answered `oem log` 3 minutes in):

    a51wifi: step 6: MLME-ADD-SCAN.req, passive, 37 channels (headroom 248, tailroom 26)
    a51wifi: network  1: 36:ab:95:b0:2f:11 2412 MHz  -80 dBm secured "????????????????????"
    a51wifi: network  2: 84:c6:65:5b:56:6d 2417 MHz  -41 dBm secured "B5 503"
    a51wifi: network  3: 14:33:75:00:39:6b 5745 MHz  -63 dBm secured "Airtel_B5 504"
    a51wifi: network  5: 22:0c:86:9c:ca:01 2437 MHz  -78 dBm secured "Airtel_mayu_7335_2.4G"
    a51wifi: network  6: 14:33:75:00:39:6a 2442 MHz  -49 dBm secured "Airtel_B5 504"
    a51wifi: network  7: 44:63:c2:5b:05:9e 2437 MHz  -77 dBm secured "Airtel_bhav_7337"
    a51wifi: network  8: cc:ba:bd:59:3b:d9 2462 MHz  -81 dBm secured "Home"
    a51wifi: network 11: 9a:c6:65:5b:56:6e 5260 MHz  -45 dBm secured "(hidden)"
    a51wifi: network 12: 84:c6:65:5b:56:6e 5260 MHz  -47 dBm secured "B5 503 5G"
    a51wifi: step 6: scan done (MLME-SCAN-DONE.ind): MLME-ADD-SCAN.cfm result 0, 14 scan reports, 12 networks

Twelve networks, 2.4 GHz and 5 GHz, with real signal levels, a scan confirmation and a scan-done indication — the S620
radio receives, and the driver parses what it receives. `=== 38 checks, 0 failed ===` and `Darwin 22.5.0 iPad7,5` are
in the same log, and no `radio recovery` line is: the firmware did not panic in this run. So the scan request is not
what killed it in `a51wifi=8`.

What is left for Wi-Fi is the service run: an association and the frames. The `=8` run panics the firmware ~30 s after
the service starts with `tx 0 rx 0`, so the request that does it comes from Darwin's side (Apple80211 through the
service). `a51wifi_trace=1` now writes every signal the service sends (`sent signal %04x, %u bytes, %u payload`) to the
log; the last one before a panic names the culprit. Up to 400 lines.

Caveat: the first boot of `9c61ed13` fell back to Lineage recovery and the second boot of the same image ran. Why is
`unknown`; the image was written once and read back, and its SHA-256 matched.

## The service sends nothing, and the firmware still dies: the loop's own work (9 December 2026)

ESP `356ce47c…` (kernel `g63a58c11-dirty`, `a51wifi=8 a51wifi_trace=1`) was written, read back and booted, and its log
was captured in a loop (`/tmp/l8-*.txt`) so the tail before the panic stayed. Every host signal now passes
`hip_put()`, which traces it:

    a51wifi: step 5: MLME-ADD-VIF.req over HIP4 (log stream was 0/165, caught up)
    a51wifi: sent signal 2007 to FH_CTRL (38 bytes, 0 payload)
    a51wifi: step 5: MLME-ADD-VIF.cfm: vif 1, result 0 (SUCCESS)
    a51wifi: service: the radio is Darwin's Wi-Fi (en0); headroom 248, tailroom 26
    a51wifi: radio recovery: validated firmware panic; attempt 1/3, tx 0 rx 0 mailbox 0

`2007` (MLME-ADD-VIF.req) is the last and only signal sent before the panic, and `a51wifi=6` sends the same one and
survives. So the firmware is killed by the service loop itself, not by a request from Darwin: `wr(INTCR0, 0xff << 16)`
each pass, `wifi_aux_service()` (four shared-memory rings: the HIP to-AP ring, `0x1000`, `0x3000`, and the firmware's
4096-entry log ring at `0x5000` whose read index the host advances), `hip_take`, `svc_reclaim`, `link_progress`.

`a51wifi_aux=N` now picks the drains by bit (0 to-AP, 1 `0x1000`, 2 `0x3000`, 3 the log ring; all on by default).
Prepared: `build/esp-aux0.img`, `f68c9617…`, `a51wifi=8 a51wifi_trace=1 a51wifi_aux=0` — not written to the tablet.

## The drains are the killer: a51wifi_aux=0 keeps the firmware alive (9 December 2026)

ESP `f68c9617…` (kernel `ge4648a0c-dirty`, `a51wifi=8 a51wifi_trace=1 a51wifi_aux=0`) was written from recovery, read
back with the same SHA-256 and booted. Log: `/tmp/log28.txt` (62,636 bytes, taken while the kernel ran):

    Darwin 22.5.0 iPad7,5
    === 38 checks, 0 failed ===
    a51wifi: step 5: MLME-ADD-VIF.cfm: vif 1, result 0 (SUCCESS)
    a51wifi: service: the radio is Darwin's Wi-Fi (en0); headroom 248, tailroom 26
    (and no further line, minutes later)

**Zero `radio recovery` lines.** With the service loop running and the four shared-memory drains switched off, the
S620 firmware stays up; with them on (`356ce47c…`) it asserted four times. The kill is in one of:

| bit | ring | what the host does |
| --- | --- | --- |
| 1 | `MX_TOAP_RING` | reads the HIP to-AP ring, moves its read index, rings INTGR1 bit 1 |
| 2 | `0x1000` (64 blocks of 4 bytes) | reads, moves the index at `0x1800`, rings bit 3 |
| 4 | `0x3000` | reads, moves the index at `0x3800`, rings bit 1 |
| 8 | `0x5000` (4096 words), index `0x9000` | the firmware's log ring; the host moves the read index and rings bit 4 |

The log ring is the first suspect: it is the only one whose indices the host advances for a producer that writes all the
time, and its index words sit far from the ring. Next boot: `a51wifi_aux=8` (only that ring) against
`a51wifi_aux=1` (only the to-AP ring).

## The firmware's log-ring drain is what kills it (9 December 2026)

ESP `0a595370…` (kernel `ga35c05b8`, `a51wifi=8 a51wifi_trace=1 a51wifi_aux=8`: only the log ring drained) was written
from recovery, read back with the same SHA-256 and booted. Log: `/tmp/log29.txt`, six `radio recovery` lines, the same
`validated firmware panic` ~30 s after `service: the radio is Darwin's Wi-Fi (en0)`, `tx 0 rx 0`, with `2007` again the
only signal sent.

Evidence, all three runs of the same driver with different drain sets:

| command line | drains on | firmware |
| --- | --- | --- |
| `a51wifi_aux=0` (`f68c9617`) | none | **alive** for minutes, zero recovery lines |
| `a51wifi_aux=8` (`0a595370`) | the log ring at `0x5000`, index `0x9000` | **panics**, 3 of 3 restarts |
| no `a51wifi_aux` (`356ce47c`) | all four | panics |

So the drain of the firmware's log ring — the host moving the read index at `0x9000` and ringing INTGR1 bit 4 — is what
the firmware asserts on. The other three drains are not implicated by this pair of runs; they are not proven innocent
one by one either.

The default is now `wifi_aux_mask = 0x7`: the to-AP ring and the two aux rings drained, the log ring not. Its interrupt
is still cleared with INTCR0 each pass, which every run that lived did. Prepared for the tablet: `build/esp-aux7.img`,
`79a3a891…`, `a51wifi=8 a51wifi_trace=1` with that default — not written yet.

### 0x7 is not enough either; the default is now 0x0

`build/esp-aux7.img` (`79a3a891…`, `a51wifi=8 a51wifi_trace=1`, log ring off, the other three drained) was written and
booted: `/tmp/log30.txt` has **ten** `radio recovery` lines. So one of the other three drains also kills the firmware,
or more than one does; the bisect there is bits 1, 2 and 4 one at a time. The only set proven to keep the firmware alive
is `wifi_aux_mask = 0`, and that is the driver's default now. `a51wifi_aux=N` still picks any set for the next test.

## `boot.log: cannot be opened (8000000000000002)` is the create's attributes (9 December 2026)

Every boot printed it, three times a run, and it is not fatal (the run goes on and the raw log at 63 MiB is written):

    raw log: wrote 3368 bytes at 63 MiB (0, flush 0)
    boot.log: cannot be opened (8000000000000002)

`8000000000000002` is `EFI_INVALID_PARAMETER`. `save_log_file()` in `xnuloader/log.c` asked for the file with
`Open(root, &file, path, 2 | 4, 0)` — write and create, and attributes 0. UEFI 2.10, EFI_SIMPLE_FILE_SYSTEM.Open: when
`EFI_FILE_MODE_CREATE` is set, `Attributes` must carry valid bits, and 0 is not one of them. So this board's firmware
was right to refuse, and the log file never existed.

Fixed in `xnuloader/log.c` and the same call in `xnuloader/fastboot.c` (the `oem loader` write): an existing file is
opened with write alone, and a file that is not there is created with `EFI_FILE_ARCHIVE` (0x20). The mode bits are named
in `xnuloader/efi.h` now (`EFI_FILE_MODE_WRITE`, `EFI_FILE_MODE_CREATE`, `EFI_FILE_ARCHIVE`).

Built: `xnuloader/build.sh` → `loader.efi`, sha256 `b7ea958d…`, no error. **Not booted yet**: the next image carries it,
and the check is that `\EFI\hakios\boot.log` exists on the ESP after a run and the three lines are gone.

## A display driver for this tablet: what DECON-F and DSIM0 say (9 December 2026)

`hakios.exynos9611_decon.c` (new, `driver EXYNOS9611_DECON`, built into this tablet's kernel) maps DECON-F
(`0x148B0000`) and DSIM0 (`0x148E0000`) and reads them; it also registers a brightness setter (DCS `0x51`, the packet
Samsung's own panel driver for this board sends) with `hakios.backlight.cpp`. Booted as ESP `0aa9aca4…`
(`decon=1`, kernel `gd56b1912-dirty`): iPadOS came up (`Darwin 22.5.0 iPad7,5`, `=== 38 checks, 0 failed ===`) and the
driver said (`/tmp/log31.txt`):

    decon: DECON-F 148b0000 DSIM0 148e0000
    decon: VIDCON0 13 (video output on), WINCON0 0 (window 0 off)
    decon: window 0 scans 0 bytes from 7d004b0 ...
    decon: frame count 2042; VIDTCON0-2 33000 30330 33300; SHADOWCON 0
    decon: DSIM LINK0 10007ad (video mode running), LINK1 2000000, LINK3 1 (PLL stable), DPHY 7fc00, RESOL 7d004b0 (1200 x 2000)
    decon: the DSIM sends 1200 x 2000, the panel's size
    decon: the panel's brightness is this driver's (DCS 0x51 over DSIM0)

Then the same registers were read from the standing loader, without a new boot (`fastboot oem peek`, physical, read-only):

| offset | value | note |
| --- | --- | --- |
| `0x000` | `0x13` | VIDCON0: video output and direct output on |
| `0x010-0x018` | `33000 30330 33300` | the three timing registers |
| `0x020` | `0` | window 0's control, read as off |
| `0x040-0x04c` | `3011 110 ffffffff 3000` | window 0's position and size words |
| `0x0a0`, `0x120`, `0x200` | `0x07d004b0` | the same 1200 x 2000 value in three places |
| `0x2a0` | `0x3b0e` then `0x3ccf` | the frame counter: **it moves**, so frames are being made |
| whole 4 KB | no `0xca000000` | the boot loader's framebuffer address is **not** in this block |

**What that proves, and what it does not.** The DSIM is running in video mode, its PLL is stable, and its resolution
register is exactly the panel's 1200 x 2000; DECON-F's frame counter moves. What it does not prove is that window 0 is
what fills the panel: every window control register reads zero and the framebuffer the loader named is nowhere in the
block. Either those registers are shadowed and read back as zero, or this board's picture comes from a path the A51's
register map does not describe. Which one it is, is `unknown`; the way to tell is to program window 0 from this driver
and see whether the glass changes.

### The boot.log file: the volume refuses a create, whatever the attributes

With the attributes fix in (ESP `0aa9aca4…`, loader `b7ea958d…`) the same three lines are still in the log:
`boot.log: cannot be opened (8000000000000002)`. So `EFI_FILE_ARCHIVE` on the create is not the whole story: this
firmware refuses the create itself. The loader now asks once more in the root (`\boot.log`), and says the two statuses
**once per boot** instead of three times, and the raw log at 63 MiB keeps being written (`raw log: wrote … (0, flush 0)`).

## The display report corrected, and a brightness packet sent (9 December 2026)

The first report of this driver was wrong in one claim and it is fixed: `0x0a0` reads `0x07d004b0`, which is
`1200 | 2000 << 16` — a **size**, not a buffer address — so the A51's offsets are not this controller's map. The driver
now says the words it reads raw, names that size word as a size, lists every place it appears (`0a0 120 200`) and
claims no mapping. `decon_fb=ADDR` no longer writes anything: it looks for the address in the block and says whether it
is there. A blind write at an offset that is not the address register is a black screen, and the screen is the owner's.

Booted as ESP `b4912d83…` (`decon=1 decon_fb=ca000000 panel_br=128`, kernel `gfabb41af-dirty`); iPadOS came up
(`Darwin 22.5.0 iPad7,5`, `=== 38 checks, 0 failed ===`), and the log (`/tmp/log32.txt`) says:

    decon: VIDCON0 13 (video output on); the A51's window-0 control offset (20) reads 0
    decon: read raw at the A51's offsets: start 7d004b0, end 0, ADD2 0, OSD0A 3011, OSD0B 110, OSD0C ffffffff
    decon: DSIM LINK0 1000205 (video mode running), LINK3 1 (PLL stable), DPHY 7fc00, RESOL 7d004b0 (1200 x 2000)
    decon: the size word 7d004b0 appears 3 time(s) in 0..fff: 0a0 120 200
    decon: the address 306163 does NOT appear in DECON-F (0..fff); nothing was written
    decon: brightness 128 sent: 152 nits (00 98)

Two things to know about that run:
- `decon_fb=ca000000` did not arrive as `0xca000000`: the boot-arg parser read it as `0x306163`, so the search looked
  for the wrong value (`0xca000000` is not in the block anyway — that was read with `oem peek`). The next command line
  has to give it as `decon_fb=0xca000000`.
- The brightness packet went out: DCS `0x51`, payload `00 98` (152 nits for level 128). Whether the glass changed is
  the owner's to say; the log only says the packet was taken by the DSIM's header FIFO.

## The brightness code rises with the light: the panel's own table (9 December 2026)

Two wrong packets, both seen on the tablet, and the third one right:

| sent | what the owner saw | why it was wrong |
| --- | --- | --- |
| `0x0098` (level 128 as 152 "nits") | normal → dim | the register is not nits |
| `0x0190` (level 255 as 400 "nits") | still dim | same |
| `0x000C` (400 nits inverted, "4800 / nits") | **black screen** | 12 is almost the panel's darkest code |
| `0x0BD6` (3030) | the test now | level 255 of the panel's own table |

The table is Samsung's for this exact panel
(`refs/kernel-gta4xl .../dpu20/panels/hx83102e_gta4xl_param.h`, `brightness_table`, 307 entries): level 2 = `30`,
level 128 = `1400`, level 255 = `3030`, and only level 306 = `3445`. **A larger code is a brighter screen.** The driver
now maps level to `30 + (level - 2) * 3000 / 253`, which is that table's own slope, and `panel_code=HEX` sends a raw
code for a test.

Booted as ESP `4fd56fb4…` (`decon=1 panel_br=255`, kernel `gd22afccf-dirty`): `decon: brightness 255 sent: code
3030/3030 (0b d6)`, iPadOS up (`Darwin 22.5.0 iPad7,5`, `=== 38 checks, 0 failed ===`), log `/tmp/log38.txt`.

What is proven about the panel from these four runs: the DCS `0x51` long write reaches it and changes the light (dim,
dimmer, black, all with the number in the packet). What is not proven: that Samsung's own middle values look right,
since the curve here is a straight line through that table's ends.

### The owner confirmed it

On ESP `4fd56fb4…`, with code `0x0BD6` (level 255 of the panel's table), the owner says: **"Yes, normal and bright."**
That is the first time the panel's light is set from this kernel and seen right: brightness control works, in both
directions, and the number in the DCS `0x51` packet is the panel's own brightness code.

Next: let iOS move it — `backlight=2` (`hakios.backlight.cpp`) takes the window server's `brightness` and
`linear-brightness` keys and passes them to the same setter; the image that adds it is `build/esp-bl.img`,
`9e7de2b0…` (kernel `g1e463ae8`), not written yet. Then sleep and wake, which need the panel's power and the DSIM's
suspend, and audio.

## The UI was never started: `etc/rc` was `sleep 3600` (9 December 2026)

The owner said it plainly: the glass has shown the loader's console in every boot of this port. The logs said the same,
once they were read past the Wi-Fi lines. The small image in `build/` was last made with `ALONE=1 ./build.sh` and **no
`RC=`**, so it took `rc.alone` — the S9's "no user space, wait here" script — instead of `rc.launchd`. The boot log
showed it:

```
=== /redwood/etc/rc ===
$ sleep 3600
```

So `init` ran its 38 checks and waited. There was no launchd, no window server and no SpringBoard: nothing could ever
draw. Rebuilt as `ALONE=1 RC=rc.launchd ./build.sh` (`userland/root.apfs` `2a22baf6…`), payload and ESP `eb026b03…`
(64 MiB, kernel `g83a966d2`, cmdline `… rd=md0 system_apfs=ufs_SYSTEM … decon=1 backlight=1 fbwidth=1200 fbheight=2000 …`),
written from Lineage recovery and read back (hash equal), booted.

Boot log `/tmp/log41.txt` (1,326,141 bytes):

```
=== /redwood/etc/rc ===
$ exec /sbin/launchd.darwin
libignition: 1:   program             : launchd.darwin
com.apple.xpc.launchd: Darwin Bootstrapper Version 7.0.0 … root:libxpc_executables-2462.120.4~11
com.apple.xpc.launchd: (user/501/com.apple.SpringBoard [7]) Successfully spawned SpringBoard[7] because system support
com.apple.xpc.launchd: (user/501/com.apple.backboardd [16]) service state: running
1970-01-01 05:30:42 backboardd[16:240] [Common] start window server...
1970-01-01 05:30:42 backboardd[16] [Display] Main will unblank
1970-01-01 05:30:42 backboardd[16] [Display] Set Blanked: NO
1970-01-01 05:31:52 backboardd[16] [RenderOverlay] Presenting overlay: <BKDisplayRenderOverlaySpinny …>
1970-01-01 05:31:42 backboardd[16] [UISensor] displayState: off; … (before the unblank)
```

So Darwin's own launchd, backboardd, the window server, SpringBoard, the Apple logo overlay and the spinner all run on
this tablet now. **The glass still shows the same loader text.** backboardd believes the display is on: it unblanked it,
set `Blanked: NO`, and presented overlays to a display it names `LCD`.

### Why nothing is drawn: the window server's hooks do not match this cache

`libhakios.dylib`'s hooks in the window server are hard-coded for one dyld shared cache. On the iPad 6th generation's
16.5 cache they all mismatch, and the library says so:

```
hakios: -[CAWindowServer _detectDisplays]: found 0x188462264, not what was expected; left alone, and CoreAnimation may take the Metal road
hakios: renderer: found 0x18a032473, expected 0x1882e2548; left alone
hakios: render_update: found 0x18a202958, expected 0x18835770c; left alone
hakios: window server hooks INCOMPLETE
```

1,147 further `hakios: … left alone` lines are the same story. Those numbers are `userland/src/inject.c`'s
`CA_DETECT_DISPLAYS`, `VT_EAGL_SERVER` and its `replace_virtual()` expectations — offsets into a cache that is not this
one. Without `my_renderer()` the window server has no renderer: it asks for Metal (there is no GPU driver here), does not
fall back to the EAGL path the hooks would give it, and draws no frame. That is why the panel keeps the loader's picture
even though every process that should draw is alive.

Next: the offsets for the iPad 6th generation's 16.5 cache (`sysimage-ipad/20F66__iPad7,5`), then a boot to see the
home screen. Brightness stays as it is (`backlight=1` publishes only; code `0x0BD6` = normal and bright at level 255).

## 9 December 2026, night: what a frame really needs

The constant-delta offsets were written and booted (`esp-ui2.img`, 646078b4). The hooks still said `INCOMPLETE`, and
the values they found (`is_ready: found 0x18a226eaa`, `renderer: found 0xe78bc010`) are the words at those addresses in
`sysimage-ipad/20F66__iPad7,5` as well: the guessed addresses are not the CoreAnimation vtables, and a raw word there
is an arm64e chained pointer, so comparing it with an unslid address could not have worked either.

Two facts from the same boots changed the picture:

- **The present path already works.** With `fps_log=1` the kernel's framebuffer says
  `fps: 1 presented, 1 drawn, 0 flips, 0 lost … boot framebuffer` and `scan-out: fb_dpp=0 fb_flip=0 fps_log=1; the boot
  framebuffer at 0xca000000, 1200x2000, 4800 bytes a row`. So a swap the window server hands over is copied into
  `0xCA000000` by `MiniIOMobileFramebuffer` with no DPU involvement, and `IOMobileFramebufferCreateDisplayList` reports
  `FB Count = 1`. The panel keeps the text console only because no further frame is drawn after that one.
- **Metal is not the blocker.** Loading Metal inside backboardd's constructor printed `no device in this process;
  CoreAnimation keeps OpenGL ES by itself`, and the same build stalled backboardd at `start HID system open`; it was
  reverted (commits `d0f3eaa5`, `2d62cfa7`).

`wsvt=1` (commit `ee20b30e`) finds the window server's display object at boot and prints the virtual table of the object
behind it, with every pointer dereferenced only after `mach_vm_region` says the page is readable. It runs on a pthread:
blocks queued on the main queue from the library's constructor never ran in two builds.

The ESP can be written over USB in principle (`fastboot oem esp`, then `fastboot stage`), and `fastboot reboot recovery`
is accepted. A 48 MiB image staged that way wedged the loader's command channel: `oem log` and `get_staged` return
nothing afterwards, so the ESP must still be written from recovery. 64 MiB is over the loader's limit anyway.

Next: read the `wsvt` lines, put those two vtable addresses into `inject.c` with the pointers the cache holds at
the slots the code patches, and boot again; `fps:` then says whether frames follow.

### The same night, later: the real tables, and three bugs on the way to them

`wsvt=1` now finds the display object and prints the tables behind it. From the boot that worked (`esp-wsvt8`):

```
hakios: wsvt:   object[+0x168]+0x28 = vtable 0x1d582b018, 38 of 64 in QuartzCore, non-code at 6
hakios: wsvt:   object[+0x168]+0x30 = vtable 0x1d582b080, 50 of 64 in QuartzCore, non-code at 1
hakios: wsvt:   object[+0x168]+0x40 = vtable 0x1d582b148, 63 of 64 in QuartzCore, non-code at 0
hakios: wsvt:     +0xb0 holds 0x1885372e8 (QuartzCore)
```

So the display is a C++ object reached through the ObjC object's ivar at +0x168, and its own table is `0x1d582b148`
(63 of 64 entries are QuartzCore code; the other two tables are its bases). The slot offsets `inject.c` uses
(`0xb0`, `0x138`, `0x170`, `0x1a0`, `0x178`) were never the problem: the table's address was. A boot now installs
on the table it found (`wshook=1`, `install_virtual`: no expected value, the table is known by its shape).

Three bugs found and fixed on the way, each proven by a log:

1. **`say()` wrote to fd 2**, which backboardd replaces after startup: the constructor's lines appeared, the retry
   thread's and the timer's never did. It writes to `/dev/console` now (`esp-wshook2`).
2. **A thread that calls the window server's methods blocks** in its first call: `wsvt: attempt 0` was the last line,
   no crash, no restart. The object is now taken from the display's own `init` instead.
3. **`class_getInstanceMethod` finds inherited methods**: wrapping `-[CAWindowServerDisplay init]` wrapped
   NSObject's `init` and caught a thread's object (`display 0 is _NSThreadData`). Only a class's own method is wrapped
   now, and the log says when it is inherited (`CAWindowServerDisplay inherits -init; not wrapped`).
4. **A method called thousands of times filled the log's ring** with the same "left alone" line (Siri prewarm), which
   pushed the reports out. Each missing table says one line, then one line every 500.

**There is no `EAGLServer` class in backboardd** (`hakios: wsvt: no EAGLServer`), so the renderer hook cannot be
found that way; the window server's renderer is found through the display's own table instead.

The ESP cannot be written over USB: `oem esp` + `stage` of 48 MiB wedged the loader's command channel (it answered
`reboot` and nothing else until a cold power cycle). Every image this night was written from Lineage recovery over
adb, with the SHA-256 read back on the device before the reboot.

## 10 December 2026, night: iOS 16.5 again, and the window server presents frames

The iPadOS images were set aside and the iPhone X (20F66, `iPhone10,3`) user space was built from
`sysimage/`: `SYSIMAGE=../sysimage SYSTEM=1 ALONE=1 RC=rc.launchd userland/build.sh` gave
`root.apfs` 4 407 296 B and `system.apfs` 2 638 110 720 B. The loader's identity was made again from
`sysimage/DeviceTree.d22ap.im4p` (`xnuloader/mkidentity.sh`, 186 040 B) and `make loader` rebuilt
`BOOTAA64.EFI` (166 912 B). Kernel: `tools/make-kernel.sh -j8`, 15 536 480 B. ESP `f214ee5a…`
(64 MiB), first 256 MiB of `system.apfs` read back with the same SHA-256 as the host's file.

The run before this one panicked at 38 s, `kalloc.c:1167 Assertion failed: kt_count > 1`: the
`__builtin_xnu_type_summary` shim of `xnu-deps/hostinc/xnu_clang_compat.h` had been made
"data only" for xnu-12377, and that breaks kalloc's type counts on xnu-8796. The shim now answers
`PADDING|DATA` only when `<vm/vm_kern_xnu.h>` exists (xnu-12377), and the old mixed answer on 8796.

With the fixed kernel (`esp-165b.img`, `f214ee5a…`) the boot reached:

    -- the system image on /dev/ufs_SYSTEM as the root --
    [ ok ] mount the system image read only
    [ ok ] the system image is the root, this image on /redwood
    Darwin 22.5.0 iPhone10,3
    uname: Darwin 22.5.0 iPhone10,3
    === 38 checks, 0 failed ===
    backboardd[16] [Common] start window server...
    fps: 25 presented, 22 drawn, 0 flips, 0 lost, 13 held; drawing 15096 us a frame
    fps: 30 presented, 33 drawn ... drawing 14734 us a frame
    cputop: 233% in all: SpringBoard[7] 117% backboardd[16] 61% launchd.darwin[1] 43%

So for the first time the window server hands frames over on this tablet: 25 to 30 a frame second
are presented into the boot framebuffer, drawn on the CPU (no GPU: `gpu: none`), about 15 ms a
frame. The tablet's bench hooks still report `window server hooks INCOMPLETE` (their offsets are for
another cache) and are not needed for this path.

## 11 December 2026: the last image panicked at 38 s — it had no root image

The owner's report of the 10 December build ("text for a long while, then paragraphs of broken lines, then
`== log completed ==`") is a panic, not a long boot. The log (`fastboot oem log` + `get_staged`, 52,602 bytes) says:

    layout: payload 9c000000..9fffffff (moved), kernel 883004000..8842c7fff, ramdisk 8842c8000..8842c7fff …
    --- panic on MPIDR 0x1: IOFindBSDRoot: specified root memory device, md0, has not been configured @IOKitBSDInit.cpp:872
    panic(cpu 0 caller 0xfffffff007a75ce4): … @IOKitBSDInit.cpp:872
    == END OF LOG ==

`ramdisk 8842c8000..8842c7fff` is an empty range: the payload was built with `kernel=hakios-kernel` only.
The command line still had `rd=md0`, so the kernel looked for a memory root it did not have. The working image
before it (`f214ee5a…`) carried `ramdisk=userland/root.apfs` (4,407,296 B). Nothing about touch or the clocks
is proven by this run: the kernel stopped before the drivers started.

`xnuloader/mkpayload.py` now refuses that build: `rd=` in the command line with no `ramdisk=FILE` item exits
with `the command line has rd= but no ramdisk=FILE: the kernel would find no root`.

`build/esp-165d.img`, 67,108,864 B, SHA-256 `b099d67f7e4faac26c8931fb81546600a024fbd7e911ab4d66b07d42a2b37fca`,
has the same kernel (touch sampling every 2 ms with calibration arguments, `cpufreq_lit=1690000
cpufreq_big=1794000`) and the root image: `cmdline (344), kernel (15536872), kernel.ver, ramdisk (4407296)`.
It is built and hashed, not written to the tablet.

### The same image, written and booted (11 December 2026)

`build/esp-165d.img` was written to `userdata` from Lineage recovery over adb, read back with the same SHA-256,
and booted. This time the kernel reaches user space and stays: `Darwin 22.5.0 iPhone10,3`, the system image on
`ufs_SYSTEM` as the root, launchd, backboardd, SpringBoard, wifid and lsd all run (`cputop: 130% in all`), 7 CPUs
online. Log `/tmp/log-165d2.txt` (262,995 bytes), taken through the live channel (`usb_log=1`).

Three things the log settles:

- **The touch chip answers now.** `IC ID at 0x900000d0: 00 2c 10 02`, `CID major 0xa55a0a17`, `firmware major
  0x08020157`, 69 SPI transfers with 0 errors, and a report of 56 bytes (all zero with no finger on the glass).
  Whether a finger lands where the screen shows it is not yet known: no `hx83102: raw …` line is in this log, so
  nothing touched the glass while the samples were being logged. The driver now samples every 2 ms and can be
  calibrated from the boot args (`hx_x_min/max`, `hx_y_min/max`, `hx_swap`, `hx_flip_x/y`).
- **The CPU clock request does not work, and the reason is general.** Both DVFS calls fail with error 60
  (ETIMEDOUT): `dvfs: the A55s (cpucl0): 0 kHz (60) -> asked 1690000 kHz (60) -> now 0 kHz (60)`, and the same for
  the M3s. The PMIC's channel is silent too (`acpm: the PMIC did not answer on channel 2 (Speedy)`). No ACPM
  *request* has ever been answered on this tablet; only the SRAM tables are readable (the `bus: DVFS …` lines).
  `request_queue()` now prints the queue's own indices and the words it sent, once a channel, when a request times
  out: whether the APM read the request (its `in_rear`) and whether it made an answer (its `out_front`) says which
  half is wrong. CPU rate, the GPU's G3D clock and the audio block's clocks all go through this same path.
- **The window server presents frames, then idles.** `fps: 2 presented, 2 drawn … drawing 13914 us a frame` and then
  `fps: idle (0 refreshes in the last second; boot framebuffer)`: two frames were drawn on the CPU and nothing
  asked for more. The GPU is still `a51gpu=3` (its step 3 SMC answers 0), and Wi-Fi still reports the firmware's own
  panic record (`a51wifi: dump panic`).

### The screen, the touch area, the S-Pen and the DVFS channel (11 December 2026)

Not booted yet: this section records what changed in the source, not what a run showed.

- **One rectangle for the picture and the touch.** The screen is the panel: 1200 x 2000 pixels, which is what
  S-Boot scans out and what the boot's `fbwidth=1200 fbheight=2000` tells the iOS side. The touch driver now reads
  those same two numbers and maps the chip's 0..1199 x 0..1999 report across the whole picture, so the touch area
  and the screen cannot disagree. A line at start says it: `hx83102: the screen is 1200 x 2000 pixels and the touch
  fills it`.
- **Why a tap or a swipe felt unstable, and the three changes.** The chip rewrites its 56-byte report on every scan
  (about 120 a second) and the old loop read it every 2 ms, so many samples were read halfway through a write and
  carried a coordinate from one scan and a count from another. Now
  - the report is read when the chip's IRQ line is low, and at least every 8 ms otherwise (a tap still works when
    the line sticks high);
  - a sample whose coordinate is implausibly far outside the panel is dropped as torn (`plausible()`), where it used
    to be clamped to the edge and looked like a finger jumping to a corner;
  - a finger is lifted only after three samples in a row miss it (one torn frame used to lift and re-press it), and a
    finger that has not moved 2 pixels (`hx_deadband`) sends no MOVE, so the hand's tremor is not a swipe.
  The minute's line now ends with the torn samples: `… %llu torn, IRQ low` .
- **The S-Pen has a driver.** `drivers/input/touch/hakios.epen_w90xx.c`: the Wacom W9019 on CMGP HSI2C 6
  (0x11D40000, USI_2 mode word 0x11C12020), address 0x56, rail enable gpg3-1, pdct gpg0-1, IRQ gpa2-6, and the
  device tree's `max_coords = <22560 13536>` and `invert = <0 1 1>`. It reads the 14-byte report (ready bit,
  x, y, pressure, height, tilt), posts finger 16 to `/dev/hakios-touch`, and `inject.c` sends that record as a stylus
  (`kIOHIDDigitizerTransducerTypeStylus`) instead of a hand. Off unless `epen=1`; `epen_steps`, `epen_log` and
  `epen_poll_us` are the usual steps, the per-report log and the period. The queue's record has no pressure field,
  so a drawing application sees full pressure: pressure and tilt are read and logged only.
- **DVFS is asked on channel 5.** The tablet's device tree gives `acpm_dvfs` `acpm-ipc-channel = <5>`, and this
  firmware's channel 5 is a single-slot buffer (type 2). The driver used channel 0, which is a 15-deep queue that
  is not DVFS's; Samsung's `exynos_acpm_set_rate()` sends `{domain, kHz, FREQ_REQ, 0}` on the node's channel. The
  driver now takes channel 5 when it is a usable buffer and falls back to 0, and says which one it took.
- The boot line grows `epen=1` and keeps `fbwidth=1200 fbheight=2000`. The ACPM diagnostic from the previous run is
  in this build too, so the next boot says whether the APM read a request at all.

`build/esp-166a.img`, 67,108,864 B, SHA-256
`7216246eb2eb212cc6c92b2a76f66419c8ed8981636f6817658e96d886aa1ed6`: kernel
`2.1.13-scion-darwin22.5-exynos9611-g43f0fed5-dirty`, `cmdline (364), kernel (15537448), kernel.ver,
ramdisk (4407296)`. The three changed files compiled (`CC hakios.hx83102.o`, `CC hakios.epen_w90xx.o`,
`CC hakios.exynos_acpm.o`); the build ended on the usual kext symbol-set failures. It has not been written to
the tablet.

### `build/esp-166a.img` written and booted (11 December 2026)

Written to `userdata` from Lineage recovery over adb, read back byte for byte (on-device SHA-256 of the first
64 MiB `7216246e…aa1ed6`), and booted. Log `/tmp/log-166a.txt`, then `/tmp/log-166a2.txt` from the running kernel
(`usb_log=1`: `fastboot devices` shows `xnuloader` while iOS runs, and the loader's `reboot recovery` does not
leave it).

- **The screen and the touch area are the same rectangle.** `hx83102: the screen is 1200 x 2000 pixels and the
  touch fills it; a sample every 2000 us, a move at 2 pixels; raw / range x 0..1199, y 0..1999`. The chip answers
  (`IC ID 00 2e 10 83`, `sense_off ok`), and its five reports with nothing on the glass are 56 zero bytes. No
  `finger … down` line is in either log: the glass was not touched while the log was taken, so the aim and the
  steadiness are still not measured.
- **DVFS is now asked on channel 5 and still times out.** `acpm: channel 5: owner 4, type 2, a single-slot buffer
  of 1 x 16 bytes, by interrupt; requests at +0x73b0, answers at +0x7390` and `acpm: the PMIC's channel usable,
  DVFS's 5 usable`, then `dvfs: the A55s (cpucl0): 0 kHz (60) -> asked 1690000 kHz (60) -> now 0 kHz (60)` and the
  same for the M3s. So the channel was not the whole problem. The buffer path had no diagnostic of its own; the
  next build prints the answer slot, `INTSR1` and `INTMR1` when it times out, which says whether the APM read the
  request and did not answer, or never read it.
- **The S-Pen's bus is off.** `epen: the pen is out of its holder (pdct high); the bus answered 0 of 0 messages`,
  `epen-i2c: USI mode 0 (4 is I2C) …` (the write of 4 was lost: the CMGP register block was not clocked), then
  `epen: the chip did not answer (bus status 0x1)` every 4 ms. The rail, pdct and IRQ pins are read correctly.
  `build/esp-166b.img` adds CMU_CMGP's four gates (Samsung's cmucal SFR table: CMGP_BUS +0x2000,
  SYSREG_CMGP2CP +0x205c, I2C_CMGP02 PCLK +0x202c and IPCLK +0x2028, in the block at 0x11C10000).

### `build/esp-166b.img`: a panic in the S-Pen's clock writes (11 December 2026)

Written and booted; the log is `/tmp/log-166b.txt`. The ACPM diagnostic answered its question, and the S-Pen's
clock-gate attempt ended the boot:

- `acpm: channel 5 (buffer): no answer in 1000000 us to 00010002 00000000 00000001 00000000; INTSR1 0 INTMR1 0,
  the slot now 00000000 00000000 00000000 00000000`. The APM wrote nothing into the answer slot: it did not answer,
  and nothing here says it read the request (a single-slot buffer keeps no read index). So the doorbell reaches the
  mailbox and the APM does not act on it. Channel 5 is not the problem.
- `epen: step 2: …` and then nothing: **panic on MPIDR 0x102, "Unhandled implementation specific error"**, ESR_EL1
  `0xbf000002`, at 38 s. The next write in the driver was the CMU_CMGP gate list (0x11C10000 + 0x2000/0x205c/0x202c/
  0x2028). That block is powered down by the APM, and an access to it raises an SError. `build/esp-166c.img` has
  the gate list empty again (no CMU_CMGP writes), so the S-Pen bus stays silent but the boot stays up.
- Everything else matches 166a: the touch chip answers, no finger was on the glass, the codec answers on its
  bit-banged bus (`vendor ID 1 0x10ec`, `device ID 0x6451`).

### `build/esp-166c.img`: the boot is up and touch works (11 December 2026)

Image SHA-256 `d99eb03452e13a4ec4404d3b6b5739ab06d729423c811b2eba5df412f66f9b00`, log `/tmp/log-166c.txt`.
No panic: `epen` runs with no CMU_CMGP writes and the system reaches the desktop.

- `hx83102: the screen is 1200 x 2000 pixels and the touch fills it; a sample every 2000 us, a move at 2 pixels`.
- Touch was used 25 times. A minute line read `15008 looks, 5 reports, 0 errors, 1 torn, IRQ high; seen x 168..1194,
  y 5..1526`. So the chip answered, the samples were sane, and the fingers lifted.
- The taps came out in screen pixels inside 1200 x 2000 (`up at 500,1399`, `232,918`, `283,954`, `335,1174`, `450,240`).
  The `down` line prints the scaled 0..65535 value, the `up` line prints pixels; that is the unit difference, not a jump.
- `epen-i2c: USI mode 0 (4 is I2C) … gates 0 0 0 0` and `epen: the pen is out of its holder (pdct high); the bus
  answered 0 of 0 messages`. The pen's block is unclocked, so S-Pen does not work yet.
- ACPM: `channel 5: owner 4, type 2, a single-slot buffer of 1 x 16 bytes, by interrupt; requests at +0x73b0, answers
  at +0x7390`, and DVFS still reads 0 kHz. The APM does not answer on that channel.

### `build/esp-166d.img`: the edge scroll (11 December 2026, not yet booted)

The owner reported that a tap near an edge scrolls instead of tapping. Two causes are shut:

- `plausible()` allowed a raw value an *eighth of the range* past the edge (157 units in x). At an edge a torn sample
  passed, and the next sample jumped back, which UIKit reads as a drag. The slack is now the fixed `EDGE_SLACK` of 24
  raw units.
- A new `max_jump` (boot-arg `hx_max_jump`, 120 pixels) holds back any MOVE that crosses more than that between two
  samples, which a finger cannot do. A second sample that agrees with the held one lets it through (a fast flick), so
  only a single bad read is dropped. The minute line now says `N held back` too.

Image SHA-256 `3d686a0ee8be4e58345ee6c688a55655510673a90a9636d83309e08817039f14`.

### `build/esp-166e.img`: Wi-Fi firmware panic fix (11 December 2026, not yet booted)

166c ran with no mxconf ring drained (`a51wifi_aux=0`) and the S620 firmware panicked at 58 s: validated R4 panic
record (version 2, length 0xd4), HIP queues host == firmware (`01 00 01 08 00 08`), tx 0 rx 0. Decoded against
Samsung's `fw_panic_record.c` / `panic_record_r4_defs.h`: word 2 is the 1M-clock timestamp (~0xb50ff ticks), word 3
the 32K timestamp, words 4..21 are r0..r12/sp/lr/spsr/pc/cpsr, words 22..25 the panic info. PC `0x000d3158` (and
`0x000d32c0` on the restart) is the code that ran when it gave up; LR `0x0192911d` / `0x0192bad0`.

Cause: the firmware log stream (4096 4-byte packets at mxconf+152, ring 0x5000) had already taken 165 words before
step 5 started. Nobody read it, so it fills in under a minute. Samsung's hosts drain it with a thread
(`mxlog_transport.c`, `mif_stream_read`) and consume every management message (`mxmgmt_transport.c`,
`mif_stream_peek`/`peek_complete`, each signalling the read bit).

Fix in `drivers/wifi/a51/hakios.a51wifi.c`:

- `wifi_aux_service()` now always drains the log ring and the management to-AP ring (4 x 128-byte packets), on
  every service-loop pass and during step 5's 3 s wait. The read index is written back and the stream's read bit
  signalled in `wifi_aux_drain()`, as `mif_stream_read()` does.
- `a51wifi_aux` now gates only the two gdb rings (bit 1: 0x1000, bit 2: 0x3000); bits 0 and 3 are kept for old
  values' sake and no longer disable the log/management drains.

Image SHA-256 `459b99d193674302dacd759330ab2aa859ae9c9d374f1153e6d754a24d69ee44`. Cmdline = 166d's plus
`a51wifi_trace=1` (a line for each signal the service sends, so the last signal before any panic is visible).
It also carries the 166d touch edge-scroll fix (EDGE_SLACK 24, `hx_max_jump` hold-back), which was never booted.

To test: leave the tablet running 3-5 minutes and tap near the edges. Pass = no `tl: wifi at Ns radio recovery`
line, no reset loop, and touch does not scroll on edge taps. Then, with a `fw/wifi.conf` (ssid/psk) in the
ramdisk, the standing join should scan and connect; without it, en0 stays link-down and configd still has no
network service for en0 (the known `IPConfiguration 0x44e` gap).

## 11 December 2026: the eighth core, and the widget row still off the left edge

`build/esp-183.img` SHA-256 `80e200785aa3e5f30ea4255a1c8520e5b594305fa5a095ec3a945196663c30cf`, payload
`a80e05750c35bfa7fa51606f3b527fefddd5ba1d09997355b2a16fbecb036f8f`, written from Lineage recovery
(`dd if=/tmp/hakios-esp.img of=/dev/block/by-name/userdata bs=1M conv=fsync`) and read back identical.
Command line is esp-182's plus `core0=1`; nothing else changed, no driver was rebuilt.

What the boot log shows (`/tmp/live183.log`):

- `cores for the kernel, in the order it takes them: 1 2 3 100 101 102 103 0` and `early_log: topology: 8 cpus
  (max id 7), 1 clusters` (esp-181 said 7 cpus, max id 6: core 0, the one the loader stays on, was missing).
- Core 0 is listed but not started: `psci: cpu 7 (MPIDR 0x0) is the boot loader's core (core0=1): not started now;
  it comes once the storage no longer needs the loader (ufs=3's switch)`. So the eighth core runs only with `ufs=3`
  (the kernel's own UFS driver), which this image does not use (`ufs=2`, the loader's).
- Home screen, screenshot at 1200 x 2000: status bar correct, six-column grid, dock inside the panel, but the widget
  row starts about 10 pt left of the glass: the weather card's left edge is off-screen and only "No weather data"
  is readable. The row is not on the six columns' leading inset (24 pt) that the icons use.

Not changed by this image, and why (all read from the same log or from recovery):

- Wi-Fi: `a51wifi_aux` no longer gates anything since 166e; every ring is drained and the S620 firmware still panics
  at about 58 s with tx 0 rx 0. Unsolved.
- GPU: `a51gpu: clock step 1` reads ACPM's plugin table, but every ACPM *request* times out on this SoC
  (`no answer on channel 4 in 100 ms (INTSR1 0, tx rear 0 front 0)`), so `a51gpu_clock=3` never raises G3D and step 4
  (the GPU's registers) is not taken. The same timeout stops the audio path (`abox: 1: ACPM's AUD DVFS domain (9):
  not read, error 60`).
- Audio: the codec is up and readable (`rt5665: vendor ID 1 is 0x10ec`), the TAS2562 is one stereo part at
  `11d10000.hsi2c` address `0x4c` (`tas2562 7-004c`, channels 0x4c/0x4d) wired to ABOX UAIF2 (`0x14a50520`), and the
  AUD power domain is already on. No TAS2562 or RT5665 output driver exists in this tree yet, so nothing plays.

## 11 December 2026, second pass: the ACPM attach, against Samsung's own source

`build/esp-184.img` (`e9a7db73…`) was written and booted. Its one change was the GPU driver's ACPM wait, 100 ms to 2 s.
The log (`/tmp/live184.log`) says the attach request still got no answer at all:

    a51gpu: ACPM request ch=4 seq=1 words=0a010000/00000000/00000000/00000000
    a51gpu: ACPM: no answer on channel 4 in 2 s (INTSR1 0, tx rear 0 front 0)

Samsung's own driver was then read (LineageOS `android_kernel_samsung_exynos9820`, `drivers/soc/samsung/acpm/`:
`acpm.c`, `acpm_ipc.c`, `fw_header/framework.h`) and it settles the message format:

- an attach is `cmd[0] = 1 << 25 | plugin_id << 26` (`IPC_PRTC_DP_ATTACH` 25, `IPC_PRTC_ID` 26, three bits), the same
  bits this driver already sent — so the words were right;
- Samsung sends it on **the channel its acpm node names**, and `acpm.c:handle_dynamic_plugin()` waits for the reply's
  own id in `cmd[0]`; the framework's plugin id is word 4 of the framework table (`pid_framework`);
- `plugins_init()` copies `fw/<name>` to `base_addr & ~1` (this driver does) and attaches every plugin that is
  `is_attached == 0 && stay_attached == 1` — the fvp and tmu plugins are exactly that.

Also: Linux's own DVFS path sends rate requests **without waiting for a reply** (`response = false` for CPUCL0/1/2,
MIF, INT), and this driver's `a51_clock_set()` now decides on the clock's read-back instead of on the answer, so a
silent firmware is no longer read as a failed change. Step 3 still needs the TMU, so the chain is
attach -> TMU -> clock -> GPU registers.

`build/esp-185.img` (`ecfde10f4946b66045f95542cde0825f2e650cbd380ff5a75c8d28a3103b9f9c`, payload
`…`, kernel `5831d038…`) is built and not yet written. It picks the attach channel from `pid_framework` (owner of the
channel) instead of the hard-coded 4, says which channel that is, and prints our queue's and the firmware's indices
when a request goes unanswered. Nothing else changed.

## 11 December 2026, third pass: every ACPM channel has its own mailbox

`build/esp-186.img` (`2813ccc219d4a144c64f7c9090abd2a25f99bd2202e660b94ad38716ba299f19`, written from recovery and
read back identical) carried two new things: `acpm_probe=1`, which sends a read-only DVFS get (word 2 = 1) of every
domain 0..9 on every usable channel, and an attach that tries each channel in turn.

The log (`/tmp/live186.log`) is unambiguous:

    acpm: channel 0: owner 4, ... requests at +0x7110, answers at +0x7010
    acpm: probe: ch 0 DVFS get 0 -> 60 ... in 0..1 out 0..0 INTSR1 0
    acpm: probe: ch 1 DVFS get 0 -> 60 ...
    acpm: probe: ch 2 DVFS get 0 -> 60 ...
    acpm: probe: ch 5 DVFS get 0 -> 22 ...

No channel but the PMIC's ever answered, and none of them ever read a request. The PMIC (channel 2) does answer, so
the mailbox and the doorbell are right for it. Samsung's `framework.h` gives the reason: each channel carries its
own `mbox_addr` (last word but one of `struct channel_info`), and `plat_ops.get_mbox_addr(intr)` hands the firmware
one mailbox per interrupt. The driver rang `0x11900000` for every channel; that is the PMIC's shard's mailbox.

Fixed in the same pass: `drivers/soc/exynos/hakios.exynos_acpm.c` and `drivers/gpu/mali/hakios.a51gpu.c` now ring
`channel.mbox_addr` (used only when it looks like a physical address, `0x10000000..0x1fffffff`), and both say the
address they rang. `build/esp-187.img` (`34dfbfc8a3ed81c3f00f4909193f10d44e30b676c91f4fb73643edb9c8876b03`) is
built and not yet booted.

Also new: `tools/hkfb` (Rust, rusb) speaks the loader's fastboot so the ESP can be written over USB without
recovery: `hkfb cmd oem stop`, then `hkfb esp IMAGE`. Two things learned the hard way: a download is refused
while a kernel runs (`FAILa kernel is running (oem stop ends it)`), and after `oem stop` the loader's bulk OUT
endpoint stops taking writes for good (every later command times out, `lsusb` still shows `18d1:d00d`), so the
tablet has to be restarted by hand afterwards.

`build/esp-187.img` booted and settled the mailbox question the other way: every channel's table entry says
`mailbox 0xa1900000`, which is the APM's own address, not the AP's (the same value channel 3 carried as a queue
offset). The range guard rejects it and the driver falls back to `0x11900000`. So one mailbox for all channels is
right, and the shards' silence has another cause.

One bug of mine: 186's probe wrote into queues without checking for room. It advanced `in_front` past the
firmware's `in_rear` on channels 0 and 2, and after that even the PMIC's Speedy read failed ("acpm: the PMIC did
not answer on channel 2"). The probe now waits for room like a real request, and it skips the PMIC's channel.

`build/esp-188.img` (`97309388778e73fcb753b93708e23f2453e2643e9a96f61d8c68e08b6d2d991e`, written from recovery and
read back identical) ran the GPU clock path (`a51gpu=4 a51gpu_clock=3`, so the clock thread runs and the registers
are not read when it fails). What the log adds:

    a51gpu: ACPM channel 0: id 0 field 1 owner 4 type 1, 15 x 16, mailbox a1900000, poll 1
    a51gpu: ACPM channel 1: id 1 field 2 owner 4 ...
    a51gpu: ACPM channel 2: id 2 field 4 owner 8 ...
    a51gpu: ACPM channel 4: id 4 field 16 owner 1 ...
    a51gpu: ACPM channel 7: id 7 field 128 owner 16 ...
    a51gpu: clock: step 1: plugins attached 2b, to attach 14; GPU PLL con0 a0a00412

`field` is `1 << id` on every channel, so the doorbell bit the driver already uses is the one the firmware's
mailbox status register carries. The attach of plugin 2, tried on channels 4, 0, 1, 2, 5, 6 and 7 at 400 ms each,
was read by none of them (`our queue read 0 of 1`): only the shard behind the PMIC's channel runs at all in this
boot. Open: what wakes the other shards (the APM's own peritimer, `EXYNOS_TIMER_APM_TCVR`, whose address is in the
9610 device tree and is not in this tree).

Not proven, unchanged by this pass: GPU registers, the G3D clock, audio, battery, and Wi-Fi (the S620 firmware
still panics after about a minute with tx 0 rx 0).

## 11 December 2026, fourth pass: the tablet's own device tree, from Lineage recovery

The tablet was in Lineage recovery with adb, so its own device tree and the vendor kernel's log were read off it
(`/sys/firmware/fdt`, decompiled with `dtc`; `dmesg`). The numbers this port needs, as the device states them:

- `acpm_ipc reg = <0x11900000 0x1000>, <0x02039000 0x15000>`, `initdata-base = 0x6f00` -- what this kernel uses.
- `acpm` node (`samsung,exynos-acpm`): `reg = <0x11820000 0x1000>`, reg-name `timer_apm`, `peritimer-cnt = 0xffff`,
  `acpm-ipc-channel = <4>`, `fvmap_offset = 0x6000`.
- `acpm_dvfs`: `acpm-ipc-channel = <5>`. `acpm_tmu`: `<7>`. `clock-controller@0x12100000` (CMU, 0x8000): `<0>`.
- `mali@11500000`: `g3d_cmu_cal_id = <0xb040004>`, `power-domain = <0x0a>`, `gpu_dvfs_table` 11 levels x 7 words,
  top `0x101148` (1 053 000 kHz), `gpu_dvfs_bl_config_clock = gpu_dvfs_start_clock = 0x3f7a0` (260 000 kHz),
  `gpu_max_clock = 0x101148`, `gpu_dvfs_start_clock`, `gpu_temp_throttling` 6 levels.
- `sm5713-fuelgauge` with its battery table; the vendor log shows the gauge is read over I2C in recovery
  (`sm5713_fg_get_property: psp = ...`), not over ACPM Speedy.

The vendor kernel's own log says two things that change the plan:

    [0.413852] exynos-acpm 11820000.acpm: acpm probe
    [0.414313] exynos-acpm-ipc 11900000.acpm_ipc: acpm_ipc probe
    [0.804097] exynos-acpm: Loading exynos9610_acpm_fvp.fw firmware ... OK
    [0.804210] [ACPM] plugin(id = 2) attach done!
    [0.804353] [ACPM] plugin(id = 4) attach done!
    ... exynos-dm: [cpufreq_cl0] This doesn't need to send policy to ACPM   (the same for cl1, intcam, cam, disp, aud, dvfs_gpu)

So Android attaches the two plugins at 0.8 s, and its DVFS manager does not send policy messages to the ACPM. This
kernel attached them from the GPU's thread, which starts only after the small image is mounted (past launchd).
`esp-189` moved the attach into the ACPM driver's own early thread, with the file taken from the RAM disk
(`acpm_attach=1`, on by default). It runs early now:

    acpm: the PMIC's registers 0x00 and 0x01: 00 10
    acpm: attach: plugin 2 ("exynos9610_acpm_fvp.fw", 5120 bytes at 0x9000) on channel 4: 60 ...
    ... channel 0: 60, channel 1: 60, channel 7: 60, channel 5: 6 (a buffer, not a queue)
    acpm: attach: plugin 2 is 0 now (the firmware writes it)

The attach is still read by nobody, and the early start is therefore not the cause. `esp-190` (built, not yet
written) adds a dump of the mailbox's registers 0x00..0x3c and clears INTMR0 and INTMR1 (`acpm_unmask=1`): a shard
whose AP-to-APM interrupt the boot left masked would look exactly like the silence seen on channels 0, 1, 4 and 7
while channel 2 answers.

`esp-190` (`e5401c250b74197bec30518791ddadfb7d57302730c4b1931efd4749ab6693e9`) booted and answered the mask
question:

    acpm: mailbox 0x00..0x3c: 00000000 ... (all sixteen words zero)
    acpm: the masks cleared: INTMR0 0 INTMR1 0
    acpm: the PMIC's registers 0x00 and 0x01: 00 11
    acpm: attach: plugin 2 ... on channel 4: 60 ...

The whole mailbox block reads zero, before and after the masks are cleared, while the PMIC's channel answers in the
same boot. Two readings fit: the registers really are idle (nothing pending) and the PMIC's shard polls; or the block
is not clocked in this boot and every doorbell written to it goes nowhere, which would leave exactly the channels
that wait for an interrupt silent. The device tree gives the ACPM its own interrupt (`acpm_ipc interrupts = <0 0x26
0>`, SPI 38) and no clock property; the gate for it is not in the node. Android's clock driver is
`samsung,exynos9610-clock`, and its gate list is what would name it.

Next steps that the evidence points at, in order: (1) find and enable the mailbox's clock gate (CMU register for the
APM/mailbox block), then re-run the attach; (2) send the DVFS get on the channel the device tree names for it,
channel 5 (`acpm_dvfs`), which is a single-slot buffer channel -- the driver has a buffer path but the GPU driver
has only ever used channel 0.

## The APM's clock gates (Samsung's own cal-if tables)

The tables are in `drivers/soc/samsung/cal-if/exynos9610/` of
`Exynos9611Development/android_kernel_samsung_universal9611` (branch AOSP): `cmucal-sfr.c` has the block bases and
the register offsets, `cmucal-qch.c` the gate list. What this SoC's ACPM needs:

- `SFR_BLOCK(APM, 0x11800000, 0x8000)` -- CMU_APM. The `acpm` node's timer_apm (`0x11820000`) sits inside it.
- `QCH_CON_APM_CMU_APM_QCH`   APM + `0x302c`  (bit 0 enable, bit 1 clock request)
- `QCH_CON_INTMEM_QCH`        APM + `0x3038`  (the ACPM's SRAM)
- `QCH_CON_MAILBOX_AP2CP_QCH` APM + `0x3058`  (the AP-to-APM mailbox)
- `QCH_CON_MAILBOX_APM2AP_QCH` APM + `0x306c` (the answers' way back)
- `SFR_BLOCK(G3D, 0x11430000, 0x8000)` -- CMU_G3D, which this port already uses (PLL_CON0 at +0x120).

Samsung's clock driver opens these because its device tree gives every block a `samsung,cmu-...` node; this kernel
has no clock driver, so nothing ever opened them. A mailbox block that is not clocked reads all zero and a doorbell
written to it goes nowhere -- which is exactly the `acpm: mailbox 0x00..0x3c: 00000000 ...` line of esp-190, and it
explains why only the PMIC's shard answered: that one polls the SRAM and needs no doorbell.

`esp-191` (built) writes those four gate registers at ACPM setup (`acpm_gates=1`, on by default) and prints each
register before and after, then prints `INTGR0`, `INTSR0` and `INTSR1` right after every attach doorbell.

## esp-191..194: the mailbox is clocked, the doorbell latches, the APM does not dispatch

- esp-191: the four QCH gates read `0x3f0002`, so they were already open; writing them changed nothing but proved it.
  From that boot the mailbox block answers at all (before, `0x00..0x3c` read all zero).
- esp-192: `rang 0x100000` -> `INTGR0 0x100000`, `INTSR0/INTMSR0 0x100000`, `INTMR0 0`. The bit is pending and not
  masked, and it never clears. The mask-sense theory is dead.
- esp-193: ringing the plain bit (`1 << channel`) reads back 0 at once, so `INTGR0` is a generate register that
  self-clears; "the bit was taken" from that test means nothing. The vendor source settles the position:
  `apm_interrupt_gen()` in `drivers/soc/samsung/acpm/acpm_ipc.c` writes `(1 << id) << 16`, which is what this port
  already did.
- esp-194: the APM's peritimer is already running (TCON `0x10051`, TCNTO `0xffff`, TCNTB `0xad8c`); the vendor's
  `peritimer-cnt` write zeroes TCNTB and drops the start bit, so the timer is left alone from now on. `0x11901000`
  (a second mailbox block) is empty, all zeros.
- The vendor's register map (`acpm_ipc.h`) and channel layout (`framework.h channel_info`, 0x48 bytes) match this
  port's constants exactly, including `rx_*` = AP-to-APM and `tx_*` = the answers, and `mbox_addr` at 0x40.
- Conclusion so far: the AP queues a correct attach command on channel 4, rings the correct bit, and the APM leaves
  the interrupt pending forever. That is the APM's NVIC not taking the interrupt, which no AP-side write in this
  block changes; the one shard that answers is the PMIC's, which polls shared memory and needs no doorbell.

## esp-195: the GPU answers, and a job runs from a program

ESP `603bc1a9ad2afc305ee5b2adfefccdbec3904d0c9dc337c7b4a99d4e542a1724`, kernel `2.1.13-scion-darwin22.5-exynos9611-g43f0fed5-dirty`,
command line `a51gpu=8 a51gpu_keep=1 a51gpu_gates=1 a51wifi=8 a51wifi_trace=1 …`. Written from Lineage recovery (read-back SHA matched), booted
healthy: `Darwin 22.5.0 iPad7,5`, `init: process 1, started as /sbin/launchd`, `=== 38 checks, 0 failed ===`, SpringBoard.

Why the GPU never answered before: its three QCH gates in the CORE block were shut. With `a51gpu_gates=1` the driver reads and opens them
before the first GPU register read:

```
a51gpu: the G3D's gates as found: CMU_G3D +0x2028 200000, +0x2030 200000, +0x2040 200000; CORE mapped, +0x3130 3f0002, +0x317c 3f0002, +0x31bc 3f0002
a51gpu: the G3D's gates now:      CMU_G3D +0x2028 200000, +0x2030 200000, +0x2040 200000; CORE +0x3130 3f0003, +0x317c 3f0003, +0x31bc 3f0003
```

`CORE` is `0x120f0000` (Samsung's `cmucal-sfr.c`: `SFR_BLOCK(CORE, 0x120f0000, 0x8000)`); the QCH gate names are `QCH_CON_LHM_AXI_D_G3D_QCH`
(0x3130), `QCH_CON_LHS_AXI_P_G3D_QCH` (0x317c) and `QCH_CON_PPCFW_G3D_QCH` (0x31bc), and bit 0 is the gate, the same bit the APM's QCH gates
use. The three `CLK_CON_GAT_GOUT_BLK_G3D_*` gates at `CMU_G3D` +0x2028/0x2030/0x2040 already read `0x200000` and did not change. The clock
tree was never the problem: `PLL_G3D con0 a0a00412` is 260 MHz with the G3D on it, and the domain read `G3D_STATUS 3000f` (on).

With the gates open the whole sequence ran:

```
a51gpu: GPU_ID 62210010: product 6221 (a Mali-G72), version r0p1
a51gpu: L2_FEATURES 7120206, TILER_FEATURES 809, MEM_FEATURES 1, MMU_FEATURES 2830
a51gpu: AS_PRESENT ff, JS_PRESENT 7, GPU_STATUS 0, GPU_IRQ_RAWSTAT 100
a51gpu: reset done (GPU_IRQ_RAWSTAT was 100), GPU_STATUS 0, GPU_ID 62210010
a51gpu: ready: L2 1, shader cores 7, tiler 1 (GPU_IRQ_RAWSTAT 600)
a51gpu: address space 0 set (AS_STATUS 0, MMU_INT_RAWSTAT 0)
a51gpu: job header: exception status 1, first incomplete task 0; result c0ffee11 (wanted c0ffee11)
a51gpu: the GPU ran a job: it wrote c0ffee11 through its own MMU
a51gpu: THE GPU STAYS ON for programs: address space 0 at 885034007, interrupts 97/98/99
a51gpu: interrupt 98 (JOB) arrives
a51gpu: interrupt 99 (MMU) arrives
```

And a program used it: `/redwood/bin/mali_test` opened HakiosMali, read `GPU_PROD_ID 0x6221`, `SHADER_PRESENT 0x7`, `MMU_FEATURES 0x2830`,
mapped a 16 KB buffer at `0x2000000` in the GPU's space, submitted job `33554432`, and the GPU wrote `0xc0ffee01` into it.

Two build facts found on the way, both needed for a full build to link:

- `hakios.exynos_abox.c` (the merged `fork/ios27-audio-bt` version) names the 9810's audio block unconditionally, and this SoC's header has
  none of `EXYNOS_CMU_AUD_PA`, `EXYNOS_ABOX_SFR_PA`, `EXYNOS_ABOX_PMU_AUD_*` or `EXYNOS_ABOX_ABOX_DTZPC_ARG`: a full build stops there. ABOX is
  now off in the device fragment until the audio step puts the tablet's own numbers (abox@0x14A50000, CMU_AUD 0x14810000,
  sysmmu@0x14920000, abox_gic@0x14AF0000) in the header.
- `CONFIG_HAKIOS_MALI` and `CONFIG_HAKIOS_A51GPU` cannot be built together: `hakios.mali.c/.cpp` and `hakios.a51gpu.c/hakios.a51mali.cpp`
  define the same `hakios_mali_*` entry points and the same `HakiosMali` IOKit class (55 duplicate symbols). The A51's pair is the one this
  SoC uses. The 9611's G3D numbers the S9+ driver needs are in the SoC header for later (`EXYNOS_GPU_PLL_CON0 0x120`,
  `EXYNOS_GPU_PLL_CON2 0x108`, `EXYNOS_GPU_PMU_G3D_CONFIGURATION 0x4060`, `EXYNOS_GPU_PMU_G3D_STATUS 0x4064`, `EXYNOS_CMU_G3D_PA`).

Next for the GPU: move `PLL_G3D` up from S-Boot's 260 MHz to 455 or 572 MHz by writing `CMU_G3D` +0x120 (M/P/S) and +0x108 itself, since
ACPM's DVFS channel never answers, then draw through Mesa's Panfrost (`tools/mesa/hakios-drm`).

## esp-196: PLL_G3D moved to 572 MHz by hand, and the GPU still runs

ESP `36139de7847df81503714a60d309b3c0e8988862285fd7fcd6f65809ee7b5c52`, command line `a51gpu=8 a51gpu_keep=1
a51gpu_gates=1 a51gpu_pll=572 …`. Written from recovery (read-back SHA matched), booted healthy: `Darwin 22.5.0 iPad7,5`,
`init: process 1, started as /sbin/launchd`, `=== 38 checks, 0 failed ===`.

ACPM's DVFS channel never answers, so the PLL is written directly (`a51gpu_pll=MHz`). PLL_G3D is `CMU_G3D` +0x120 and its
mux is `CMU_G3D` +0x100 bit 4, both from Samsung's `cmucal-sfr.c` for this SoC. The boot value `0xa0a00412` is M 160,
P 4, S 2 = 26 x 160 / 4 / 2 = 260 MHz, which is what the S9+ port's packing gives too.

```
a51gpu: PLL_G3D to 572 MHz (M 176, P 4, S 1, VCO 1144 MHz): con0 a0a00412, +0x108 0, +0x100 0 before; LOCKTIME = 600
a51gpu: PLL_G3D now a0b00411 (M 176, P 4, S 1), +0x100 now 10: the G3D on the PLL
a51gpu: GPU_ID 62210010: product 6221 (a Mali-G72), version r0p1
a51gpu: reset done (GPU_IRQ_RAWSTAT was 100), GPU_STATUS 0, GPU_ID 62210010
a51gpu: the GPU ran a job: it wrote c0ffee11 through its own MMU
```

So the G3D now has 572 MHz of clock (Samsung's own limit for this SoC), the G3D switch mux selects the PLL, and the
write-value job still passes with no fault. Nothing yet measures the GPU at 572 against 260: the compositor does not use
the GPU, so the only GPU work in a boot is the driver's own self-test.

## Sound: what the tablet's own numbers are (not yet playing)

The merged ABOX driver is the S9's. This tablet's audio facts are now in the SoC header, from its own device tree and
from Samsung's `cal-if/exynos9610/pmucal_local_exynos9610.h` (`dispaud_on`, `dispaud_save`):

- abox@14A50000: `sfr` 0x14A50000, `sysreg` 0x14810000, `sram` 0x14B00000 (0x35000); `abox_gic` 0x14AF1000 (gicd) and
  0x14AF2000 (gicc); `sysmmu@14920000`; `pinctrl_2@14A60000` (gpb0..gpb2).
- pd-dispaud@11864000, cal_id 0xb1380006, `need_smc = <0x14810204>`; PMU DISPAUD configuration 0x4000 (0xf on), status
  0x4004.
- The audio clock block is DISPAUD at 0x14980000 (`SFR_BLOCK(DISPAUD, 0x14980000, 0x8000)`): PLL_AUD `PLL_CON0` 0x0160
  (bit 4 the mux, bit 29 stable, bit 31 enable), `PLL_CON1` 0x0164, `PLL_CON2` 0x0168, `PLL_CON3` 0x016C, `PLL_CON4`
  0x0170, `PLL_LOCKTIME` 0x0000; `DIV_CLK_AUD_AUDIF` 0x1800, `DIV_CLK_AUD_BUS` 0x1808, `DIV_CLK_AUD_CPU` 0x180C,
  `DIV_CLK_AUD_UAIF0` 0x1824, UAIF1 0x1828, UAIF2 0x182C, `DIV_DISPAUD_BUSP` 0x1830, `MUX_CLK_DISPAUD_BUSD` 0x1004,
  `PLL_CON0_MUX_CLKCMU_DISPAUD_AUD_USER` 0x0100 (PLL_CON2 0x0108); the UAIF clock gates 0x2000/0x2004/0x2008 and their
  reset gates 0x2010/0x2014/0x2018; the ABOX clocks 0x2020, 0x2024, 0x2028, 0x202C, 0x2034, 0x2038; the SMMU's 0x20B0;
  the DISPAUD QCH gates 0x3014 (ACLK), 0x3018 (BCLK0), 0x301C (BCLK1), 0x3020 (BCLK2), 0x3040 (GPIO); and in CORE
  `QCH_CON_LHS_AXI_P_DISPAUD_QCH` 0x3170.
- `UEFI`'s power sequence also names 0x7000/0x7004 as the QCH debug read of ABOX.

What still stops it: the merged driver reads and writes the S9's PMU-only `ABOX_CPU_*` and pad-retention registers, which
this SoC's PMU does not have, and its RT5665 driver only reads the codec's ID. ABOX therefore stays out of the kernel
until that port, and no sound plays.

## esp-197..199: ABOX answers; its clock step still stops the boot

- esp-197 (`448bf698…`, `abox=2`): the audio block answers at the tablet's addresses. `PMU AUD_STATUS = 0x3000f` (domain
  already on), SMC `0x82000410 (1, 0x14810204)` returned 0, `ABOX IP_INDEX` at `0x14a50000` = `0x41424f58` ("ABOX"),
  `VERSION 0x1110000`, `REMAP_ADDR 0x14b00000`. Boot healthy, 38 checks 0 failed. Steps 1 and 2 write nothing.
- esp-198 (`22178a5a…`, `abox=3`): did not reach iOS; the tablet came back to Lineage recovery and the loader had no log to
  hand over. Two mistakes found on reading the code back: `HAKIOS_SOC_HAS_ABOX_CMU_DISPAUD` was never set, so the driver
  ran the S9's clock branch with this SoC's offsets, and nothing opened the two TOP gates and the CORE QCH that clock the
  DISPAUD block, so the first register read there would hang the CPU (the same fault the G3D had before esp-195).
- esp-199 (`9f01767c…`, written from recovery, `abox=3`): sets `HAKIOS_SOC_HAS_ABOX_CMU_DISPAUD 1` and opens
  `CMU_TOP 0x12100000` +0x2038 (DISPAUD_AUD) and +0x203C (DISPAUD_CPU), and `CMU_CORE 0x120f0000` +0x3170
  (QCH_CON_LHS_AXI_P_DISPAUD_QCH), printing each before and after. **Not tested**: after its boot the loader stopped
  answering `fastboot oem log` (the command times out), so no log was read and the tablet needs a power cycle.

### esp-199: tested, and the audio clock block faults

esp-199 booted `abox=3` as far as step 3's gates and then faulted. The last lines before the panic:

```
abox: 3: the gates in front of DISPAUD: TOP +0x2038 0x200000, +0x203c 0x200000; CORE +0x3170 0x3f0002
abox: 3: CMU_TOP GATE DISPAUD_AUD (0x12102038): 0x200000 -> wrote 0x200001, reads 0x200000 (NOT what was written)
abox: 3: CMU_TOP GATE DISPAUD_CPU (0x1210203c): 0x200000 -> wrote 0x200001, reads 0x200000 (NOT what was written)
abox: 3: CMU_CORE QCH DISPAUD (0x120f3170): 0x3f0002 -> wrote 0x3f0003, reads 0x3f0003
abox: 3: now TOP +0x2038 0x200000, +0x203c 0x200000; CORE +0x3170 0x3f0003
cpu_signal failed in DebuggerXCallEnter
```

The CORE QCH took its bit 0 and reported the write; the two TOP gates did not, and the next access (the first read of the DISPAUD
block at 0x14980000, by `cmu_ratio`) faulted. Samsung's own field list for that register (`cmucal-sfr_exynos9610.h`) names three
fields, not one enable bit: `..._DISPAUD_AUD_CG_VAL`, `..._DISPAUD_AUD_MANUAL` and `..._DISPAUD_AUD_ENABLE_AUTOMATIC_CLKGATING`.
So the gate is a Samsung clk-gate with a manual/gating-value pair, and bit 0 is not its enable. The next step is to take those
three fields' bit positions and write MANUAL + CG_VAL, as the vendor driver does, before the block is read.

esp-200 = esp-196 again (`36139de7…`, no `abox=`): written from recovery and booted to confirm the tablet is left healthy --
`Darwin 22.5.0 iPad7,5`, `=== 38 checks, 0 failed ===`, `PLL_G3D now a0b00411` (572 MHz).

### esp-201: a read-only look at the audio clock block (built, not written)

`abox=3 abox_ro=1` reads `PLL_AUD` (LOCKTIME, CON0..CON4), its mux, `DIV_AUDIF`, `DIV_BUS`, `DIV_UAIF1`, `DIV_UAIF2` and the
DISPAUD QCH and UAIF2 gates, prints them, and returns before the first write. It answers one question: does the block at
0x14980000 answer reads at all, or did esp-199 fault on the read rather than on the write. ESP `426932eb4398bd1f75966b14ce8e9e7ea71851ea2c2931a558660b0626587f57`.
Not written: the tablet was running esp-200 and `fastboot oem reboot` puts it back in the loader, not in Lineage recovery.

### esp-203: the audio clock block answers, and PLL_AUD is already running

`abox=3 abox_ro=1` reads only. ESP `45b6a73c7b8568c8346b3677faf0991cf1e450cb9e81ea8a1771932a5dcdcd20`, booted healthy
(`=== 38 checks, 0 failed ===`):

```
abox: 3: abox_ro: SYSREG_AUD +0x0 0, +0x4 0x3ee, +0x8 0
abox: 3: abox_ro: about to read the audio clock block at 0x14980000
abox: 3: abox_ro: DISPAUD +0x0 0x79e, PLL_CON0 (+0x160) 0xa02d0110
```

So the block at 0x14980000 **is** reachable for reads, and esp-199's panic was not a read fault: it was on the first write
inside `cmu_ratio()` (or on the gate write before it). esps 199 and 202 both stopped there, so the write is the suspect.

`PLL_CON0 0xa02d0110` is the S9+/Samsung packing the port uses: enable bit 31 set, stable bit 29 set, M = 0x02d = 45,
P = 0x01 = 1, S = 0. 26 MHz x 45 = 1170 MHz, and with the K of `PLL_CON3` that is the 48 kHz family's 1179.648 MHz. The
bootloader left `PLL_AUD` running.

### esp-204 and esp-205: the boot says which read faults, but no USB

esp-204 was booted without `abox_w` in its command line (its own command line is what the loader prints, and it has no
`abox_w=1`), so it could not have run the write test it was meant to run: nothing is concluded from it.

esp-205 (`0b5dbb97…`) carried `abox=3 abox_ro=1 abox_w=1 abox_stop=1` and `usb_log=1`, and showed no USB at all for
200 s (`fastboot devices` empty, no 18d1/04e8 device every 10 s). Its log was read back later, without USB, out of
userdata at 63 MiB (`tools/read-raw-log.sh`; magic `HAKIOSLG`, the loader's raw copy), 195,946 bytes:

```
[   40.824124]: abox: 3: abox_ro: PLL_CON1 0xf300, CON2 0x30000003, CON3 0x5eff, CON4 0x8000000f; MUX_AUD 0x10 (CON2 of the mux 0)
[   40.824169]: cpu_signal failed in DebuggerXCallEnter
panic(cpu 4 caller 0xfffffff007467aa8): Unhandled implementation specific error
ESR_EL1 0x00000000bf000002 FAR_EL1 0x00000001db09501a
```

The kernel booted to userspace (launchd, bluetoothd, configd all logged) and died 40.8 s in, inside step 3, one line after
the PLL and mux reads: the next statement was the six-way divider read (`DIV_AUDIF`, `DIV_BUS`, `DIV_UAIF0`, `DIV_UAIF1`,
`DIV_UAIF2`, `DIV_BUSP`), and `lr 0xfffffff007503138` is `_step_clocks+0x168`. So esp-199's `ESR 0xbf000002` is one of
those divider reads, not a write: the `abox_w=1` write test sat behind them and never ran.

### esp-206: the audio clock block takes writes

esp-206 (`2bc32c9e…`, `abox=3 abox_ro=1 abox_w=1 abox_stop=1`) put the write test before the divider reads and handed the
log back. Read from userdata at 63 MiB (172,529 bytes) in recovery:

```
[   40.822065]: abox: 3: abox_w=1: about to write PLL_LOCKTIME back with the value it reads (0x79e)
[   40.822074]: abox: 3: abox_w=1: the write was taken; it reads 0x79e
[   40.822085]: abox: 3: abox_stop=1: dump complete; hand the log back to the loader now
```

So a write to the audio clock block (0x14980000 + 0x10) holds its value, and reads answer: the block is **not** write
protected, and esp-199's and esp-205's faults were not writes. The step's readings:

```
SYSREG_AUD +0x0 0, +0x4 0x3ee, +0x8 0
DISPAUD +0x0 0x79e; PLL_CON0 (+0x160) 0xa02d0110 (EN, LOCK, M 45 P 1 S 0)
PLL_CON1 0xf300, CON2 0x30000003, CON3 0x5eff, CON4 0x8000000f
MUX_AUD 0x10; MUX_UAIF1 0, MUX_UAIF2 0
QCH ACLK/BCLK0/BCLK1/BCLK2/GPIO all 0x3f0002; gates ACLK, BCLK_UAIF2, UAIF2, SMMU all 0x200000
ABOX SYSPOWER 0, QCHANNEL_DISABLE 0; UAIF2 CTRL0 0x1000010, CTRL1 0
```

`PLL_AUD` was already running and locked, so the clock the path needs is there before step 3 asks for it.

### esp-207: step 3's writes and the tone (booted, log not read yet)

esp-207 (`bc0ae505…`) drops `abox_ro`/`abox_w`/`abox_stop` and runs `abox=7 abox_secs=3`: the real step 3 (the divider
writes, `PLL_AUD`, the three Q-channels), then pins, UAIF1, the route, and 3 s of the 1 kHz tone through the amplifiers.
`loader_return_after=70` so the log comes back even if the run does not end by itself, and `cmu_ratio()` now says its
divider's name before the first access, so a fault there names the divider.

Written from recovery (readback SHA-256 equal to the file) and booted. No USB device appeared in 300 s; the log was read
out of userdata at 63 MiB in recovery (196,310 bytes). It ends on the first divider:

```
abox: 3: the gates in front of DISPAUD: TOP +0x2038 0x200000, +0x203c 0x200000; CORE +0x3170 0x3f0002
abox: 3: CMU_TOP GATE DISPAUD_AUD (CG_VAL + MANUAL) (0x12102038): 0x200000 -> wrote 0x200003, reads 0x200000 (NOT what was written)
abox: 3: CMU_TOP GATE DISPAUD_CPU (CG_VAL + MANUAL) (0x1210203c): 0x200000 -> wrote 0x200003, reads 0x200000 (NOT what was written)
abox: 3: CMU_CORE QCH DISPAUD (0x120f3170): 0x3f0002 -> wrote 0x3f0003, reads 0x3f0003
abox: 3: about to set DIV_CLK_AUD_BUS at CMU_AUD +0x1804 (mask 0x7, value 0x1)
panic(cpu 5 ...): Unhandled implementation specific error
ESR_EL1 0x00000000bf000002 FAR_EL1 0x000000023b80401a ELR_EL1 0xfffffff007504808
```

`0xfffffff007504808` is `_cmu_ratio+0x68`: the fault is the read of `CMU_AUD +0x1804` itself, before anything is written.
Two faults in the table:

- **`DIV_CLK_AUD_BUS` is at 0x1808, not 0x1804.** 0x1804 is not a register of this SoC's DISPAUD block, and this SoC aborts
  on a hole instead of reading 0. Samsung's own table (`cmucal-sfr.c`, exynos9610): `CLK_CON_DIV_DIV_CLK_AUD_BUS 0x1808`
  `[2:0]`, `_AUDIF 0x1800 [8:0]`, `_UAIF0 0x1824`, `_UAIF1 0x1828`, `_UAIF2 0x182C`, `CLK_CON_DIV_DISPAUD_BUSP 0x1830`,
  `MUX_CLK_AUD_UAIF0/1/2 0x1010/0x1014/0x1018`, the UAIF gates 0x2000/0x2004/0x2008 and 0x2010/0x2014/0x2018, `ACLK`
  0x2020, `SMMU_ABOX` 0x20B0, the QCHs 0x3014/0x3018/0x301C/0x3040 and `QCH_CON_SMMU_ABOX_QCH 0x3060`, PLL_AUD 0x0160 /
  CON3 0x016C / LOCKTIME 0x0000. Every other offset the driver uses is the table's: only `DIV_CLK_AUD_BUS` was wrong.
- **The TOP gate's fields are bit 21 (`CG_VAL`) and bit 20 (`MANUAL`)**, not bits 0 and 1: that is why both reads came back
  unchanged. The two gates already read `CG_VAL` 1 (the DISPAUD audio clock is on), so the fault was the address, not the
  clock.

### esp-208: the fixed divider address (booted, log not read yet)

esp-208 (`51e30f5c…`) is esp-207 with `DIV_CLK_AUD_BUS` at 0x1808 and the two TOP gates written as bits 21 and 20; its
command line is esp-207's (`abox=7 abox_secs=3`, `loader_return_after=70`). Written from recovery (readback SHA-256 equal) and booted; the loader came back over USB about 150 s after the reboot, so
the run ended by itself and the raw log was written. Read out of userdata at 63 MiB in recovery (1,048,560 bytes: the raw
copy is cut at 1 MiB, so the end of the run is not in it).

**The whole speaker path ran.** Steps 3-7 all took their writes:

```
abox: 3: CMU_TOP GATE DISPAUD_AUD (0x12102038): 0x200000 -> wrote 0x300000, reads 0x300000
abox: 3: CMU_AUD DIV_CLK_AUD_BUS (0x14981808): 0x5 -> wrote 0x1, reads 0x1
abox: 3: CMU_AUD DIV_CLK_AUD_AUDIF (0x14981800): 0x17 -> wrote 0xf, reads 0x1000f
abox: 3: CMU_AUD DIV_CLK_AUD_UAIF1 (0x14981828): 0x1 -> wrote 0x2f, reads 0x1002f
abox: 3: PLL_AUD 1179648040 Hz; so ACLK 589824020, AUDIF 73728002, UAIF1's BCLK 1536000
abox: 4: GPIO_AUD gpb1 CON: 0 -> wrote 0x2222, reads 0x2222
abox: 5: gpb1-0..3 with the UAIF on: 2707, 167, 0, 0 changes in 4000 reads over 1741 us
abox: 6: ABOX ROUTE_CTRL0 (UAIF1 SPK): 0 -> wrote 0x20, reads 0x20
abox: 7: RDMA0 stopped after 1 us; 192161 bytes a second read (192000 is 48 kHz 16-bit stereo)
abox: 7: the guard: peaks in 3277, out 3660 (of 32768); least gain 0.0 dB; peaks limited in 0 frames
abox: 7: no amplifiers' driver registered (hakios_abox_set_amp): UAIF1 runs and nothing is heard
```

So the clock tree, the pins (BCLK toggling at the pins), the route, RDMA0 (exactly 192,000 bytes a second: 48 kHz, 16-bit
stereo) and the 3 s tone all work; the tone reached UAIF1's pins and **nothing drove a speaker**, because on this tablet the
speakers are not on UAIF1 at all.

### esp-209: the speaker path this tablet has (UAIF2 and the TAS2562s)

The tablet's own sound device tree says it: `"SPEAKER", "ABOX UAIF2 Playback"`, with `tas2562@4c` on `hsi2c_3` as that
link's codec (`ti,left-channel` 0x4c, `ti,right-channel` 0x4d, reset `gpg2-2`, pins `gpm2-0` SCL and `gpm3-0` SDA). So:

- `drivers/audio/abox/hakios.exynos_abox.c`: new `abox_uaif=2` moves every UAIF register, the Q-channel
  (`QCHANNEL_DISABLE` bit 4, `QCH_CON_ABOX_QCH_S_BCLK2` 0x3020), the divider and mux (0x182C, 0x1018), the pins (gpb2-0..3
  at GPIO_AUD +0x40) and `ROUTE_CTRL0`'s field ([11:8]) to UAIF2.
- `drivers/audio/codec/hakios.tas2562.c` (new, `tas2562=N`): a bit-banged I2C master on the pins the device tree gives
  hsi2c_3, the reset on gpg2-2, and Samsung's own register values for 48 kHz, 16 bits, I2S, two channels (MISC 0xcf, TDM4
  0x13, clock 0x0c, TDM2/TDM5/TDM6 per side, TDM0 0x08, TDM1 0x02, power 0x02). It hands itself to ABOX as the
  amplifiers' driver, so UAIF2's start turns both on and its stop off.

esp-209 (`8fc43c63…`) carries `abox=7 abox_secs=6 abox_gain=96 abox_uaif=2 tas2562=2`: a 6 s tone at +12 dB (the guard's
most, peaks 3277 x 4), so that it is heard across the room. Written from recovery (readback SHA-256 equal) and booted; the
loader came back over USB, so the log is in the raw slot again, to be read in recovery.

### esp-210: the pin order tried both ways (and a false answer)

esp-209's log shows the amplifier was never reached: `tas2562: gpm2-0 SCL LOW, gpm3-0 SDA high; 0x4c does not answer on
hsi2c_3`. So esp-210 (`fcdb13ee…`) tried both pin orders on every boot, cleared the bus with nine clocks before each try,
and printed the level of both lines. Its log: with gpm3-0 as the clock, 0x4c "answered", every register read back 0x00, and
gpm2-0 read LOW whatever its role. That answer was not the amplifier.

### esp-211: the pin banks were mapped one bank too far

The cause was in the driver, not the chip. `ml_io_map(PINCTRL_1_PA + GPM2_OFF, 0x40)` mapped from gpm2's base while every
access kept the controller's offsets (0x040 for gpm2, 0x060 for gpm3), so each access landed on the bank after it: gpm4 and
beyond. gpm2-0 and gpm3-0 were never touched, and an untouched gpm4-0 reads low, which is where esp-210's "answer" came
from. esp-211 (`1eafecc4…`) maps the controller from 0x11C20000 for 0x100 bytes and keeps 0x040/0x060.

### esp-212 and esp-213: not a hang, and the amplifiers answer

esp-211 and esp-212 wrote no kernel log, and that was read as a hang. It was not one. This board has no log partition, so
after a run the loader **echoes the whole kernel log to the screen a character at a time** (log.c, `write_logs_echo`: the
echo path is taken when there is no `logdump` block device). The log is saved first — the raw slot before the echo — so
nothing is lost, but the echo of a megabyte takes tens of minutes and looks like a machine printing code forever. The
owner's report of esp-213 fixed that: **it reached SpringBoard**, then the endless lines started.

So the boot was never broken. esp-213 (`95471688…`) is esp-211 with the probe cut back to one pin order (gpm2-0 SCL,
gpm3-0 SDA, the order the device tree lists them in), no bus clear and no two-order loop, and the corrected mapping kept.
Its log, from the raw slot, read in recovery:

```
tas2562: reset gpg2-2 driven high, and it reads high
tas2562: gpm2-0 SCL high, gpm3-0 SDA high
tas2562: 0x4c answers with gpm2-0 SCL, gpm3-0 SDA; power control reads 0x0e
tas2562: 0x4c: power control (shutdown while it is set up) (0x02) = 0x02, reads 0x02
... every register of book 0 page 0 reads back what was written (misc 0xcf, TDM4 0x13, clock 0x0c,
    TDM2 0x90 left / 0xa0 right, TDM5 0x41/0x43, TDM6 0x40/0x42, TDM0 0x08, TDM1 0x02) for 0x4c and 0x4d ...
tas2562: the set-up did not hold on both amplifiers: not handed to ABOX
```

So both amplifiers answer on this port, gpm2-0 and gpm3-0 are the bus (gpm2-0 the clock), the reset on gpg2-2 works, and
Samsung's register values hold. The one thing that failed was this driver's own check: the software reset (reg 0x01, bit 0)
**clears itself**, so a chip that took it reads back 0x00, and `write_reg()` counted that as a failure. The set-up was
thrown away over a register that had done exactly what it was told. Meanwhile ABOX ran the whole speaker path:
`abox: 6: ABOX ROUTE_CTRL0 (UAIF1 SPK) … wrote 0x200, reads 0x200` (the UAIF2 field), RDMA0 at 192 KB/s for 6 s, guard
peaks in 3277 out 14570 — into two amplifiers that were still shut down.

### esp-214: the speakers play

esp-214 (`af548ee2…`) is esp-213 with one change: the software reset is written with `i2c_write()` and no read-back check
(the bit clears itself), so it can no longer fail the set-up. Its log:

```
tas2562: 0x4c: software reset written (the bit clears itself)
... all 13 register writes read back what was written, for 0x4c and 0x4d ...
tas2562: both set up for 48 kHz, 2 x 16 bits, I2S, shut down; handed to ABOX's UAIF2
tas2562: start: both amplifiers out of shutdown (power control 0x00)
tas2562: status playing: power control 0x4c active (0x00), 0x4d active (0x00)
tas2562: stop: both amplifiers shut down (power control 0x02)
```

**The owner heard the 6 s tone.** That is the proof, and it is the only kind that counts for a speaker: the log shows the
amplifiers taken out of shutdown and back, and the ear shows sound. What the log adds to it: 12 dB of gain
(`abox_gain=96`), a 6 s tone, the guard peaking at 3277 in and 14570 out of 32768, and nothing limited.

The speaker path is therefore: ABOX UAIF2 (`abox_uaif=2`) → its CMU_AUD dividers and PLL_AUD (esp-208) → `ROUTE_CTRL0`
field [11:8] = 0x2 → gpb2-0..3 pinmux → the two TAS2562s on hsi2c_3 (0x4c left, 0x4d right), reset on gpg2-2, 48 kHz /
16-bit / I2S, book 0 page 0 only. It still stops at the end of the run: the tone is ABOX's own, played during kernel init,
not yet what iOS writes. That is the next step for audio (iOS's audio driver has to come through this hook), not a repair.

### esp-215 to esp-219: the raw log never wrote, and why that was not the problem

esp-215 to esp-218 were spent on a raw log of the run, at 63 MiB of userdata (`xnuloader/log.c`). It never appeared: the
64 MiB read-back of esp-217 and of esp-218 was byte-identical to the image that was flashed, and the region held no
`HAKIOSLG` header. The reason is in the code, not the storage: `raw_save_log()` runs from `write_logs()`, which runs when
the kernel **returns** to the loader (`loader_return_after=200`), so a run that ends with the tablet restarted into
recovery, before those 200 s, leaves nothing behind. `raw_log_every=` only adds a periodic write on top of that.
Commit `96b16254` (the periodic write) was abandoned for this; the esp-219 boot line has `raw_log_every=0` again.

**The sound fault was found by reading the payload, not the log.** esp-218's `EFI/hakios/payload.bin` holds
`kernel`, `ramdisk`, `cmdline`, `kernel.ver` -- and its 4,423,680-byte `ramdisk` (the `userland/root.apfs` of that
build) carries no `aboxsound` job: `abox=8` with no `abox_tone=1` plays no kernel tone, and the launchd job that would
have played the iOS tone (`/redwood/etc/rc.jobs`) was still the default one. **Nothing asked for sound**, so no
`abox: 8:` line, no `tas2562: start:`, and nothing to hear. The two amplifiers themselves were last proven good in
esp-214.

esp-219 (`a0a9f932…`, 64 MiB read-back identical) is esp-218 with a new `ramdisk` built by
`RC_JOBS=rc.jobs.aboxsound userland/build.sh` (its `/redwood/etc/rc.jobs` runs
`/redwood/bin/sound_test springboard wait 3 route tone 6 wait 2 raw 6`) and `abox_tone=1` added to the boot line, so
the kernel's own 6 s tone comes first as the known-good reference and the job's tone follows it. The rest of the boot
line is unchanged (`abox=8 abox_secs=6 abox_gain=96 abox_uaif=2 tas2562=2`).

The lesson for this board: the payload is an input to every hypothesis about user space. Check what the ramdisk holds
before a flash (`xnuloader/mkpayload.py` writes it from `userland/root.apfs`; the two must be the same size) -- a
missing file in it looks exactly like a driver that did not run.

### esp-219 and esp-220: two faults in the inputs, both of them mine

esp-219 was booted and gave the first readable log in a while (`fastboot oem log` + `fastboot get_staged`, 78,481 bytes),
because the kernel **panicked** and returned to the loader. The amplifiers were not at fault: both TAS2562s were set up,
every register read back, and the pair was handed to `abox_uaif=2`, 30 s before anything else went wrong.

```
WARNING: the kernel command line is TRUNCATED: 32 characters of the payload's cmdline did not fit in the 607 the
kernel has; the last argument is cut
--- panic on MPIDR 0x0000000000000101: Process 1 exec of /sbin/launchd failed, errno 2 @kern_exec.c:6960
```

- **The boot line was 32 characters too long** (`BOOT_LINE_LENGTH` 608 in `xnuloader/loader.c`; the loader writes 106
  characters of its own first). The line the kernel got ended at `ip`: `ipad=1`, `raw_log_every=0` and the new
  `abox_tone=1` never arrived. Nothing is lost by that, since the tone esp-214 played is step 8's 6 s one (`abox=8
  abox_secs=6`), not step 7's, so `abox_tone=1` needs no room at all.
- **The small image had no `/sbin/launchd`.** `userland/build.sh` with no options leaves it out; it exists only in the
  `ALONE=1` build (see "The small image must be built with ALONE=1" above). The 15:23 rebuild for esp-219 dropped the
  flag, so `userland/root.apfs` came out 20,480 bytes smaller than esp-214's and process 1 had nothing to exec.

esp-220 (`6e890339…`, 64 MiB read-back identical) fixed both: `userland/root.apfs` from
`ALONE=1 RC=rc.launchd RC_JOBS=rc.jobs.aboxsound ./build.sh` (4,423,680 bytes, `/sbin/init` and `/sbin/launchd` both
there, `/redwood/etc/rc.jobs` still ending in
`/redwood/bin/sound_test springboard wait 3 route tone 6 wait 2 raw 6`), and a boot line without `debug=0x8` (the loader
writes its own) and without `raw_log_every=0` (its default), 601 of 607 characters.

esp-220's run got further and found the third fault in the inputs:

```
-- the system image on /dev/ufs_SYSTEM as the root --
  mount /dev/ufs_SYSTEM: No such file or directory
[FAIL] mount the system image read only
...
ufs: the loader's page at a1818000 is not one this kernel knows (magic 0, version 0, size 0)
```

The kernel takes the **last** `ufs_shared_pa` on the line, and the payload still carried its own
`ufs_shared_pa=0x00000000a1818000` from an older, smaller payload. This loader had put its block-service page at
`a1819000` and wrote that value itself, so the kernel looked at the wrong page, made no `/dev/ufs_SYSTEM`, the system
image could not be mounted, init fell through to `exec /sbin/launchd.darwin` ("No such file or directory") and stopped.
The rest of init's 36 checks passed except the audio plug-in one, which needs the system image. **The payload must not
carry `ufs_shared_pa` at all**; the loader's own value is the one that matches the page it filled.

### esp-221: SpringBoard, and the job that waited for a ringer that never came

esp-221 (`d6cd7e7c…`, read-back identical) is the first boot in this set that reaches iOS. Its log is 1,332,673 bytes,
taken with `fastboot oem log` + `get_staged` after the run returned:

```
cmdline: … bootcpu=1 cpus=8 … rd=md0 system_apfs=ufs_SYSTEM loader_return_after=200 … abox=8 abox_secs=6 abox_gain=96
         abox_uaif=2 tas2562=2 … fps_log=1 ipad=1          (no TRUNCATED warning: 462 of 607 characters)
-- the system image on /dev/ufs_SYSTEM as the root --          (no mount failure, no FAIL line)
=== init: process 1, started as /sbin/launchd ===
$ exec /sbin/launchd.darwin
com.apple.xpc.launchd|… Darwin Bootstrapper Version 7.0.0 …
backboardd[17] [SystemShell] … jobLabel: com.apple.SpringBoard; pid: 7 …
fps: 10 presented, 10 drawn, … boot framebuffer
```

So the whole chain now holds: the loader's page is the one the kernel reads, `ufs_SYSTEM` mounts, Apple's launchd
runs, SpringBoard gets pid 7, the window server presents frames, and wifid, lsd, configd and the rest are up.

**Still no sound, and the reason is the job, not the amplifier.** The demo job ran:

```
=== /redwood/etc/rc.jobs ===
$ /redwood/bin/sound_test springboard wait 3 route tone 6 wait 2 raw 6
abox: 8: /dev/hakios-audio plays through ABOX; the amplifiers start when iOS plays
```

Nothing followed the `$` line. `sound_test`'s first word, `springboard`, calls `wait_for_ringer()`, which polls
`com.apple.springboard.ringerstate` for up to 600 s and only then plays; this boot never set that state, so the program
was still in the loop when `loader_return_after=200` ended the run at 200 s. The tone was never asked for, so the
amplifiers were never taken out of shutdown (`tas2562: start:` never appears).

esp-222 (`47b75a38…`) changes the job and the run length, nothing in the kernel or the amplifier driver:

- `userland/rc.jobs.aboxsound` is now `/redwood/bin/sound_test raw 6 wait 2 route tone 6`: the six seconds go **first**
  and **straight to `/dev/hakios-audio`** (no audio server, no ringer wait, `raw()` in `src/sound_test.c`), then `route`
  says where Darwin thinks its sound goes, then `tone 6` through an audio queue. Rebuilt with
  `ALONE=1 RC=rc.launchd RC_JOBS=rc.jobs.aboxsound ./build.sh` and checked in the image
  (`apfs.py cat userland/root.apfs /etc/rc.jobs`).
- `loader_return_after=86400` instead of 200, so a run lasts as long as the tablet is on and the ear has time; the log
  is read with `fastboot oem log` while it runs.

### esp-222: iOS plays through /dev/hakios-audio

esp-222 (`47b75a38…`, read-back identical) is the first run where a program on iOS makes the speakers sound. The demo
job plays straight to the kernel's device, and the log follows it all the way:

```
sound_test: a tone of 1000 and 440 Hz at 0.50 of full scale for 6.0 s, straight to /dev/hakios-audio
tas2562: start: both amplifiers out of shutdown (power control 0x00)
tas2562: status playing: power control 0x4c active (0x00), 0x4d active (0x00)
abox: 8: from iOS 288000 frames (0 lost), 288000 fed, 1 periods short of frames
sound_test: 288000 frames written straight to the device
tas2562: stop: both amplifiers shut down (power control 0x02)
```

288,000 frames is six seconds at 48 kHz: the ear and the log agree. **Heard on the tablet: one tone, six seconds.**

The same run says what is still missing for Darwin's own audio path -- the audio queue, not the device:

```
sound_test: route: 0 outputs, volume 0.00
sound_test: route: the system's output context is missing, 0 devices
sound_test: AudioQueueAllocateBuffer: 268435459
```

`AudioQueue` needs `coreaudiod`, and this system image has no `coreaudiod` at all (`apfs.py ls userland/system.apfs
/sbin` names no audio daemon; `/System/Library/LaunchDaemons` is a symlink to `/redwood/LaunchDaemons`, and no job there
starts one). init's own check agrees: `[FAIL] our audio device in the audio server's plug-in directory (the system image
has none)`. So the second tone is not a kernel or amplifier fault: Darwin has no audio server to ask, and the system
image carries neither the server nor our `HakiosAudio.driver` in `/System/Library/Audio/Plug-Ins/HAL`.

That is a `userland/system.apfs` job (select the audio server and its frameworks into the 2.6 GB image, and let
`build.sh` put the HAL driver in the system volume), not a payload job.

Also learned: with `loader_return_after=86400` the run stays up, and `fastboot oem log` + `get_staged` still answers
**while the kernel runs**, so the log can be read at any point of a live run.

### esp-223: the audio server was in the image all along

esp-223 (`cba9fdf0…`, read-back identical) adds one launchd job: **`com.apple.mediaserverd`**, iOS's audio server.
There was nothing to rebuild in the system image. The investigation that found this:

- no `coreaudiod` exists in the iPadOS 16.5 root filesystem or in its OS cryptex (checked with `7z l` on
  `sysimage-ipad/rootfs.dmg` and `cryptex.dmg`): on iOS the audio server is `mediaserverd`, not `coreaudiod`;
- `usr/sbin/mediaserverd` **is** in `userland/system.apfs`, and so is the link
  `/System/Library/Audio/Plug-Ins/HAL/HakiosAudio.driver -> /redwood/lib/HakiosAudio.driver`;
- no job started it: `userland/build.sh`'s `DARWIN_JOBS` list and `mkjobs.py` both left it out.

`build.sh` gains `MEDIA=0`-guarded `com.apple.mediaserverd` (next to wifid and configd), and the run shows it:

```
(pid/8 [mediaserverd]) <Notice>: Service stub created for com.apple.avfaudio.devicetest.service
hakios: audio: asked of object 2 (Speaker) what it does not have: 'auto' (0x6175746f), scope 'glob', element 0
hakios: audio: asked of object 9 (Codec) … object 7 (Actuator) … object 5 (Hawking) …
sound_test: a tone of 1000 and 440 Hz … straight to /dev/hakios-audio
tas2562: start: both amplifiers out of shutdown  … status playing … stop
sound_test: 288000 frames written straight to the device
```

So the audio server runs, our HAL is in its plug-in directory and it walks the device's object tree. The raw tone played
again. What did **not** happen is the second tone: the job's next word was `route`, which asks `AVAudioSession` for the
output route and waits on the audio session; it printed nothing, so `tone 6` never started.

esp-224 (`…`) therefore orders the job `sound_test raw 6 wait 2 tone 6 route`: both tones play first, and `route` -- the
one word that can wait -- comes last.

### esp-224: one tone, and the audio queue that waits for a session nothing provides

esp-224 (`5364663a…`, read-back identical) plays the raw tone exactly as esp-222 did -- and this run's ABOX guard says
the data was real sound, not silence:

```
sound_test: a tone of 1000 and 440 Hz at 0.50 of full scale for 6.0 s, straight to /dev/hakios-audio
tas2562: start: both amplifiers out of shutdown (power control 0x00)
abox: 8: the guard: peaks in 16383, out 19322 (of 32768); least gain -11.3 dB; peaks limited in 0 frames
abox: 8: three seconds of silence: stopping the amplifiers; what iOS wrote peaked at 16383 of 32768
tas2562: stop: both amplifiers shut down (power control 0x02)
sound_test: 288000 frames written straight to the device
```

16,383 is half of 32,768: the kernel saw exactly the amplitude the program asked for, and the amplifier path took it out.

The second tone, `tone 6` through `AudioQueue`, never started: nothing was printed between the end of the raw tone and
the end of the log, and `tone()` prints its `AudioQueueStart:` line immediately after starting the queue. So the program
is inside `AudioQueueNewOutput()`, waiting. Two facts from the same run:

- **`com.apple.audio.AudioSession` has no provider.** Nothing in the log creates or answers that name (in earlier runs
  wifid's lookup of it failed with "No such process"), and an audio queue is built on top of that session.
- `mediaserverd` is up and has our device: `hakios: audio: asked of object 2 (Speaker) … object 9 (Codec) … object 7
  (Actuator)`.

So the next step for Darwin's own audio is not the speaker path but the session: find which process claims
`com.apple.audio.AudioSession` in Apple's image (SpringBoard's job or mediaserverd's) and why it does not register here.

Also worth knowing: the guard's "three seconds of silence" line is the kernel's own end-of-stream rule for the amplifier,
so a short tone always ends with an explicit stop, and the phrase does not mean the tone was silent.

### esp-225: three notes an ear can count, and every audio service is there

esp-225 plays what an ear can judge before it asks the system anything: 880, 1320 and 1760 Hz at 0.9 of full
scale, one second each and then two, straight to `/dev/hakios-audio`. The guard took them in:

```
abox: 8: the guard: peaks in 29490, out 23197 (of 32768); least gain -14.3 dB; peaks limited in 129300 frames
```

29,490 of 32,768 is the 0.9 the program asked for, so that path plays real sound. `sound_test` also gained
`probe`, which asks the bootstrap namespace for the audio system's Mach services by name. All of them answer:

```
sound_test: probe: com.apple.audio.AudioSession      is there (0)
sound_test: probe: com.apple.audio.AudioQueueServer  is there (0)
sound_test: probe: com.apple.mediaserverd            is there (0)
```

So the block of the audio queue is **not** a missing name, which is what esp-224 assumed. `mediaserverd` holds
every name, and `AudioQueueNewOutput` still does not answer (a 36 s deadline now ends the wait, so the job goes
on and the log says so).

### the loop without a flash: `hkfb ramdisk` and a 63 MiB ESP

Two things cost a trip through recovery for every test, and neither has to:

- `oem esp` over the cable refuses a 64 MiB image by 1 MiB: its limit is `PAYLOAD_MAX_SIZE - 0x100000`
  (63 MiB, `0x03f00000`). A 63 MiB image (`mkfs.vfat -C -F 32 -n HAKIOS build/esp-NNN.img 64512`) is taken,
  and the last MiB of userdata, which no FAT of that size reaches, stays as it was. `oem esp` is also allowed
  while a kernel runs; the download that follows is not.
- `oem stop` ends the running kernel, and then `oem esp` + `reboot` boots the new volume. `oem run` after a stop
  does **not** work: the firmware answers 0 to CPU_ON for the kernel's core, but the core never arrives
  (`stage 0`), because the kernel it just stopped left that core on. `reboot` resets the machine and is the
  way back.

`tools/hkfb` gained `ramdisk IMAGE` (oem ramdisk + download + `oem run`) for the case of a ramdisk-only test on a
machine whose cores are fresh.

### esp-226: the queue blocks even when it goes first, and a 15 s wait for a system sound

esp-226 runs `probe tone 6`, then `ps -A`, then the three notes. The queue still answers nothing after 36 s, so
the raw path is not what leaves the device in a bad state. `ps` shows `mediaserverd` alive (0.79 s of CPU, not
spinning).

### esp-227: the system sound server takes the request and never finishes it

esp-227 plays the three notes at 2 s, 2 s and 3 s (a one-second note can end before the amplifiers are out of
shutdown, and its guard line then reads `peaks in 0`), then asks the system two questions:

```
sound_test: system sound 1104
sound_test: system sound 1104: no word of its end in 15 s
sound_test: the system sound server: answered in 15.1 s
sound_test: the audio queue (AudioQueueNewOutput, AudioQueueStart): NO ANSWER in 36 s
```

So `mediaserverd` **is** listening: `AudioServicesPlaySystemSound` returns, the request is taken. What never
comes is the end of the sound, and the audio queue's answer. Its CPU time is 1.00 s over the whole boot: it is
waiting, not working. Our HAL is walked by it (`hakios: audio: asked of object 2 (Speaker) ...`) and then never
asked to play (no `hakios: audio: playing`). The next question is therefore inside mediaserverd's audio engine,
between the device walk and the first start, not in the names, the session or the speaker path.

### esp-228: a trace of every property, and the audio server stops asking

`audio_plugin.c` now says every property call the audio server makes when `HAKIOS_AUDIO_TRACE` is in the
environment (`mkjobs.py` passes it to every job), and `start_io` is said in every case. esp-228 shows:

- 361 audio lines, all of them the boot's enumeration: `dev#`, `hidn`, `tran`, `dflt`, `sflt`, `stm#`, `pft `,
  `pfta`, `srt`/`nsrt`, `ring`, `saft`, `ltnc`, `ctrl`, `scci`;
- the last line is `get object 9 'hidn'`; after that the plug-in is never asked anything again, and
  `hakios: audio: start_io` never appears -- not when the system sound is played (`system 1104`, taken and
  never finished) and not when the audio queue waits;
- what the server asked for and did not get: `cust`, `cstb`, `clok`, `auto`, `accs`, `taps`, and once
  `clk#` (the clock device list, which this plug-in has none of).
- `dflt` and `sflt` on the speaker's output scope are answered true, so the missing default device is not it.

So the wall is inside `mediaserverd`: it finishes enumerating the devices, then never starts one. The
speaker, its formats and its clock are not the question; the audio server's own engine is.

### esp-229: MediaRemote is not the missing route either

`route` (AVAudioSession's outputs) blocked in esp-224, and AVOutputContext said the system's output context
was missing. That context and the route are `mediaremoted`'s, and it was not in the job list. esp-229 adds
`com.apple.mediaremoted` (`MEDIA_REMOTE=0` leaves it out). It starts and runs (pid 9), and nothing changes:
the system sound is still taken and never finished, the audio queue still answers nothing in 36 s, and
`sound_test route` still does not print. The three notes play as before (guard peaks in 29490).

The next thing to look at is therefore mediaserverd's own audio engine, after `AudioComponentRegistrar`:
what the audio server does between "all devices enumerated" and "start the default device". Candidate: the
`com.apple.audio.AudioComponentRegistrar` and `com.apple.coremedia.volumecontroller.xpc` names are held by
mediaserverd but its `AudioSession`/`AudioQueueServer` handlers may be armed only once its audio system has
started -- and that start is what never happens.

### esp-231 to esp-233: the screen was never dark because iOS failed -- the panel's brightness was never set

The report "it did not reach SpringBoard" was a black screen, and the log said something else: SpringBoard
spawned (pid 7), connected to backboardd, dismissed the boot overlay and laid out its layers. What never
happened was a displayed frame worth counting -- and the panel's backlight was never given a value above zero.

What the three boots said:

- **esp-231** (audio server left out, `MEDIA=0 MEDIA_REMOTE=0`): still `fps: 1 presented`. So the audio server
  was not what kept the screen dark; that was a wrong suspect and it is now ruled out.
- **esp-232** (`backlight=2 panel_br=128`): the first boot ever with a brightness line in the kernel's log,
  `decon: brightness 128 sent: code 1524/3030 (05 f4)`, and `fps: 10 presented`. But iOS took the brightness
  over (backlight=2 is the step that applies what CoreBrightness asks) and asked for 0.05, then 0.000:
  `backlight factor:0.000000` twice and a second `Set Blanked: YES`. The screen went dark 40 s after it lit.
  **iOS's own brightness is the number that is wrong here, not the panel.**
- **esp-233** (`backlight=1 panel_br=128`): brightness 128 is sent at start and iOS cannot take it back
  (backlight=1 says what is asked and applies nothing), and the screen stays lit: `fps: 37 presented`, one
  `Set Blanked` at boot and none after. A screenshot of the framebuffer (`fastboot oem screenshot`) shows
  the Settings page with the clock at 5:34: the system is at its own UI, drawn by its own compositor.

So the working boot line has two words this port did not have:

```
backlight=1 panel_br=128
```

`panel_br=N` sets the panel's brightness once, at the display driver's start (DCS 0x51 over DSIM0); it is what
makes the screen visible at all on this phone. `backlight=2` must **not** be used until iOS's own brightness is
right, because it hands the display to CoreBrightness, which asks for zero in this environment (there is no
ambient light sensor to read). The working line is kept in `devices/gta4xlwifi/configs/cmdline-ipad.txt`.

Judge this by the picture, not by the log alone: `fps: 1 presented` and a lit panel look the same in words.
