# gta4xlwifi — Samsung Galaxy Tab S6 Lite (2020) Wi-Fi

SM-P610, Exynos 9611 (S5E9611), 4 GB, 64 GB UFS 2.1, 1200×2000 Himax HX83102E panel, Mali-G72 MP3.
No modem (`ro.radio.noril=true`): calls, SMS and mobile data do not exist on this board.

```
device.conf                    the 18 areas and their state (tools/hakios-device.py check)
configs/gta4xlwifi_defconfig   the OS profile's switches
configs/gta4xlwifi.config      kernel config deltas for this board
uefi/                          the firmware platform (README.md there)
```

This is a Scion device: the tree it lives in is `Scion-Project/scion-kernel` with this port on top, and
`devices/manifest.conf` points at it, so `tools/hakios-device.py check gta4xlwifi exynos9611` and
`tools/hakios-device.py sync` treat it like any other device repository.

## State

Nothing runs on the tablet yet: every area is `missing` in `device.conf`, and the firmware below has not
been compiled. `docs/plan.md` has the order and `docs/hardware.md` the verified hardware map.
