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
