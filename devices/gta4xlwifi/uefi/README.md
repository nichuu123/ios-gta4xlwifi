# The Galaxy Tab S6 Lite's UEFI platform

`apply.sh` puts this platform onto HakiOS's UEFI (Mu-Silicium with HakiOS's changes and banner) and builds
it, the way `scion-starlte/uefi/apply.sh` does for the S9. The boot chain it feeds is
`S-Boot → BOOT shim → UEFI (SILICIUM_UEFI.fd) → xnuloader → XNU` (docs/plan.md).

```
uefi/apply.sh                     execs ../../../uefi/apply.sh gta4xlwifi
uefi/files/Platforms/Samsung/gta4xlwifiPkg/
    gta4xlwifi.dsc                platform: PCDs, panel size, libraries, components
    gta4xlwifi.fdf                the FD layout (FVMAIN_COMPACT)
    gta4xlwifi.dec                package declaration (empty, as the A51's)
    DeviceBuild.py                stuart build definition
    Include/APRIORI.inc           DXE dispatch order
    Include/DXE.inc               the DXE modules
    Library/MemoryMapLib/         this tablet's memory map (verified, see below)
    Library/KeypadDeviceLib/      the three keys on gpa1
uefi/files/Silicon/Samsung/S5E9611Pkg/
    …                             the SoC: GpioBank, PlatformSec, PlatformUfsLib (+ UfsCal),
                                  PlatformUsbFn, S5E9611Pkg.dsc.inc — carried verbatim
uefi/files/Resources/Configs/gta4xlwifi.toml
                                  FD base/size, boot-image layout, DTB path
uefi/files/Resources/DTBs/        where the builder's own DTB lands (not tracked, see below)
```

## Where this comes from

The SoC is the A51's SoC, and this tablet's device tree says so in every address that matters: the GIC-400
at `0x12301000`/`0x12302000`, the four pinctrl banks the `GpioBankLib` list names (`0x11850000`,
`0x14A60000`, `0x13490000`, `0x139B0000`), the S2MPU09 on the Speedy bus at `0x11A10000`, the UFS host at
`0x13520000` with UniPro `0x13510000` and UFSP `0x13530000`, and the DECON at `0x148B0000`.

So `files/Silicon/Samsung/S5E9611Pkg/`, `Include/APRIORI.inc`, `Include/DXE.inc` and
`Library/KeypadDeviceLib/` are the A51 port's files (`AnkitChoudhary-1/Hakios-Galaxy-A515F`,
BSD-2-Clause-Patent / MIT-0 per file, see CREDITS.md). What changed for this tablet:

- **Cookie / package name**: `a51Pkg` → `gta4xlwifiPkg`, its own `PLATFORM_GUID`.
- **Panel**: 1200×2000 instead of 1080×2400. The frame is the one S-Boot leaves scanning out at
  `0xCA000000` (`s3cfb.bootloaderfb=0xca000000`), so `USE_CUSTOM_DISPLAY_DRIVER = 0` and SimpleFb just
  needs the size — no DSIM init sequence in UEFI.
- **SMBIOS**: "Samsung" / "Galaxy Tab S6 Lite" / "gta4xlwifi".
- **MemoryMapLib**: rebuilt from this tablet's `/proc/iomem` and `/reserved-memory` (below).
- **Boot image layout** (`gta4xlwifi.toml`): read from this tablet's own boot partition — header v2,
  page 2048, base `0x10000000`, kernel `0x10008000`, ramdisk `0x11000000`, tags `0x10000100`.

The keys are the A51's own pins, which is what this tablet's device tree has too: `KEY_VOLUMEUP` on
`gpa1-5`, `KEY_VOLUMEDOWN` on `gpa1-6`, `KEY_POWER` on `gpa1-7`, all active low
(`gpio_keys/button@{2,3,4}` and `key-volup`/`key-voldown` in the DTBO overlays).

## What the memory map was checked against

`/proc/iomem` (root shell in recovery, 2026-12-08) gives four RAM banks — `0x80000000-0xBAAFFFFF`,
`0xC0000000-0xDFFFFFFF`, `0xE1900000-0xFFFFFFFF`, `0x880000000-0x8FFFFFFFF` — the same four the A51 map
carves up, with the same ends. The carve-outs are this tablet's own DT nodes: `sec_debug_magic`
`0x80000000 + 0x1000`, `seclog_mem` `0xC0000000 + 0x80000`, `abox_rmem` `0xE9400000 + 0x2800000`,
`modem_if` `0xED000000 + 0x8A00000`, `cp_ram_logging` `0xF5A00000 + 0x1E00000`, `gnss_if`
`0xFB000000 + 0x800000`, `chub_rmem` `0xFD000000 + 0x80000`, `debug_snapshot` `0xF9000000`, and the
`sec_*` log windows inside `0x91200000-0x91B88000` from S-Boot's command line. `hx83102e`'s
`secure_mem_info` reserves `0xE1900000 + 0x2000000` (the camera's secure pool).

Two entries are carried from the A51 without a node here and kept reserved on purpose: "EL2 Code"
(`0x87000000`, Samsung's uH) and "EL2 Early Mem" (`0x8FE600000`). Reserving RAM that turns out free costs
memory; giving away RAM the bootloader still owns does not recover.

## The DTB is the builder's own

`Resources/DTBs/gta4xlwifi.dtb` is the vendor's device tree out of the tablet's own boot partition — not
distributed here (`.gitignore`: `/devices/*/uefi/files/Resources/DTBs/`). Extract it with:

```sh
cargo run --release --manifest-path tools/gta4xltool/Cargo.toml -- dtb
```

(`adb` in recovery; it pulls `boot` and `dtbo` to a temporary directory, writes the base DTB where
`gta4xlwifi.toml` looks for it, and writes each DTBO blob next to it so the panel/touch/key overlays can be
read.)

## Building

`uefi/apply.sh` needs what every Scion device's UEFI needs and no more: `uefi/` (the Mu-Silicium checkout
with HakiOS's changes) at the repository root, EDK2's `stuart` toolchain, and the vendor drivers the UEFI
tree expects under `Binaries/` — extracted from your own tablet, never tracked.

```sh
devices/gta4xlwifi/uefi/apply.sh      # → SILICIUM_UEFI.fd
```

**What has not happened yet:** this platform has not been compiled. There is no Mu-Silicium checkout on
this disk and no `Binaries/` from this tablet, so the first build is the first test — and before any of it
is written to BOOT, TWRP backups of Boot, Recovery, EFS and EFS-sec (docs/plan.md).
