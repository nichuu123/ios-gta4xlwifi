# iPadOS on this tablet: what the switch is

The kernel is the same. iPadOS 16.5 is Darwin 22.5 on `xnu-8796`, which is the base this port already builds and boots
on the Tab S6 Lite (profile `ios-16.5`). So the switch does not change the kernel tree or its machine configuration.

What changes is everything above the kernel:

- **The system image.** It comes out of an iPadOS IPSW, not an iPhone's. `sysimage/unpack.sh` unpacks one build
  (iPhone X, 20F66) and its `select-system.py` was written for that image, so an iPadOS image needs its own file names,
  its own dyld shared cache and its own pass over `select-system.py`. The file names are now given in the environment
  (`MODEL=`, `BUILD=`, `DEVICE_TREE=`, `ROOTFS_DMG=`, `CRYPTEX_DMG=`, `APP_CRYPTEX_DMG=`, `CACHE=`) instead of being
  fixed in the script, so one unpack run per build is possible; `ANY_IPSW=1` lets it start on a build whose size is not
  the iPhone X's.
- **The identity.** `xnuloader/mkidentity.sh` writes `xnuloader/identity.h` from the device tree in the IPSW. It reads
  `DeviceTree.d22ap.im4p` (the iPhone X's) unless `DEVICE_TREE=` names another, so an iPad's tree (`j171ap` and the
  others) can be read the same way. The tree is the whole identity: model, `compatible`, the `/product` node (screen
  class, artwork scale, product name), haptics and camera.
- **The profile.** `profiles/ipados-16.5.conf` is `ios-16.5`'s base with an iPad's `adt` and userland. Its status is
  `experimental`: it builds, nothing built from it has booted.

## What is proven and what is not

Proven: the kernel for this tablet boots to SpringBoard with the iPhone X identity on an iPhone system image, and the
`ios-16.5` profile builds. The `ipados-16.5` profile builds too, because it is the same base.

Not proven, and unknown: anything about an iPad system image on this tablet. No iPadOS IPSW has been unpacked here and
no iPad identity has been booted.

## Order of work

1. Unpack an iPadOS 16.5 IPSW (`sysimage/unpack.sh` with `MODEL=`, `BUILD=`, `DEVICE_TREE=`, the three disk images and
   `CACHE=`), and make `select-system.py` accept it. Its checks assume the iPhone X image's file list.
2. Read the iPad's identity (`DEVICE_TREE=jXXXap xnuloader/mkidentity.sh your.ipsw`) and boot the kernel with it. The
   panel, the touch screen and the audio codec stay this tablet's: the identity does not describe them, the drivers do.
3. Then the parts that expect a phone: SpringBoard's layout (an iPad's screen is 1200×2000 here, not an iPad's),
   `MobileGestalt`, and the reachability of the system image (an iPadOS image is larger, so `SYSTEM` must hold it).

## The model has to be an arm64 one

An iPad with an A12 or later (the iPad 9th generation, `iPad12,1`, for example) ships an **arm64e** dyld shared cache and
arm64e binaries; this port's kernel is arm64 (`profiles/ios-16.5.conf`, `arch arm64`). Checked on a downloaded iPadOS
16.5 image for `iPad12,1` (build 20F66, `j181ap`): its cache is `dyld_shared_cache_arm64e` with 45 files. So that image
cannot be the first try.

The iPads whose iPadOS image is arm64 are the older ones: the iPad 6th generation (`iPad7,5`, A10) and the ones before it.
iPadOS 16.5 exists for `iPad7,5` (build 20F66, 5 725 200 440 bytes), which is what this switch uses.

## Why an iPad image is worth trying

An iPad's user space expects a bigger screen and a different input model, which this tablet has more of than an iPhone's
user space expects. That is the argument for the switch; it is not proof that it works.

## What was done on 9 December 2026, and what it showed

- `iPad12,1` (iPad 9th generation) iPadOS 16.5 was unpacked first and refused: its dyld shared cache is
  `dyld_shared_cache_arm64e` (45 files), and this kernel is arm64.
- `iPad7,5` (iPad 6th generation) iPadOS 16.5, build 20F66, device tree `j71bap`, was unpacked instead: 43 files of
  `dyld_shared_cache_arm64`, 2.9 GB rootfs. `ANY_IPSW=1 DEVICE_TREE=j71bap ROOTFS_DMG=096-04148-077.dmg
  CRYPTEX_DMG=096-04348-078.dmg APP_CRYPTEX_DMG=096-03536-083.dmg CACHE=20F66__iPad7,5 sysimage-ipad/unpack.sh
  iPad_64bit_TouchID_ASTC_16.5_20F66_Restore.ipsw` ran without other changes but the cache check, which now accepts
  any whole cache and says which architecture it is.
- `mkidentity.py` read that tree: it has no `/product/haptics` node (an iPad has no taptic engine), which is now written
  as an empty table instead of failing. The header is 150 928 bytes.
- `SYSIMAGE=../sysimage-ipad SYSTEM=1 ALONE=1 userland/build.sh` built `userland/system.apfs` (2 453 569 536 bytes).
- That image was written to the tablet's `SYSTEM` (`/dev/block/sda33`, 3 222 274 048 bytes) over adb and read back:
  the same SHA-256 for the first 2 339 MiB on both sides. The ESP was written and the tablet booted.

What the boot log shows:

    Darwin 22.5.0 iPad7,5
    -- the system image on /dev/ufs_SYSTEM as the root --
    [ ok ] mount the system image read only
    [ ok ] the system image is the root, this image on /redwood
    init: process 1, started as /sbin/launchd
    === 38 checks, 0 failed ===
    hx83102: a minute: 15005 looks, 5 reports, 0 errors, IRQ high

So the iPadOS 16.5 root filesystem of an iPad 6th generation is this tablet's root, the kernel calls itself `iPad7,5`,
our init's 38 checks pass on that image (including a program through dyld and the shared cache), process 1 is Darwin's
launchd, and the touch panel keeps reporting.

Not shown: whether SpringBoard drew anything, and whether the iPad system's first-boot work finished. There is no
screenshot path yet, so this stays `unknown` until somebody looks at the screen or the log carries backboardd's side.
