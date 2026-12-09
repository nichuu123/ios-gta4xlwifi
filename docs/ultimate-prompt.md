# Ultimate prompt: XNU/iOS on Galaxy Tab S6 Lite Wi-Fi 2020 (gta4xlwifi)

Use this file as the single source of truth for the port state. It says what works, what is in progress, what is blocked, and how to perfect each area. Every claim below names the proof (log, build, or screenshot). Anything without proof is marked `unknown`.

## 1. Mission

Port Apple's open-source XNU (iOS 16.5 line, xnu-8796, Darwin 22.5) to the Samsung Galaxy Tab S6 Lite Wi-Fi 2020, `gta4xlwifi`, SM-P610, Exynos 9611, Mali-G72 MP3. The target is now **iPadOS 16.5** (same XNU base, arm64 iPad 6th generation identity and system image), not iOS.

Hard rules:
- Only claim what a build, log, capture or screenshot shows. Unproven = `unknown`.
- Never commit Apple files, vendor firmware, serials, IMEIs, MACs or EFS contents.
- Ask before flashing or wiping the tablet. One final flash only was allowed for the GPU/Wi-Fi work; no more flashes without asking.
- The bootloader is Samsung's (Odin/Heimdall). There is no `fastboot boot`. Keep TWRP backups of Boot, Recovery, EFS, EFS-sec before any BOOT write.
- Write Rust for tools, loaders, daemons and services. Use C/C++ only where Rust cannot go (XNU, IOKit, vendor ABIs). No Python that ships.
- Tracker updates are auto; always ask and show the file and caption before uploading any image or video.
- Never push to git. Commit locally only.

## 2. Hardware (read off the device)

- SoC: Exynos 9611 (S5E9611), 4x A53 + 4x A73, Mali-G72 MP3 at `0x11500000`.
- Display: 1200x2000 panel, Himax HX83102E touch on SPI6 (`0x13900000`).
- Storage: UFS 2.1 at `0x13520000`. GPT in 4 KiB blocks.
- Wi-Fi/BT: Samsung SLSI SCSC, platform `leman_s620` (S620 radio).
- Audio: Exynos ABox at `0x14A50000`, Realtek RT5665 codec on I2C `0x1b`, TAS2562 amplifiers.
- Power: S2MPU09 PMIC, SM5713 fuel gauge at I2C `0x49`.
- Keys: all three on GPA1 pins 5/6/7.

## 3. What works (proven on the tablet)

- Boot chain end to end: S-Boot -> BOOT (shim) -> UEFI -> xnuloader -> XNU. ESP flashed and booted.
- Kernel builds for gta4xlwifi, links, boots to SpringBoard on the iPhone X image and on the iPadOS image.
- iPadOS 16.5 (iPad 6th gen, `iPad7,5`, build 20F66) is the root on SYSTEM. Log: `Darwin 22.5.0 iPad7,5`, system image is root, `init: process 1, started as /sbin/launchd`, `=== 38 checks, 0 failed ===`.
- Seven CPUs run: `hw.ncpu 7, hw.activecpu 5`. Secondary cores start through a loader trampoline.
- Touch works: Himax HX83102E on SPI6. Log: `hx83102: finger 0 down at 831,1141` and `backboardd [TouchEvents] contact 1 presence: touching/none`. Multi-finger seen. Driver posts a sample only when a finger moves.
- Display at panel size: 1200x2000 at 3x (400x666 points), no scaling. `LCD 1200x2000`.
- Keys driver starts: reads GPA1 pins 5/6/7 every 10 ms, all released. (No press proven yet.)
- ACPM answers: firmware table read over mailbox `0x11900000`. DVFS domains 0..9 (CPUCL0/1, G3D, MIF, AUD) with this tablet's own rates (A53 to 2054 MHz, A73 to 2704 MHz, G72 to 1053 MHz).
- RT5665 codec found: vendor ID 1 `0x10ec`, device ID `0x6451` at I2C `0x1b`. Only `0x1b` answers among `0x1a/0x1c/0x39`. 16-bit address and value.
- GPU steps 1-3 proven: `G3D_STATUS 3000f` (domain on), `PLL_G3D con0 a0a00412`, SMC `0x82000410` for `0x11410204` answers 0 (protection settings restored).
- Wi-Fi firmware loads and starts: `mx140.bin` (S620, build `leman_s620`, `S620_E9610_R3-1_Y23W27A`), three CRCs ok, core leaves reset (`WLBT_CTRL_NS 2804a0 -> 2c04a0`, `CTRL_S 1`), `CFG_REQ` answered (TZPC SMC 0, `CHIP_VERSION_ID a4800000 -> a4942824`, 232 bytes of keep-alive patch).

## 4. In progress

- Boot to Home Screen: iPadOS boots, launchd is process 1, 38 checks pass, touch polls. Whether SpringBoard drew anything is `unknown` (no screenshot path; nobody looked at the screen).
- GPU: reading the GPU's own registers at `0x11500000` stops the boot. `a51gpu=4` does not boot; `a51gpu=3` does. ACPM-clock-first test (`a51gpu=4 a51gpu_clock=1`) built but never flashed.
- Wi-Fi: firmware starts then goes silent. No `MM_START_IND`, to-AP ring `0/0`, panic record zero. `en0` attach failed (`EN0 HAS A LINK ALREADY`); reason hidden because `net:` lines use `printf`.
- Audio: codec found, nothing plays. ABox, clocks and route not driven.
- Keys: started, no press seen.
- Stability: CPU freq control missing (DVFS tables read, nothing sets a level). No sleep/wake, no backlight control.
- Battery: no fuel gauge (SM5713 at `0x49` not driven). Battery shows red/empty.

## 5. Blocked

- Writing the ESP needs Lineage recovery. The user must power off and hold Power + Volume Up. The loader's fastboot has only `oem log`, `get_staged`, `reboot`; `fastboot reboot recovery` from the loader never reaches recovery.
- `fastboot stage` of the 19 MB payload wedges loader USB.
- No more flashes without asking (user said "one final flash only").

## 6. Not started / missing

- Display driver: no DECON-F, DSIM, panel or backlight driver. Display is still S-Boot's framebuffer at `0xCA000000`.
- Audio playback: ABox driver not ported; codec clocks/route/amp not driven.
- Wi-Fi service: no `MM_START_IND`, no `en0` attach, no association.
- Bluetooth: not started.
- Camera: not started.
- Modem/cellular: not started.
- Sensors: not started.
- Vibration/haptics: empty table in identity (iPad has none).
- Brightness, sleep/wake: not started.
- GPU compositing: GPU registers unreadable; no Mesa/Panfrost path on this tablet yet.
- `/private/var` kept across reboots: not set up (data volume not created).

## 7. Ordered next moves

1. Ask the user what the tablet screen shows now (iPadOS lock screen, black, or other). If black, route backboardd/os_log output to the log.
2. Fix `net:` diagnostics to use `loader_log_line`, then explain the `en0` refusal.
3. Compare the CFG_REQ answer with Samsung's `platform_cfg_req_isr` (`platform_mif_9610.c`) for the missing step after the patch write.
4. GPU only if more flashes are allowed: `a51gpu=4 a51gpu_clock=1`.
5. Audio: drive ABox at `0x14A50000` and codec clocks/route.
6. Display: port DECON-F (A51's `VIDCON`/`WINCON` map) so iOS owns the panel.
7. Battery: SM5713 gauge on HSI2C with ACPM Speedy channel.
8. Brightness/sleep-wake: panel and backlight control.

## 8. Build, flash and run commands

Kernel:
```
export THEOS=$HOME/theos && tools/make-kernel.sh -j6
```
Exit 2 at kext symbol-set step is normal; success line is `make-kernel: built`.

Small image (must use ALONE=1):
```
cd userland && SYSIMAGE=../sysimage-ipad SYSTEM=1 ALONE=1 ./build.sh
```
Without ALONE=1 the kernel panics (`Process 1 exec of /sbin/launchd failed, errno 2`).

ESP:
```
python3 xnuloader/mkpayload.py -o build/payload.bin kernel=hakios-kernel ramdisk=userland/root.apfs --cmdline "..."
python3 tools/mkesp.py build/esp build/payload.bin
mkfs.vfat -F 32 -n HAKIOS -C build/esp.img 65536
mcopy -s -i build/esp.img build/esp/EFI ::/
```

Flash ESP (from recovery):
```
adb push build/esp.img /tmp/hakios-esp.img
adb shell 'dd if=/tmp/hakios-esp.img of=/dev/block/by-name/userdata bs=1M; sync'
dd if=/dev/block/by-name/userdata bs=1M count=64 | sha256sum
```

Write system image (from recovery, /tmp is only 1.8 GB, so stream):
```
adb exec-in "dd of=/dev/block/by-name/SYSTEM bs=1M conv=fsync" < userland/system.apfs
```
SYSTEM = `/dev/block/sda33`, 3,222,274,048 B.

Unpack iPadOS image:
```
ANY_IPSW=1 DEVICE_TREE=j71bap ROOTFS_DMG=096-04148-077.dmg CRYPTEX_DMG=096-04348-078.dmg APP_CRYPTEX_DMG=096-03536-083.dmg CACHE=20F66__iPad7,5 ./unpack.sh iPad_64bit_TouchID_ASTC_16.5_20F66_Restore.ipsw
```

Log fetch:
```
fastboot oem log
fastboot get_staged /tmp/logNN.txt
```

Command line used for the iPadOS boot:
```
bootcpu=1 cpus=8 ufs=2 wifi=1 early_log=1 usb_log=1 rd=md0 system_apfs=ufs_SYSTEM loader_return_after=86400 max_cpumon_percentage=100 max_cpumon_interval=86400 exynos_keys=1 hx83102=1 rt5665=1 a51gpu=3 a51wifi=8 fbwidth=1200 fbheight=2000 m3_diag=1
```

## 9. How to perfect each area

- GPU: ask ACPM for the G3D clock before reading registers (`a51gpu=4 a51gpu_clock=1`). If registers still unreadable, compare with the A51's `cal-if` and the tablet's `pd-g3d` node. Only after registers read, move to reset (step 5) and cores (step 6). Keep at `a51gpu=3` until a flash is allowed.
- Wi-Fi: route `net:` diagnostics through `loader_log_line`. Compare CFG_REQ handling with Samsung's `platform_cfg_req_isr`. Look for the missing step after the patch write. Check why `en0` refuses (`EN0 HAS A LINK ALREADY`). Need `MM_START_IND` and a working to-AP ring.
- Audio: drive ABox at `0x14A50000`, set codec clocks and route through ACPM (Speedy channel 2), drive TAS2562 amps. Test with a known tone.
- Display: port DECON-F using A51's `VIDCON`/`WINCON` map, not the 9810's. Add DSIM and panel init. Add backlight and sleep/wake.
- Battery: SM5713 gauge on HSI2C (Speedy). Read voltage/current/percentage into iOS's battery cache.
- Keys: prove a press reaches iOS (log + backboardd). Add wake/sleep on power press.
- Stability: set CPU levels through ACPM DVFS. Add a data volume so `/private/var` survives reboot.
- Bluetooth: after Wi-Fi service works, port the SCSC BT path.
- Camera: after display works.
- Modem: last (no SIM support yet).

## 10. Tracker (iOSOnAnd)

- Device slug: `tab-s6-lite`, repo `nichuu123/ios-gta4xlwifi`.
- CLI: `~/.local/share/iosonand/cli.mjs`, sha256 `3a9e6fa328df28b0227c047de01ac5c833464cf934ee26a75d7c2c6d9326cbe4`.
- URL: `https://hackios.appaiproxy.com`.
- States: `works`, `broken`, `in-progress`, `unknown`.
- Updates auto, posts auto. Always ask before uploading images/video.
- Never include personal data, vendor files or keys. Only claim what a log shows.

Current states: touch `works`; boot, gpu, wifi, audio, keyboard, stability `in-progress`.

## 11. Never commit

- Apple files (IPSW contents, system images, dyld caches).
- Vendor firmware (`fw-wifi-a51/`, `fw-*/`).
- Serials, IMEIs, MACs, EFS contents.
- `.gitignore` is a whitelist: `sysimage-ipad/`, `fw-wifi-a51/`, `dl/`, `userland/system.apfs` are untracked; `git add` on them fails the whole command.

## 12. Open questions (unknown)

- Does SpringBoard draw on the iPadOS image? (no screen check yet)
- Why does `a51gpu=4` hang (ACPM clock? gate? protection?)?
- Why does the S620 firmware never send `MM_START_IND`?
- Why does `hakios_net_attach` return false (`EN0 HAS A LINK ALREADY`)?
- Do the keys actually register a press?
- Does the panel look correct to the eye (no black shards)?

## 14. Latest (9 December 2026, second half)

### What happened
- Brightness proven twice over. DCS `0x51` over DSIM0 dims the screen; level 255 (`0x0BD6`) of Samsung's table (2->30, 128->1400, 255->3030 nits) gives "normal and bright". Driver `drivers/display/dpu/hakios.exynos9611_decon.c` uses `30 + (level-2)*3000/253`.
- The UI was never started because the image was built `ALONE=1` without `RC=`, so `/etc/rc` was `rc.alone` = `sleep 3600`. Rebuilt `ALONE=1 RC=rc.launchd`. Boot log now shows launchd, SpringBoard[7], backboardd[16], `start window server`, `Main will unblank`, `Set Blanked: NO`, Apple logo overlay presented.
- The glass still showed the frozen loader console. Root cause: `userland/src/inject.c` hard-coded offsets for the iPhone10,3 cache; on the iPad7,5 cache they mismatched (`window server hooks INCOMPLETE`). `my_renderer()` was never installed, so the window server tried Metal and drew nothing.
- Recomputed every offset for the iPad7,5 20F66 cache by image-base delta: QuartzCore -0x78000, Metal -0x8000, CoreBrightness -0x8c000. Patched all defines and expected values in `inject.c`. Rebuilt `libhakios.dylib`, `root.apfs` (sha 1ac806e7...), payload and ESP `build/esp-ui2.img` (sha 646078b4...).
- The ESP is ready to write from recovery. The user is on recovery now.

### What is left (in order)
1. Write `build/esp-ui2.img` from recovery and boot. Check the log for `window server hooks installed` and `the server has an accelerated renderer` or `no accelerated renderer; the software one will draw`. Ask the user what the screen shows. If the home screen shows, mark `display` working.
2. If still nothing: check whether `keep_metal_from_core_animation` emptied the device array (`metal: ... taken out`), and whether `renderer()` fell back to EAGL. The hooks may still mismatch; verify with the new addresses.
3. Brightness: hook iOS brightness (backlight=2 image, already built as esp-bl.img) so the slider works.
4. Sleep/wake: panel power, DSIM suspend/resume.
5. Audio: ABox at 0x14A50000, RT5665 clocks/route, TAS2562 amps, test tone.
6. Touch: already works (hx83102). Prove wake from tap.
7. GPU: needs `fw/exynos9610_acpm_fvp.fw` and `..._tmu.fw` (0x1400 B each) from the user. Then `a51gpu=4 a51gpu_clock=1`.
8. Wi-Fi service: MM_START_IND, en0 attach.
9. Keys: prove a press.
10. Battery: SM5713 gauge.

### How to perfect each area
- Display: the hook fix is the gate. Once `window server hooks installed` appears and the software renderer draws, the home screen should show. Then add backlight=2 for the slider, then sleep/wake.
- GPU: clock firmware first, then reset, then cores. Keep at a51gpu=3 until a flash is allowed.
- Audio: ABox driver, codec clocks via ACPM Speedy channel 2, amp enable, test tone.
- Brightness: backlight=2 image (esp-bl.img) already built; write it after display works.
- Wi-Fi: net: diagnostics via loader_log_line; compare CFG_REQ with Samsung's platform_cfg_req_isr.

### Write recipe (user is on recovery)
```
adb push build/esp-ui2.img /tmp/esp.img
adb shell 'dd if=/tmp/esp.img of=/dev/block/by-name/userdata bs=1M conv=fsync; sync; dd if=/dev/block/by-name/userdata bs=1M count=64 | sha256sum'
# expected hash: 646078b4b23583ee13e2e94257eed83b022a3c24d546364fb7cc7caf94ad9bfe
adb reboot
```
Then wait ~4 min, fetch log:
```
fastboot oem log; fastboot get_staged /tmp/log42.txt
```
Grep: `window server hooks`, `renderer`, `frames`, `metal:`.

### Build commands used
```
export THEOS=$HOME/theos
ALONE=1 RC=rc.launchd ./build.sh   # in userland/
python3 xnuloader/mkpayload.py -o build/X-ui.bin kernel=hakios-kernel ramdisk=userland/root.apfs --cmdline "...decon=1 backlight=1..."
python3 tools/mkesp.py build/esp-ui2 build/X-ui.bin
mkfs.vfat -F 32 -n HAKIOS -C build/esp-ui2.img 65536
mcopy -s -i build/esp-ui2.img build/esp-ui2/EFI ::/
```

## 13. References

- `docs/ipados.md`: the iPadOS switch, arm64 vs arm64e, 9 Dec boot evidence.
- `devices/gta4xlwifi/BOOT-CHAIN.md`: full evidence per run.
- `REFS.md`: every repo, branch and commit.
- `AGENTS.md`: project rules and tooling.
- `docs/hardware.md`: hardware map read off the device.