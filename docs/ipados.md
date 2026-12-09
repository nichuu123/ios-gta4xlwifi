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

## Why an iPad image is worth trying

An iPad's user space expects a bigger screen and a different input model, which this tablet has more of than an iPhone's
user space expects. That is the argument for the switch; it is not proof that it works.
