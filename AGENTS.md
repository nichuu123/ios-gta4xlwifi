# ios-gta4xlwifi — XNU/iOS on the Galaxy Tab S6 Lite (2020) Wi-Fi

Port of Apple's open-source XNU (iOS 16.5 line, xnu-8796) to the Samsung
Galaxy Tab S6 Lite Wi-Fi 2020, `gta4xlwifi`, SM-P610, Exynos 9611 / Mali-G72 MP3.

Base project: [Scion](https://github.com/Scion-Project/scion-kernel) (native XNU on
Exynos, installed from TWRP). SoC-level work brought from the Galaxy A51 port
(`AnkitChoudhary-1/Hakios-Galaxy-A515F`, same Exynos 9611) and the UEFI silicon
package from `Sota4Ever/Mu-Silicium` (`S5E9610Pkg`). `REFS.md` lists every repo,
branch and commit this port builds on.

Nothing of Apple's and no vendor firmware is committed here. The iOS userland is
laid out by the builder from an IPSW they obtain themselves.

## Ground rules

- Only claim what a build, log, capture, screenshot or video shows. Anything
  unproven is `unknown`. A fix that is only built or host-tested never marks an
  area `works`.
- Never commit API keys, tokens, device serials, IMEIs, MAC addresses or vendor
  files.
- Always ask before uploading any image or video, and before anything that
  flashes or wipes the tablet.
- The tablet's bootloader is Samsung's: **Odin/Heimdall, no `fastboot boot`**.
  Keep TWRP backups of Boot, Recovery, EFS and EFS-sec before any BOOT write.

## Language and crate-import rule

Write Rust for boot tools, loaders, host/flashing tools, daemons and services.
Use C or C++ only where Rust cannot go: XNU itself, IOKit's C++ interfaces,
patches to existing C/C++ code, and vendor ABIs. No Python in anything that ships
or runs on the device (small dev scripts are fine).

Do not rewrite logic that already exists:

1. Popular crates.io libraries first for standard formats and protocols
   (`uefi`, `android-sparse`, `lzfse_rust`, `lzma-rs`, `flate2`, `zip`, `plist`,
   `simple_asn1`, `object`, `goblin`, `gimli`, `addr2line`, `ureq`, `clap`, ...).
2. Then library crates from the reference projects, as Cargo git dependencies
   (MIT), e.g. `oneios-image = { git = "https://github.com/akshaynexus/OneiOS", rev = "<commit>" }`
   — `oneios-image`, `oneios-imagebuild`, `oneios-tweaks`, `oneios-ios`,
   `oneios-sym`, `oneios-ksym`, `oneios-log`, `oneios-ioslog`, `oneios-a64`,
   `oneios-prelink`, `oneios-kernel`, `oneios-phone`, `oneios-package`,
   `oneios-serve`, `oneios-conf`, `oneios-json`, `oneios-common`, and the
   runtime crates (`xh-core`, `xnuhost-abi`, `xnuloader`, `onebridges`, ...).
3. Existing Rust CLIs are installed and called, never reimplemented:
   `cargo install --git https://github.com/akshaynexus/iOSPlus10 op10tool` and
   `cargo install --git https://github.com/akshaynexus/OneiOS oneios-tool`.
4. New code only when nothing above covers it, added as subcommands in the same
   style.

GPL code (most Linux drivers) is a reference unless a port's licence allows
otherwise. Credit every imported or reused crate and driver.

## The debug entry point

`gta4xltool` (`tools/gta4xltool`) wraps `op10tool` (native/UEFI boot: USB log over
the negroni gadget, `ctl`, image staging) and `oneios-tool` (hosted/adb boot:
`xnuhost.log`, dmesg, session logs, symbolizers) behind one command, so
development and debugging go through one entry point:

```
gta4xltool boot-log            capture and decode the last boot log
gta4xltool panic [--symbolize] fetch (and symbolize) the last panic
gta4xltool log --follow        live console: UDP 5140 over USB, or adb xnuhost.log
gta4xltool ctl ...             USB command server (op10tool ctl)
gta4xltool phone ...           stage/check images over adb
gta4xltool dtb                 this tablet's DTB + Samsung DT table, out of its own partitions
gta4xltool doctor              which wrapped tools are installed and usable
```

The boot-log/panic patches this port carries are in `patches/bootlog/`
(`README-bootlog.md`, `README-panic.md`, `README-usb.md`, plus the two XNU patches
from `akshaynexus/iOSPlus10`).

## iOSOnAnd tracker

This port's per-phone status is on the iOSOnAnd tracker:
**https://hackios.appaiproxy.com/device/tab-s6-lite** — repo
**nichuu123/ios-gta4xlwifi**, phone slug **tab-s6-lite** (Galaxy Tab S6 Lite,
`gta4xlwifi`, Exynos 9611). The device page, its areas, lineage and progress
updates are made from `cli.mjs` writes, so keep them true.

Follow the `iosonand-tracker` skill (`.claude/skills/iosonand-tracker/SKILL.md`;
latest at https://hackios.appaiproxy.com/SKILL.md):

- keep `cli.mjs` outside the repo (`~/.local/share/iosonand/cli.mjs`) and
  read/verify its sha256 before running;
- the user chose **auto** for tracker updates and **auto** for release/progress
  posts (`~/.config/iosonand/agent-prefs.json`): update after a boot or release
  as chosen, and report what changed;
- **always ask** and show the file and caption before uploading any image or
  video (`--photo`, `media-upload`, `update` with files), even when updates are
  set to `auto`;
- never include personal data, vendor files or keys, and only claim what a log,
  capture or pushed doc shows.

### Verified tracker CLI

`~/.local/share/iosonand/cli.mjs`, sha256
`3a9e6fa328df28b0227c047de01ac5c833464cf934ee26a75d7c2c6d9326cbe4` (1586 lines,
read in full 2026-12-08). Re-read it when the hash changes.
