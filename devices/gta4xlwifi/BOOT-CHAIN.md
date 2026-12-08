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
| `build/esp.img` | 67,108,864 | `3e60c94d63f7447bc5f8c079da215244d191ec650c84be908d19bd9ece57bc33` | FAT32, label `HAKIOS`, 64 MiB: `\EFI\BOOT\BOOTAA64.EFI` (the loader, 158,720 B) and `\EFI\hakios\payload.bin` (15,525,464 B). `tools/mkesp.py` + `mkfs.vfat`/`mcopy`. |
| `userland/root.apfs` | 4,194,304 | `51e4b686bf7bf37b524952f4c1a5e5d2578a3695b910e5732733176196aa03f3` | The writable root (1,024 blocks of 4,096; 598 free). |
| `userland/system.apfs` | 2,638,110,720 | `81bdc6fb346c7906e0267674e84e37ed50363ac5244ff7fda6ba21eb7838bb26` | The Darwin system: 44,402 files (3.1 GB) chosen out of the IPSW's root filesystem, plus the OS cryptex, the App cryptex and the arm64 dyld shared cache (2.6 GB, 43 files). |

The kernel itself is `hakios-kernel` (15,525,248 B, Mach-O 64-bit arm64, SHA-256
`d020be1c0001d6b6faae2fec7fe96b8e666b76219be9c7f31b15b2eb4198bf64`, `kernel.ver=2.1.13-scion-darwin22.5-exynos9611-gde83888c-dirty`).
It is inside `payload.bin`, so `build/esp.img` carries it.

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
