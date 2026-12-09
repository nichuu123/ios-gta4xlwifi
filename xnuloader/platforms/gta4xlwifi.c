/*
 * The Samsung Galaxy Tab S6 Lite (2020) Wi-Fi (SM-P610, gta4xlwifi, Exynos 9611, Mali-G72 MP3).
 *
 * Every address here is from the tablet's own sources, as docs/hardware.md records them:
 *
 *   GIC      GIC-400 (GICv2): GICD 0x12301000, GICC 0x12302000 (8 KiB, GICC_DIR at +0x10000); no redistributors.
 *            (tablet device tree: arm,cortex-a15-gic)
 *   CPUs     8: four Cortex-A53 (MPIDR 0x000-0x003) then four Cortex-A73 (0x100-0x103); the A53s are the small cores.
 *            (tablet dmesg / midr: 410fd034 A53, 410fd09 A73)
 *   timer    26 MHz, and CNTFRQ_EL0 reads it (the loader printed CNTFRQ=26000000 on this board).
 *   display  S-Boot's framebuffer at 0xCA000000 (s3cfb.bootloaderfb=0xca000000): 1200x2000x4, so 0x927C00 bytes.
 *            This is also how the loader tells this board apart: no other platform has this framebuffer base.
 *   PMU     0x11860000, SWRESET at +0x400 (the restart; the 9610's PMU is a different block from the S9's 0x14060000).
 *   watchdogs watchdog_cl0 @ 0x10050000, watchdog_cl1 @ 0x10060000 (tablet device tree).
 *   UFS     0x13520000, which the kernel's own driver may take over (ufs_native=).
 *
 * The UART is Samsung's own (samsung,exynos-uart @ 0x13820000, ttySAC0), not a PL011, so .uart is 0: the loader does
 * not write to it. The log that matters is the screen and the ESP.
 *
 * Nothing of this has been checked beyond the loader's own banner on the tablet's display: `XNULOADER v3`, with
 * `currentEL=1 MIDR=410fd034 CNTFRQ=26000000`, which is the read-back of the CPU and timer lines above.
 */
static const struct platform platform_gta4xlwifi = {
	.name = "gta4xlwifi", .io_base = 0x10000000, .io_size = 0x10000000,
	.gic_dist = 0x12301000, .gic_cpu = 0x12302000, .uart = 0,
	.cores = 8, .core_mpidr = (const uint32_t[]){ 0x000, 0x001, 0x002, 0x003, 0x100, 0x101, 0x102, 0x103 },
	.small_cores = 0x0f, .timer_hz = 26000000, .fb_base = 0xCA000000,
	.ufs_hc = 0x13520000,
	.recovery_pmu = 0x11860000, .pmu_swreset = 0x400, .data_part = "USERDATA",
	/*
	 * A restart comes back into BOOT, not recovery: there is no logdump and no USB, so the log that matters is the
	 * one this run saves to the ESP, and a reset into recovery would need a person with the keys for every run.
	 * recovery=1 on the command line asks for the old behaviour (INFORM3, S-Boot starts recovery).
	 */
	.boot_on_reset = 1,
	/*
	 * The tablet's own kernel (refs/kernel-gta4xl, fs/pstore/ram.c) lays ramoops out as dump (0x80000), console
	 * (0x80000), ftrace (0x80000), pmsg (0x80000) at 0xf9d10000. The dump zone's stored signature is "DBGC" (the
	 * kernel's argument 0 XOR PERSISTENT_RAM_SIG). The loader's log goes in the first 0x80000: after a run, the next
	 * recovery start shows it as /sys/fs/pstore/dmesg-ramoops-0.
	 */
	.ram_dump = 0xF9D10000, .ram_dump_size = 0x80000,
	.exynos_wdt = 0x10050000, .exynos_wdt_other = 0x10060000, .exynos_wdt_pmu_bit = 0,
	.parked_cores = 0, .affinity_unreliable = 0,
	/*
	 * No move: the loader takes a free 64 MiB for the payload itself. The firmware's fixed 0xF0000000 is inside
	 * this board's modem_if window (0xED000000 + 0x8A00000, reserved even though there is no modem), which is what
	 * the tablet's first run reported: "the payload region is not free (the firmware keeps it reserved)".
	 */
	.payload_home = 0,
	/*
	 * The firmware reserves both of these already (MemoryMapLib); naming them here has the loader reserve them too,
	 * so that nothing UEFI hands out later and no kernel allocation lands in them.
	 */
	.keep_out = {
		{ 0xE9400000, 0x02800000, "ABOX: abox_rmem" },
		{ 0xED000000, 0x08A00000, "modem_if (reserved by the firmware; this board has no modem)" },
	},
};
