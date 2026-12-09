/*
 * The Galaxy Tab S6 Lite's display: the Exynos 9611's DECON-F at 0x148B0000 and its DSIM0 at 0x148E0000, and the
 * Himax HX83102E panel's brightness. Only with boot-arg decon=1.
 *
 * Why this file exists, and what it does NOT do:
 *
 *   The boot loader (S-Boot) starts the display before it starts anything else: it sets the panel's own controller up
 *   over DSIM, programs DECON-F's window 0 and leaves its framebuffer at 0xCA000000, 1200 x 2000, 32 bits a pixel
 *   ("display 1200 x 2000 at ca000000" in the loader's log). That picture is on the glass while iOS draws into the same
 *   buffer, so the two halves that matter -- the DSIM link and the panel -- are already running, and this driver does
 *   not re-program them. A second start of the panel is the one thing that turns this board's screen black (the A51's
 *   port writes VIDCON/VIDTCON and a full panel init, and a wrong timing there leaves nothing on the glass).
 *
 *   What it does instead:
 *     1  maps DECON-F and DSIM0 and says what they are set to: which window is on, where it scans from, how many bytes
 *        it takes, the DSIM's link state (PLL, video mode, the PHY's lane state) and its resolution register. That is
 *        the proof that the picture is the hardware's, not a guess;
 *     2  can point window 0 at another buffer and commit it (`decon_fb=<hex>`, a shadow update) -- for a framebuffer
 *        that is not the boot loader's;
 *     3  sets the panel's brightness: DCS 0x51, three bytes (the register and a 12-bit value in nits), as Samsung's
 *        own panel driver for this board sends it (refs/kernel-gta4xl .../dpu20/panels/hx83102e_gta4xl_lcd_ctrl.c:
 *        bl_reg[0] = 0x51, bl_reg[1] = nits >> 8, bl_reg[2] = nits). It registers with hakios.backlight.cpp, so what
 *        iOS sets reaches it, and `panel_br=N` (0-255) sets it at start.
 *
 * Sources, all read for this port:
 *   - the A51 port (AnkitChoudhary-1/Hakios-Galaxy-A515F, MIT), drivers/display/ExynosDECON.h/.cpp: the offsets that port
 *     uses for this family (VIDCON0/WINCON0/VIDOSD0x/VIDW00ADD0B0/ADD1B0/ADD2/SHADOWCON/UPDATE). **They are not this
 *     block's map**: read here, 0x0a0 holds 0x07d004b0 (1200 | 2000 << 16, a size) and every window control word reads
 *     0, so the driver says the words it reads raw and writes none of them. Finding the real map is the work left;
 *   - Samsung's GPL DPU20 driver for gta4xl (refs/kernel-gta4xl): the panel file above for the brightness packet, and
 *     cal_9610/regs-dsim.h for the DSIM status registers;
 *   - this port's own Galaxy S9 panel driver (hakios.s6e3ha8.c): the DSIM packet FIFO protocol (PKTHDR 0x58,
 *     PAYLOAD 0x5C, FIFOCTRL 0x68, INTSRC 0x50), reused here as that file documents it.
 *
 * Not done: the panel's own init, sleep and wake (panel_power=1 would need the panel's sequence and its regulator and
 * reset pins; the boot loader's state is left alone), the DPP scaler, and the brightness curve Samsung measures for
 * each level. The curve here is a smooth one (2 to 400 nits, the panel's range), not Samsung's table: the levels are
 * perceptually even, they are not the same 256 values.
 */
#include <kern/clock.h>
#include <kern/startup.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/systm.h>
#include <sys/hakios.exynos_soc.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>

extern int hakios_panel_register(const char *name, int (*set)(int level));     /* hakios.backlight.cpp */
extern void hakios_tl(const char *format, ...) __printflike(1, 2);             /* drivers/input/hakios.input.c */

/* DECON-F (9611): the A51's header, which is this SoC's controller */
#define DECON_VIDCON0           0x0000
#define DECON_VIDCON1           0x0004
#define DECON_VIDTCON0          0x0010
#define DECON_VIDTCON1          0x0014
#define DECON_VIDTCON2          0x0018
#define DECON_WINCON0           0x0020
#define DECON_VIDOSD0A          0x0040
#define DECON_VIDOSD0B          0x0044
#define DECON_VIDOSD0C          0x0048
#define DECON_VIDW00ADD0B0      0x00A0
#define DECON_VIDW00ADD1B0      0x00A4
#define DECON_VIDW00ADD2        0x00A8
#define DECON_SHADOWCON         0x0034
#define DECON_UPDATE            0x0038
#define DECON_FRAME_COUNT       0x02A0          /* (dpu20: FRAME_COUNT; said only, not used) */

#define VIDCON0_ENVID           (1u << 0)
#define WINCON0_ENWIN           (1u << 0)

/* DSIM0: as the S9's panel driver has it (Samsung's dsim_reg.c) */
#define DSIM_LINK_STATUS0       0x08
#define  VIDEO_MODE_STATUS      (1u << 24)
#define DSIM_LINK_STATUS1       0x0c
#define DSIM_LINK_STATUS3       0x14
#define  PLL_STABLE             (1u << 0)
#define DSIM_DPHY_STATUS        0x1c
#define DSIM_RESOL              0x3c
#define  RESOL_VGET(x)          (((x) >> 16) & 0x1fff)
#define  RESOL_HGET(x)          ((x) & 0x1fff)
#define DSIM_INTSRC             0x50
#define  SFR_PH_EMPTY           (1u << 28)
#define DSIM_PKTHDR             0x58
#define DSIM_PAYLOAD            0x5c
#define DSIM_FIFOCTRL           0x68
#define  FULL_PH                (1u << 11)
#define  EMPTY_PH               (1u << 10)      /* (the header FIFO empty: Samsung takes that for "sent" too) */
#define  FULL_PL                (1u << 9)
#define DCS_LONG                0x39
#define DCS_SHORT               0x05

#define PANEL_WIDTH             1200
#define PANEL_HEIGHT            2000
#define PANEL_STRIDE            (PANEL_WIDTH * 4)
#define PANEL_BYTES             ((uint32_t)PANEL_STRIDE * PANEL_HEIGHT)

static vm_offset_t decon, dsim;
static bool decon_on;
static int panel_level = -1;
static uint32_t panel_sent, panel_failed;

static inline uint32_t
drd(uint32_t off)
{
	return *(volatile uint32_t *)(decon + off);
}

static inline void
dwr(uint32_t off, uint32_t v)
{
	*(volatile uint32_t *)(decon + off) = v;
}

static inline uint32_t
srd(uint32_t off)
{
	return *(volatile uint32_t *)(dsim + off);
}

static inline void
swr(uint32_t off, uint32_t v)
{
	*(volatile uint32_t *)(dsim + off) = v;
}

/* a moment `us' microseconds from now, by the clock: a loop bounded by it spins, where delay() would sleep a tick */
static uint64_t
deadline_us(uint64_t us)
{
	uint64_t interval;

	nanoseconds_to_absolutetime(us * NSEC_PER_USEC, &interval);
	return mach_absolute_time() + interval;
}

/* one DSIM packet: its payload four bytes a word, then its header; true once the DSIM says the header has gone out */
static bool
dsim_packet(uint32_t header, const uint8_t *payload, uint32_t len)
{
	uint64_t deadline = deadline_us(50000);
	bool sent;

	while ((srd(DSIM_FIFOCTRL) & (FULL_PH | FULL_PL)) && mach_absolute_time() < deadline) {
	}
	if (srd(DSIM_FIFOCTRL) & (FULL_PH | FULL_PL)) {
		return false;
	}
	swr(DSIM_INTSRC, SFR_PH_EMPTY);
	for (uint32_t i = 0; i < len; i += 4) {
		uint32_t word = 0;

		for (uint32_t j = 0; j < 4 && i + j < len; j++) {
			word |= (uint32_t)payload[i + j] << (8 * j);
		}
		swr(DSIM_PAYLOAD, word);
	}
	swr(DSIM_PKTHDR, header);
	for (deadline = deadline_us(50000); !(srd(DSIM_INTSRC) & SFR_PH_EMPTY) && !(srd(DSIM_FIFOCTRL) & EMPTY_PH) &&
	    mach_absolute_time() < deadline;) {
	}
	sent = (srd(DSIM_INTSRC) & SFR_PH_EMPTY) || (srd(DSIM_FIFOCTRL) & EMPTY_PH);
	swr(DSIM_INTSRC, SFR_PH_EMPTY);
	return sent;
}

/* one DCS command: a byte alone short, anything longer long */
static bool
dsim_send(const uint8_t *data, uint32_t len)
{
	if (len == 1) {
		return dsim_packet(DCS_SHORT | (uint32_t)data[0] << 8, NULL, 0);
	}
	return dsim_packet(DCS_LONG | (len & 0xff) << 8 | (len >> 8) << 16, data, len);
}

/*
 * The panel's brightness: DCS 0x51 with the panel's own brightness code, and the code RISES with the light. Samsung's
 * table for THIS panel (refs/kernel-gta4xl .../panels/hx83102e_gta4xl_param.h, `brightness_table`, 307 levels) starts
 * at 30 for its dimmest usable level, is 1400 at level 128 and ends at 3030 at level 255 -- and only the very last entry
 * (level 306) is 3445. Two earlier versions of this driver were wrong and the tablet showed it: the first sent the nits
 * themselves (152 then 400), the second inverted them (code 0x00C = 12), and that is almost black -- which is what the
 * owner saw: a black screen. The line here follows the table's own shape: 30 at level 2, 3030 at level 255.
 * `panel_code=HEX` sends a raw code instead, for a test. Level 0 and 1 are the dimmest code, not "off": off is the
 * panel's sleep, which this driver does not have.
 */
static uint32_t panel_code_arg;                  /* panel_code=HEX: sent instead of the level */
static int
panel_set(int level)
{
	uint8_t bl[3];
	uint32_t code;

	if (!decon_on || level < 0 || level > 255) {
		return EINVAL;
	}
	code = panel_code_arg != 0 ? panel_code_arg :
	    (level < 2 ? 30u : 30u + ((uint32_t)level - 2u) * 3000u / 253u);
	if (code > 0xfff) {
		code = 0xfff;
	}
	bl[0] = 0x51;
	bl[1] = (uint8_t)((code >> 8) & 0x0f);
	bl[2] = (uint8_t)(code & 0xff);
	if (!dsim_send(bl, sizeof(bl))) {
		panel_failed++;
		return EIO;
	}
	panel_sent++;
	panel_level = level;
	hakios_tl("decon: brightness %d sent: code %u/%u (%02x %02x)\n", level, code, 3030u, bl[1], bl[2]);
	return 0;
}

/* step 1 and 2: what DECON-F and DSIM0 are set to, read and said */
static void
report(void)
{
	uint32_t vidcon0 = drd(DECON_VIDCON0), wincon0 = drd(DECON_WINCON0);
	uint32_t start = drd(DECON_VIDW00ADD0B0), end = drd(DECON_VIDW00ADD1B0);
	uint32_t add2 = drd(DECON_VIDW00ADD2), tcon2 = drd(DECON_VIDTCON2);
	uint32_t link0 = srd(DSIM_LINK_STATUS0), link1 = srd(DSIM_LINK_STATUS1);
	uint32_t link3 = srd(DSIM_LINK_STATUS3), dphy = srd(DSIM_DPHY_STATUS), resol = srd(DSIM_RESOL);
	uint32_t shown_h = RESOL_HGET(resol), shown_v = RESOL_VGET(resol);

	hakios_tl("decon: DECON-F %lx DSIM0 %lx\n", (uint64_t)EXYNOS_DECON_PA, (uint64_t)EXYNOS_DSIM0_PA);
	hakios_tl("decon: VIDCON0 %x (video output %s); the A51's window-0 control offset (%x) reads %x\n", vidcon0,
	    (vidcon0 & VIDCON0_ENVID) ? "on" : "off", (uint32_t)DECON_WINCON0, wincon0);
	hakios_tl("decon: read raw at the A51's offsets: start %x, end %x, ADD2 %x, OSD0A %x, OSD0B %x, OSD0C %x\n", start,
	    end, add2, drd(DECON_VIDOSD0A), drd(DECON_VIDOSD0B), drd(DECON_VIDOSD0C));
	hakios_tl("decon: frame count %u; VIDTCON0-2 %x %x %x; SHADOWCON %x\n", drd(DECON_FRAME_COUNT),
	    drd(DECON_VIDTCON0), drd(DECON_VIDTCON1), tcon2, drd(DECON_SHADOWCON));
	hakios_tl("decon: DSIM LINK0 %x (video mode %s), LINK1 %x, LINK3 %x (PLL %s), DPHY %x, RESOL %x (%u x %u)\n",
	    link0, (link0 & VIDEO_MODE_STATUS) ? "running" : "not running", link1, link3,
	    (link3 & PLL_STABLE) ? "stable" : "NOT stable", dphy, resol, shown_h, shown_v);
	/*
	 * The window words above are read at the A51's offsets. On THIS controller they are not window registers: 0x0a0
	 * reads 0x07d004b0, which is 1200 | 2000 << 16 -- a size, the panel's own -- and not any buffer address. So the
	 * A51's map is not this block's map, and this driver does not claim it is: the words are said raw, and the one
	 * thing looked for is where a buffer address lives at all.
	 */
	hakios_tl("decon: the A51's window offsets hold %x %x %x %x %x %x: 0x7d004b0 is 1200 | 2000 << 16, a size word, "
	    "not an address -- the A51's map is not this controller's\n", start, end, add2, drd(DECON_VIDOSD0A),
	    drd(DECON_VIDOSD0B), drd(DECON_VIDOSD0C));

	/* where the size word repeats: each copy is a candidate place for a window's own registers */
	{
		uint32_t found = 0;
		char where[160] = { 0 };

		for (uint32_t off = 0; off < 0x1000; off += 4) {
			if (drd(off) == 0x07d004b0u && found < 12) {
				size_t at = strlen(where);

				snprintf(where + at, sizeof(where) - at, " %03x", off);
				found++;
			}
		}
		hakios_tl("decon: the size word 7d004b0 appears %u time(s) in 0..fff:%s\n", found, found ? where : " none");
	}
	/*
	 * decon_dump=1: the whole block as words, for a map that matches the silicon instead of the A51's.
	 */
	{
		uint32_t dump = 0;

		if (PE_parse_boot_argn("decon_dump", &dump, sizeof(dump)) && dump != 0) {
			for (uint32_t base = 0; base < 0x100; base += 0x20) {
				hakios_tl("decon: %03x: %08x %08x %08x %08x %08x %08x %08x %08x\n", base,
				    drd(base + 0x00), drd(base + 0x04), drd(base + 0x08), drd(base + 0x0c), drd(base + 0x10),
				    drd(base + 0x14), drd(base + 0x18), drd(base + 0x1c));
			}
			for (uint32_t base = 0x200; base < 0x220; base += 0x20) {
				hakios_tl("decon: %03x: %08x %08x %08x %08x %08x %08x %08x %08x\n", base,
				    drd(base + 0x00), drd(base + 0x04), drd(base + 0x08), drd(base + 0x0c), drd(base + 0x10),
				    drd(base + 0x14), drd(base + 0x18), drd(base + 0x1c));
			}
		}
	}
	if (shown_h == PANEL_WIDTH && shown_v == PANEL_HEIGHT) {
		hakios_tl("decon: the DSIM sends %u x %u, the panel's size\n", shown_h, shown_v);
	} else {
		hakios_tl("decon: the DSIM's RESOL says %u x %u, not %d x %d (left as the loader set it)\n", shown_h, shown_v,
		    PANEL_WIDTH, PANEL_HEIGHT);
	}
}

/* the start: only with decon=1 */
static void
dec_9611_init(void)
{
	uint32_t on = 0, level = 0, fb = 0;
	static bool begun;

	if (begun) {
		return;
	}
	begun = true;
	if (!PE_parse_boot_argn("decon", &on, sizeof(on)) || on == 0) {
		return;
	}
	decon = ml_io_map(EXYNOS_DECON_PA, 0x1000);
	dsim = ml_io_map(EXYNOS_DSIM0_PA, 0x1000);
	if (decon == 0 || dsim == 0) {
		hakios_tl("decon: the controller did not map (%lx %lx): the display is the loader's alone\n", decon, dsim);
		return;
	}
	decon_on = true;
	report();
	if (PE_parse_boot_argn("decon_fb", &fb, sizeof(fb)) && fb != 0) {
		/*
		 * decon_fb=ADDR: look for that address in the block, and write nothing. The window offsets are not this
		 * controller's (0x0a0 holds a size word), so writing an address at them would be a guess at a register that
		 * may be someone else's; a wrong write there is a black screen, and the screen is the owner's to keep.
		 */
		uint32_t hits = 0;

		for (uint32_t off = 0; off < 0x1000; off += 4) {
			if (drd(off) == fb) {
				hakios_tl("decon: the address %x is in the block at %03x (%08x)\n", fb, off, drd(off));
				hits++;
			}
		}
		hakios_tl("decon: the address %x %s in DECON-F (0..fff); nothing was written\n", fb,
		    hits ? "appears" : "does NOT appear");
	}
	if (hakios_panel_register("HX83102E", panel_set) == 0) {
		hakios_tl("decon: the panel's brightness is this driver's (DCS 0x51 over DSIM0)\n");
	} else {
		hakios_tl("decon: the brightness service refused this driver's setter\n");
	}
	(void)PE_parse_boot_argn("panel_code", &panel_code_arg, sizeof(panel_code_arg));
	if (PE_parse_boot_argn("panel_br", &level, sizeof(level)) && level <= 255) {
		hakios_tl("decon: panel_br=%u: %s\n", level, panel_set((int)level) == 0 ? "sent" : "NOT sent");
	}
}

STARTUP(EARLY_BOOT, STARTUP_RANK_LAST, dec_9611_init);
