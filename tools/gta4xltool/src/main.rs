//! gta4xltool — one debug entry point for the Galaxy Tab S6 Lite (2020) Wi-Fi
//! (`gta4xlwifi`, SM-P610, Exynos 9611) XNU/iOS port.
//!
//! It wraps the two CLIs the reference projects already ship, so development goes
//! through one command instead of two, and never reimplements what they do:
//!
//!   * `op10tool` (akshaynexus/iOSPlus10, MIT) — native/UEFI boots: the last boot
//!     logs (`bootlog`, kernel patch 0367; writes `bootlog-<boot>.txt` per boot),
//!     the command server (`ctl`, UDP 5141), and image packing (`img2simg`,
//!     `simg2img`, `hfs-size`, `ipsw-get`, `uefi-unpack`, `uefi-portpatch`, `im4p`).
//!   * `oneios-tool` (akshaynexus/OneiOS, MIT) — hosted/adb boots: `phone log`
//!     (print, follow, save the session log), `phone stage/sums/sparse-write`,
//!     `log summary|timeline|panic` (the session's own analysis) and
//!     `sym kernel` (kernel panic symbolizer).
//!
//! Its own commands are the ones neither tool has: `dtb` (the tablet's device trees, out of its own boot
//! and dtbo partitions) and `doctor`.
//!
//! Licence: MIT. `clap` is MIT/Apache-2.0.

use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

use clap::{Parser, Subcommand, ValueEnum};

const OP10TOOL: &str = "op10tool";
const ONEIOSTOOL: &str = "oneios-tool";
const ADB: &str = "adb";
/// The script that listens for the negroni USB gadget's console on UDP 5140.
const USBLOG: &str = "patches/bootlog/usblog.sh";

#[derive(Copy, Clone, PartialEq, Eq, ValueEnum)]
enum Transport {
    /// Pick from what adb sees.
    Auto,
    /// Native/UEFI boot: the gadget's UDP 5140 console (usblog.sh) and the
    /// kernel's boot-log slots (op10tool bootlog, patch 0367).
    Native,
    /// Hosted boot under Android: `oneios-tool phone log` and the session logs.
    Hosted,
}

#[derive(Parser)]
#[command(
    name = "gta4xltool",
    version,
    about = "Debug entry point for the gta4xlwifi XNU port (wraps op10tool and oneios-tool)",
    long_about = None
)]
struct Cli {
    #[command(subcommand)]
    cmd: Cmd,
}

#[derive(Subcommand)]
enum Cmd {
    /// Capture and decode the last boot log(s), to a directory and to stdout.
    BootLog {
        #[arg(long, value_enum, default_value_t = Transport::Auto)]
        transport: Transport,
        /// Directory for the capture (default: ./bootlog-<unix time>).
        #[arg(long)]
        out: Option<PathBuf>,
    },
    /// Fetch the last panic; optionally symbolize it with oneios-tool.
    Panic {
        #[arg(long)]
        symbolize: bool,
        /// Where to keep the raw panic (default: ./panic-<unix time>.txt).
        #[arg(long)]
        out: Option<PathBuf>,
        /// kernel.kc (the kernel collection that ran), for --symbolize.
        #[arg(long)]
        kc: Option<PathBuf>,
        /// xnu.macho (the unprelinked kernel with symbols), for --symbolize.
        #[arg(long)]
        kernel: Option<PathBuf>,
    },
    /// The live kernel console.
    Log {
        #[arg(long)]
        follow: bool,
        #[arg(long, value_enum, default_value_t = Transport::Auto)]
        transport: Transport,
    },
    /// The USB command server (op10tool ctl, UDP 5141). Arguments pass through:
    /// ping, reboot, bootloader, recovery, poweroff, panic, settime, time.
    Ctl {
        #[arg(trailing_var_arg = true, allow_hyphen_values = true)]
        args: Vec<String>,
    },
    /// Stage or check images over adb (oneios-tool phone). Arguments pass through:
    /// status, stage, sums, sparse-write, pull-data.
    Phone {
        #[arg(trailing_var_arg = true, allow_hyphen_values = true)]
        args: Vec<String>,
    },
    /// Show which wrapped tools are installed and usable.
    Doctor,
    /// Extract this tablet's own device trees: the base DTB out of its boot partition and every blob out of
    /// its dtbo partition (panel, touch, keys). Read-only; needs adb and root (recovery is enough).
    Dtb {
        /// Where to write them (default: where gta4xlwifi.toml looks for the boot image's DTB).
        #[arg(
            long,
            default_value = "devices/gta4xlwifi/uefi/files/Resources/DTBs"
        )]
        out: PathBuf,
    },
}

fn main() -> std::process::ExitCode {
    let cli = Cli::parse();
    let code = match cli.cmd {
        Cmd::BootLog { transport, out } => boot_log(transport, out),
        Cmd::Panic {
            symbolize,
            out,
            kc,
            kernel,
        } => panic_cmd(symbolize, out, kc, kernel),
        Cmd::Log { follow, transport } => log(follow, transport),
        Cmd::Ctl { args } => ctl(args),
        Cmd::Phone { args } => phone(args),
        Cmd::Doctor => doctor(),
        Cmd::Dtb { out } => dtb(&out),
    };
    std::process::ExitCode::from(code.clamp(0, 255) as u8)
}

/* ------------------------------------------------------------------ */
/* Tool resolution                                                     */
/* ------------------------------------------------------------------ */

/// Find an executable: PATH first, then the cargo and user bin directories.
fn which(name: &str) -> Option<PathBuf> {
    let mut dirs: Vec<PathBuf> = env::var_os("PATH")
        .map(|p| env::split_paths(&p).collect())
        .unwrap_or_default();
    if let Some(home) = env::var_os("HOME") {
        let home = PathBuf::from(home);
        dirs.push(home.join(".cargo/bin"));
        dirs.push(home.join(".local/bin"));
    }
    for dir in dirs {
        let candidate = dir.join(name);
        if candidate.is_file() {
            return Some(candidate);
        }
    }
    None
}

fn run(mut cmd: Command) -> i32 {
    match cmd.status() {
        Ok(s) => s.code().unwrap_or(1),
        Err(e) => {
            eprintln!("gta4xltool: cannot run {:?}: {e}", cmd.get_program());
            1
        }
    }
}

fn run_tool(tool: &Path, args: &[String]) -> i32 {
    let mut cmd = Command::new(tool);
    cmd.args(args);
    run(cmd)
}

fn adb_output(args: &[&str]) -> Option<String> {
    let adb = which(ADB)?;
    let out = Command::new(adb).args(args).output().ok()?;
    if !out.status.success() {
        return None;
    }
    Some(String::from_utf8_lossy(&out.stdout).into_owned())
}

fn adb_device_present() -> bool {
    adb_output(&["get-state"])
        .map(|s| {
            let s = s.trim();
            s == "device" || s == "recovery"
        })
        .unwrap_or(false)
}

/* ------------------------------------------------------------------ */
/* Transport choice                                                    */
/* ------------------------------------------------------------------ */

/// A transport that has actually been decided (never `Auto`).
#[derive(Copy, Clone, PartialEq, Eq)]
enum BootPath {
    Native,
    Hosted,
}

fn resolve_path(want: Transport) -> BootPath {
    match want {
        Transport::Native => BootPath::Native,
        Transport::Hosted => BootPath::Hosted,
        // A hosted boot is the one that answers adb from Android or recovery.
        Transport::Auto => {
            if adb_device_present() {
                BootPath::Hosted
            } else {
                BootPath::Native
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* Artifacts                                                           */
/* ------------------------------------------------------------------ */

fn stamp() -> u64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0)
}

fn out_path(out: Option<PathBuf>, kind: &str) -> PathBuf {
    out.unwrap_or_else(|| PathBuf::from(format!("{kind}-{}", stamp())))
}

fn write_file(path: &Path, body: &str) -> bool {
    if let Some(parent) = path.parent() {
        if !parent.as_os_str().is_empty() {
            let _ = fs::create_dir_all(parent);
        }
    }
    match fs::write(path, body) {
        Ok(()) => {
            println!("gta4xltool: wrote {} ({} bytes)", path.display(), body.len());
            true
        }
        Err(e) => {
            eprintln!("gta4xltool: cannot write {}: {e}", path.display());
            false
        }
    }
}

fn missing_oneios() -> i32 {
    eprintln!(
        "gta4xltool: oneios-tool not installed. Install it with:\n  \
         cargo install --git https://github.com/akshaynexus/OneiOS oneios-tool"
    );
    1
}

fn missing_op10tool() -> i32 {
    eprintln!(
        "gta4xltool: op10tool not installed. Install it with:\n  \
         git clone --depth 1 https://github.com/akshaynexus/iOSPlus10 /tmp/iOSPlus10\n  \
         cargo install --path /tmp/iOSPlus10/tools/op10tool\n\
         (path install, because the repo's UniXNU submodule is not needed by the tool\n\
         and its pinned revision does not fetch; `cargo install --git` fails on it.)\n\
         The gadget's console is UDP 5140; {USBLOG} listens for it."
    );
    1
}

/* ------------------------------------------------------------------ */
/* Commands                                                            */
/* ------------------------------------------------------------------ */

fn boot_log(transport: Transport, out: Option<PathBuf>) -> i32 {
    let path = out_path(out, "bootlog");
    match resolve_path(transport) {
        BootPath::Hosted => {
            let tool = match which(ONEIOSTOOL) {
                Some(t) => t,
                None => return missing_oneios(),
            };
            // `phone log --save` writes every line read, and prints the tail.
            let mut save = vec![
                "phone".to_string(),
                "log".to_string(),
                "--tail".to_string(),
                "200".to_string(),
                "--save".to_string(),
                path.display().to_string(),
            ];
            println!("gta4xltool: oneios-tool phone log --save {}", path.display());
            let rc = run_tool(&tool, &save);
            if rc != 0 {
                return rc;
            }
            // The session log analyses the tool already has: boot health, then panics.
            println!("\n=== oneios-tool log summary ===");
            run_tool(
                &tool,
                &[
                    "log".to_string(),
                    "summary".to_string(),
                    path.display().to_string(),
                ],
            );
            println!("\n=== oneios-tool log panic ===");
            run_tool(
                &tool,
                &[
                    "log".to_string(),
                    "panic".to_string(),
                    path.display().to_string(),
                ],
            );
            save.clear();
            0
        }
        BootPath::Native => {
            let tool = match which(OP10TOOL) {
                Some(t) => t,
                None => return missing_op10tool(),
            };
            // op10tool writes bootlog-<boot>.txt per boot into a directory.
            if let Err(e) = fs::create_dir_all(&path) {
                eprintln!("gta4xltool: cannot create {}: {e}", path.display());
                return 1;
            }
            println!("gta4xltool: op10tool bootlog --out {}", path.display());
            run_tool(
                &tool,
                &[
                    "bootlog".to_string(),
                    "--out".to_string(),
                    path.display().to_string(),
                ],
            )
        }
    }
}

fn panic_cmd(
    symbolize: bool,
    out: Option<PathBuf>,
    kc: Option<PathBuf>,
    kernel: Option<PathBuf>,
) -> i32 {
    let path = out_path(out, "panic");
    // pstore survives a panic; /proc/last_kmsg covers the older path.
    let mut body = String::new();
    if let Some(s) = adb_output(&[
        "shell",
        "sh",
        "-c",
        "cat /sys/fs/pstore/console-ramoops* 2>/dev/null || true",
    ]) {
        body.push_str("# pstore console-ramoops\n");
        body.push_str(&s);
        body.push('\n');
    }
    if let Some(s) = adb_output(&["shell", "sh", "-c", "cat /proc/last_kmsg 2>/dev/null || true"]) {
        if !s.trim().is_empty() {
            body.push_str("# /proc/last_kmsg\n");
            body.push_str(&s);
        }
    }
    if body.trim().is_empty() {
        eprintln!(
            "gta4xltool: no pstore/last_kmsg over adb. In TWRP run:\n  \
             cp /sys/fs/pstore/* /sdcard/ ; cat /proc/last_kmsg > /sdcard/last_kmsg.txt"
        );
        return 1;
    }
    if !write_file(&path, &body) {
        return 1;
    }
    if !symbolize {
        return 0;
    }
    let tool = match which(ONEIOSTOOL) {
        Some(t) => t,
        None => return missing_oneios(),
    };
    let kc = match kc {
        Some(k) => k,
        None => {
            eprintln!(
                "gta4xltool: --symbolize needs --kc <kernel.kc> (and --kernel <xnu.macho> for file:line)"
            );
            return 1;
        }
    };
    // oneios-tool sym kernel [LOG] --kc kernel.kc [--kernel xnu.macho]
    let mut args = vec![
        "sym".to_string(),
        "kernel".to_string(),
        path.display().to_string(),
        "--kc".to_string(),
        kc.display().to_string(),
    ];
    if let Some(k) = kernel {
        args.push("--kernel".to_string());
        args.push(k.display().to_string());
    }
    println!("gta4xltool: oneios-tool sym kernel");
    run_tool(&tool, &args)
}

fn log(follow: bool, transport: Transport) -> i32 {
    match resolve_path(transport) {
        BootPath::Hosted => {
            let tool = match which(ONEIOSTOOL) {
                Some(t) => t,
                None => return missing_oneios(),
            };
            // `phone log` is the session log: named files, filters, follow, save.
            let mut args = vec!["phone".to_string(), "log".to_string()];
            if follow {
                args.push("--follow".to_string());
            } else {
                args.push("--tail".to_string());
                args.push("200".to_string());
            }
            run_tool(&tool, &args)
        }
        BootPath::Native => {
            // The negroni gadget streams the kernel console to UDP 5140.
            let script = PathBuf::from(USBLOG);
            if script.is_file() {
                let mut cmd = Command::new("sh");
                cmd.arg(&script);
                if follow {
                    cmd.arg("--follow");
                }
                cmd.stdin(Stdio::inherit());
                return run(cmd);
            }
            match which(OP10TOOL) {
                Some(t) => {
                    let mut args = vec!["bootlog".to_string()];
                    if follow {
                        // bootlog has no --follow; the live console is the 5140 stream.
                        eprintln!(
                            "gta4xltool: the live native console is UDP 5140 ({USBLOG}); \
                             showing the last boot logs instead"
                        );
                        args.clear();
                        args.push("bootlog".to_string());
                    }
                    run_tool(&t, &args)
                }
                None => missing_op10tool(),
            }
        }
    }
}

fn ctl(args: Vec<String>) -> i32 {
    match which(OP10TOOL) {
        Some(t) => {
            let mut full = vec!["ctl".to_string()];
            full.extend(args);
            run_tool(&t, &full)
        }
        None => missing_op10tool(),
    }
}

fn phone(args: Vec<String>) -> i32 {
    match which(ONEIOSTOOL) {
        Some(t) => {
            let mut full = vec!["phone".to_string()];
            full.extend(args);
            run_tool(&t, &full)
        }
        None => missing_oneios(),
    }
}

fn doctor() -> i32 {
    println!("gta4xltool {}", env!("CARGO_PKG_VERSION"));
    let rows = [
        (ADB, "device transport (staging, hosted logs, pstore)"),
        (OP10TOOL, "native/UEFI: boot logs, USB ctl, image packing"),
        (ONEIOSTOOL, "hosted: session log, panic symbolizer, adb staging"),
    ];
    let mut missing = 0;
    for (name, what) in rows {
        match which(name) {
            Some(p) => println!("  ok      {name:<12} {}  — {what}", p.display()),
            None => {
                println!("  missing {name:<12} -  {what}");
                missing += 1;
            }
        }
    }
    let state = adb_output(&["get-state"]).map(|s| s.trim().to_string());
    println!("  adb     {}", state.unwrap_or_else(|| "no device".into()));
    if let Some(s) = adb_output(&["shell", "getprop", "ro.product.device"]) {
        let dev = s.trim().to_string();
        println!("  device  {dev}");
        if dev != "gta4xlwifi" {
            println!("  warning: this tool is for gta4xlwifi; the attached device reports {dev}");
        }
    }
    if which(OP10TOOL).is_none() {
        eprintln!("\n(the op10tool install note: use the path install — the repo's UniXNU submodule does not fetch.)");
    }
    if missing == 3 { 1 } else { 0 }
}

/* ------------------------------------------------------------------ */
/* dtb: the tablet's own device trees                                  */
/* ------------------------------------------------------------------ */

/// S-Boot's Android boot image, which carries the base device tree, and the DTBO table (panel, touch, keys).
const BOOT_PART: &str = "/dev/block/by-name/boot";
const DTBO_PART: &str = "/dev/block/by-name/dtbo";
const FDT_MAGIC: [u8; 4] = [0xd0, 0x0d, 0xfe, 0xed];
const BOOT_MAGIC: &[u8; 8] = b"ANDROID!";

/// Every flattened device tree in `buf`, as (offset, size): the magic, then the tree's own totalsize.
fn fdt_blobs(buf: &[u8]) -> Vec<(usize, usize)> {
    let mut found = Vec::new();
    let mut i = 0;
    while i + 8 <= buf.len() {
        if buf[i..i + 4] == FDT_MAGIC {
            let total = u32::from_be_bytes([buf[i + 4], buf[i + 5], buf[i + 6], buf[i + 7]]) as usize;
            if total >= 0x100 && i + total <= buf.len() {
                found.push((i, total));
                i += total;
                continue;
            }
        }
        i += 4;
    }
    found
}

fn le32(buf: &[u8], off: usize) -> Option<u32> {
    buf.get(off..off + 4)
        .map(|b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]))
}

fn pull(part: &str, dst: &Path) -> bool {
    let mut cmd = Command::new(ADB);
    cmd.arg("pull").arg(part).arg(dst);
    run(cmd) == 0 && dst.is_file()
}

/// The boot image's DTB section: (offset, length, is a Samsung DT table). Android v2 puts it after the header
/// page, the kernel, the ramdisk, the second stage and the recovery dtbo; Samsung leaves dtb_size at 0 in the
/// header, so its length comes from the table's own header when it is one.
fn boot_image_dtb_section(boot: &[u8]) -> Option<(usize, usize, bool)> {
    const SAMSUNG_TABLE: [u8; 4] = [0xd7, 0xb7, 0xab, 0x1e];
    let page = le32(boot, 36)? as usize;
    if page == 0 {
        return None;
    }
    let mut off = page;
    for field in [8usize, 16, 24] {
        let size = le32(boot, field)? as usize;
        off += size.div_ceil(page) * page;
    }
    let declared = if boot.len() >= 1636 { le32(boot, 1632)? as usize } else { 0 };
    // Walk forward a page at a time: the recovery dtbo (v2, may be present) and padding sit in between.
    let mut cursor = off;
    let limit = (off + 8 * 1024 * 1024).min(boot.len());
    while cursor + 8 <= limit {
        if boot[cursor..cursor + 4] == SAMSUNG_TABLE {
            let total = u32::from_be_bytes([
                boot[cursor + 4],
                boot[cursor + 5],
                boot[cursor + 6],
                boot[cursor + 7],
            ]) as usize;
            if total >= 0x20 && cursor + total <= boot.len() {
                return Some((cursor, total, true));
            }
        }
        if boot[cursor..cursor + 4] == FDT_MAGIC {
            let total = u32::from_be_bytes([
                boot[cursor + 4],
                boot[cursor + 5],
                boot[cursor + 6],
                boot[cursor + 7],
            ]) as usize;
            if total >= 0x100 && cursor + total <= boot.len() {
                return Some((cursor, total, false));
            }
        }
        if declared > 0 && cursor == off {
            return Some((cursor, declared, false));
        }
        cursor += page;
    }
    None
}

fn dtb(out: &Path) -> i32 {
    let tmp = env::temp_dir().join(format!("gta4xltool-dtb-{}", std::process::id()));
    if let Err(e) = fs::create_dir_all(&tmp) {
        eprintln!("gta4xltool: cannot make {}: {e}", tmp.display());
        return 1;
    }
    let boot_path = tmp.join("boot.img");
    let dtbo_path = tmp.join("dtbo.img");
    println!("gta4xltool dtb — reading the tablet's own partitions (read-only)");
    if !pull(BOOT_PART, &boot_path) {
        eprintln!("gta4xltool: cannot read {BOOT_PART} (adb needs a device, and root: recovery is enough)");
        return 1;
    }
    if !pull(DTBO_PART, &dtbo_path) {
        eprintln!("gta4xltool: cannot read {DTBO_PART}");
        return 1;
    }
    let boot = match fs::read(&boot_path) {
        Ok(b) => b,
        Err(e) => {
            eprintln!("gta4xltool: cannot read {}: {e}", boot_path.display());
            return 1;
        }
    };
    let dtbo = match fs::read(&dtbo_path) {
        Ok(b) => b,
        Err(e) => {
            eprintln!("gta4xltool: cannot read {}: {e}", dtbo_path.display());
            return 1;
        }
    };

    // The Android boot image header (v0..v2 share these first fields) says where S-Boot loads what, which is
    // exactly what [boot_image] in gta4xlwifi.toml has to match.
    if boot.len() >= 48 && &boot[..8] == BOOT_MAGIC {
        let page = le32(&boot, 36).unwrap_or(0);
        let version = le32(&boot, 40).unwrap_or(0);
        let kernel = le32(&boot, 12).unwrap_or(0);
        let ramdisk = le32(&boot, 20).unwrap_or(0);
        let tags = le32(&boot, 28).unwrap_or(0);
        println!(
            "  boot     header v{version}, page {page}, base {:#010x} (kernel {:#010x}, ramdisk {:#010x}, tags {:#010x})",
            kernel & !0x000f_ffff,
            kernel,
            ramdisk,
            tags
        );
    } else {
        eprintln!("gta4xltool: {BOOT_PART} is not an Android boot image (no ANDROID! magic)");
        return 1;
    }

    let base = fdt_blobs(&boot);
    if base.is_empty() {
        eprintln!("gta4xltool: no device tree in the boot image");
        return 1;
    }
    if let Err(e) = fs::create_dir_all(out) {
        eprintln!("gta4xltool: cannot make {}: {e}", out.display());
        return 1;
    }
    let target = out.join("gta4xlwifi.dtb");
    if let Err(e) = fs::write(&target, &boot[base[0].0..base[0].0 + base[0].1]) {
        eprintln!("gta4xltool: cannot write {}: {e}", target.display());
        return 1;
    }
    println!("  dtb      {} ({} bytes) ← the boot image", target.display(), base[0].1);

    // S-Boot does not read a bare FDT out of the boot image's DTB section: it reads Samsung's DT *table*
    // (magic d7b7ab1e, the same format as the dtbo partition), which is what the stock image carries there and
    // what [boot_image] dtb must point at for the image to be one S-Boot accepts. Take that section verbatim.
    let dtb_section = boot_image_dtb_section(&boot);
    match dtb_section {
        Some((off, len, samsung_table)) => {
            let p = out.join("gta4xlwifi-dtb-table.bin");
            if let Err(e) = fs::write(&p, &boot[off..off + len]) {
                eprintln!("gta4xltool: cannot write {}: {e}", p.display());
                return 1;
            }
            println!(
                "  dtb tbl  {} ({len} bytes, {}) ← the boot image's DTB section, for mkbootimg --dtb",
                p.display(),
                if samsung_table { "Samsung DT table d7b7ab1e" } else { "not a Samsung table" }
            );
        }
        None => eprintln!("gta4xltool: the boot image has no DTB section"),
    }

    let overlays = fdt_blobs(&dtbo);
    for (n, (off, size)) in overlays.iter().enumerate() {
        let p = out.join(format!("gta4xlwifi-dtbo-{n}.dtb"));
        if let Err(e) = fs::write(&p, &dtbo[*off..*off + *size]) {
            eprintln!("gta4xltool: cannot write {}: {e}", p.display());
            return 1;
        }
        println!("  dtbo     {} ({size} bytes)", p.display());
    }
    if overlays.is_empty() {
        eprintln!("gta4xltool: no device trees in the dtbo partition");
    }
    let _ = fs::remove_dir_all(&tmp);
    0
}
