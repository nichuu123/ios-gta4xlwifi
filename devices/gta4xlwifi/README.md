# gta4xlwifi — Samsung Galaxy Tab S6 Lite (2020) Wi-Fi

SM-P610, Exynos 9611 (S5E9611), 4 GB, 64 GB UFS 2.1, 1200×2000 Himax HX83102E panel, Mali-G72 MP3.
No modem (`ro.radio.noril=true`): calls, SMS and mobile data do not exist on this board.

```
device.conf                    the areas and their state (tools/hakios-device.py check)
configs/gta4xlwifi_defconfig   the OS profile's switches
configs/gta4xlwifi.config      kernel config deltas for this board
configs/cmdline-ipad.txt       the working boot command line
uefi/                          the firmware platform (README.md there)
BOOT-CHAIN.md                  every boot run, log line and result in order
```

This is a Scion device: the tree it lives in is `Scion-Project/scion-kernel` with this port on top, and
`devices/manifest.conf` points at it, so `tools/hakios-device.py check gta4xlwifi exynos9611` and
`tools/hakios-device.py sync` treat it like any other device repository. See the repository root
`README.md` for what works, what does not, and how it is built.

## State

The tablet boots Darwin 16.5 (`Darwin 22.5.0`) to the SpringBoard UI at 1200×2000 with the panel lit,
touch input working, and sound proven from a program through `/dev/hakios-audio` (ABOX UAIF2 → two
TAS2562s). The Mali-G72 MP3 is initialised and runs jobs, but nothing renders through it yet.

Still open: iOS's own audio server never starts an output, the display is still S-Boot's framebuffer
(no DEcon/DSIM ownership, sleep/wake or iOS brightness), Wi-Fi firmware panics ~58 s after the
service starts (scan works, no association), Bluetooth, battery gauge, S-Pen, sensors/rotation and the
8th CPU core (waits for `ufs=3`). `device.conf` and `BOOT-CHAIN.md` carry the evidence for each.
