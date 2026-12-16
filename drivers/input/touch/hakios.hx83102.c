/*
 * The touch screen of the Galaxy Tab S6 Lite: a Himax HX83102E on the Exynos 9611's SPI6 (0x13900000, USI_PERI_SPI0),
 * chip select 0, 7 MHz, mode 0. Only with boot-arg hx83102=1.
 *
 * The bus is the polled Exynos SPI master of drivers/soc/exynos/hakios.exynos_spi.c, described below from the tablet's
 * own device tree (refs/kernel-gta4xl .../exynos9611-gta4xlwifi_common.dtsi):
 *   spi_6 (0x13900000, FIFO 64) with its USI mode word at usi@10011030 (mode 2 = SPI)
 *   pins gpp2-0..3 (pinctrl@139B0000, bank offset 0x040) in function 2
 *   reset   gpg1-4 (pinctrl@139B0000, bank offset 0x0E0), low 20 ms then high 50 ms
 *   irq     gpa0-0 (pinctrl@11850000, bank offset 0x020), low while the chip has something to send
 *
 * Himax's protocol, as Samsung's GPL driver (drivers/input/touchscreen/himax/himax_83102E) sends it over SPI:
 *   write  F2 <command> <bytes...>
 *   read   F3 <command> 00, then the bytes are clocked in
 * A register read is: burst mode on (0x13=0x31, 0x0D=0x10|auto), the 32-bit address written to command 0x00, 0x0C=0,
 * then command 0x08 returns the bytes. The touch report is read from command 0x00 with no address: the coordinates are
 * four bytes per finger (x and y, high byte first) and the finger count is the low nibble of the byte four from the
 * end of the report (himax_common.c, himax_parse_report_points).
 *
 * The chip's own firmware stays where it is: the driver does not write flash. If the panel's chip boots without a
 * report, the next step is the firmware download, not a change here.
 *
 * Steps, each said in the log before it is made (hx83102_steps=N stops after the first N):
 *   1  map the SPI, the pins and the two GPIO blocks, and say what they are set to
 *   2  the clocks on, the USI to SPI, then the chip out of reset; read its ID and firmware versions
 *   3  one touch report, as the bytes it is
 *   4  watch the IRQ pin and post every finger to /dev/hakios-touch (the default)
 */
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/hakios.input.h>
#include <sys/systm.h>
#include <sys/hakios.exynos_soc.h>
#include <sys/hakios.exynos_spi.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>

#define TOP_PA                  EXYNOS_PINCTRL_TOP_PA
#define GPP2_OFF                0x040           /* the bus's four pins, in the TOP pin controller */
#define GPG1_OFF                0x0E0           /* gpg1: the chip's reset (pin 4), panel buck_en (2), lcd_rst (3) */
#define GPG2_OFF                0x100           /* gpg2: panel ldo_en (pin 4) */
#define GPA0_OFF                0x020           /* ALIVE: the chip's IRQ */
#define RST_PIN                 4
#define IRQ_PIN                 0

#define BANK_CON                0x00
#define BANK_DAT                0x04
#define BANK_PUD                0x08

#define PANEL_W                 1200            /* himax,panel-coords = <0 1200 0 2000>: the glass's own pixels */
#define PANEL_H                 2000
#define FINGERS                 10
#define AREA_BYTES              12              /* (10 / 4 + 1) * 4: the width of each finger */
#define REPORT_BYTES            (4 * FINGERS + AREA_BYTES + 4)  /* 56: the points, the areas, and the trailer */
#define FINGER_COUNT_AT         (REPORT_BYTES - 4)

#define POLL_MS                 8
#define EDGE_SLACK              24              /* raw units past the range that are still a finger at the edge */

/*
 * The panel and the touch area are the same rectangle. The screen is the panel's own 1200 x 2000 pixels (the boot's
 * fbwidth and fbheight, which the driver reads too, and which the iOS side lays itself out on), and the chip reports
 * in those pixels: himax,display-coords = <0 1200 0 2000>. So the mapped point covers the whole picture, edge to edge.
 *
 * Calibration, if a tap ever lands away from the finger. Read the raw numbers (hx83102_log=1 says every sample, raw
 * and mapped) and give the range the chip really uses:
 *   hx_x_min, hx_x_max, hx_y_min, hx_y_max   the raw range that fills the screen (default 0 1199 0 1999)
 *   hx_swap=1          the axes are exchanged
 *   hx_flip_x=1, hx_flip_y=1   that axis is mirrored
 * A raw value a little outside the range is a finger at the edge and is clamped into it. A value far outside it is not
 * a finger: the report around it is torn (the chip was writing it as the bus read it) and the whole sample is dropped.
 */
static uint32_t screen_w = PANEL_W, screen_h = PANEL_H;
static uint32_t x_max = PANEL_W - 1, y_max = PANEL_H - 1;
static uint32_t raw_x_min, raw_x_max = PANEL_W - 1, raw_y_min, raw_y_max = PANEL_H - 1;
static uint32_t swap_xy, flip_x, flip_y, log_samples;
static uint32_t poll_us = 2000;            /* 500 looks a second: a swipe is sampled finer than the screen refreshes */
static uint32_t deadband = 2;              /* a point must move this many panel pixels before it is a new MOVE */
static uint32_t max_jump = 40;   /* 168: 120 let 32px single-sample spikes through (still scrolls sometimes) */            /* a move further than this many pixels in one sample is a torn read */
static uint64_t jumps;                     /* samples held back as too far: said with the minute's line */
static uint32_t raw_seen_x_min = 0xffff, raw_seen_x_max, raw_seen_y_min = 0xffff, raw_seen_y_max;
static uint64_t torn;                      /* samples dropped as torn: said with the minute's line */

static struct hakios_exynos_spi bus = {
	.name = "hx83102-spi",
	.regs_pa = EXYNOS_SPI6_PA,
	.usi_mode_pa = EXYNOS_USI_PERI_SPI0_MODE_PA,
	.cmu_pa = EXYNOS_CMU_PERI_PA, .cmu_size = 0x4000,
	.gates = { 0x200c, 0x2080, 0x2098, 0x209c }, .ngates = 4,
	.qch = 0x304c, .div = 0x1804, .mux = 0x0120,
	.div_ratio = 15, .ipclk_mhz = 400,              /* 400 MHz / 16 = 25 MHz, SCLK 6.25 MHz (panel limit 7 MHz) */
	.pins_pa = TOP_PA + GPP2_OFF,
	.pins_mask = 0xffffu, .pins_want = 0x2222u,     /* gpp2-0..3 in function 2 */
	.pud_mask = 0xffffu, .pud_want = 0,
	.fifo_bytes = 64,
	/*
	 * CPOL 1, CPHA 1. The device tree says nothing, but the chip's own driver sets it: himax_platform_SPI.c,
	 * himax_spi_probe, `spi->mode = SPI_MODE_3`. At mode 0 every register read came back 0xff (the first boot's log,
	 * 9 December): the chip drives its answer on the falling edge and the controller sampled the wrong one.
	 */
	.mode = 3,
	.fb_delay = 0,
};

static vm_offset_t top, alive, gpg1, gpa0;
static uint64_t frames, reports, errors;

static inline uint32_t
rd(vm_offset_t base, uint32_t off)
{
	return *(volatile uint32_t *)(base + off);
}

static inline void
wr(vm_offset_t base, uint32_t off, uint32_t v)
{
	*(volatile uint32_t *)(base + off) = v;
}

static void
sleep_ms(uint32_t ms)
{
	delay_for_interval(ms, NSEC_PER_MSEC);
}

/* A pin's function nibble in its bank's CON register. */
static void
pin_function(vm_offset_t bank, uint32_t pin, uint32_t function)
{
	uint32_t shift = 4 * pin, con = rd(bank, BANK_CON);

	wr(bank, BANK_CON, (con & ~(0xfu << shift)) | (function << shift));
}

static void
pin_pull(vm_offset_t bank, uint32_t pin, uint32_t pull)
{
	uint32_t shift = 2 * pin, pud = rd(bank, BANK_PUD);

	wr(bank, BANK_PUD, (pud & ~(3u << shift)) | (pull << shift));
}

static void
pin_write(vm_offset_t bank, uint32_t pin, bool high)
{
	uint32_t dat = rd(bank, BANK_DAT);

	wr(bank, BANK_DAT, high ? dat | (1u << pin) : dat & ~(1u << pin));
}

/* ---- Himax over SPI ------------------------------------------------------------------------------ */

static uint32_t
send(const uint8_t *tx, uint8_t *rx, uint32_t len)
{
	uint32_t status;

	hakios_exynos_spi_select(&bus, true);
	status = hakios_exynos_spi_transfer(&bus, tx, rx, len);
	hakios_exynos_spi_select(&bus, false);
	return status;
}

static uint32_t
hx_write(uint8_t command, const uint8_t *data, uint32_t len)
{
	uint8_t buf[12];
	uint32_t i;

	if (len > sizeof(buf) - 2) {
		return 1;
	}
	buf[0] = 0xF2;
	buf[1] = command;
	for (i = 0; i < len; i++) {
		buf[2 + i] = data[i];
	}
	return send(buf, NULL, len + 2);
}

static uint32_t
hx_read(uint8_t command, uint8_t *data, uint32_t len)
{
	uint8_t tx[64] = { 0xF3, command, 0x00 };
	uint8_t rx[64] = { 0 };
	uint32_t status;

	if (len <= sizeof(tx) - 3) {
		status = send(tx, rx, len + 3);
		if (status == 0) {
			memcpy(data, rx + 3, len);
		}
		return status;
	}
	hakios_exynos_spi_select(&bus, true);
	status = hakios_exynos_spi_transfer(&bus, tx, NULL, 3);
	if (status == 0) {
		status = hakios_exynos_spi_transfer(&bus, NULL, data, len);
	}
	hakios_exynos_spi_select(&bus, false);
	return status;
}

/* Burst mode: the chip advances the address itself, which a read of more than four bytes needs. */
static void
hx_burst(bool on)
{
	uint8_t v = 0x31, b = (uint8_t)(0x10 | (on ? 1 : 0));

	(void)hx_write(0x13, &v, 1);
	(void)hx_write(0x0D, &b, 1);
}

static int
hx_reg_write(uint32_t address, uint32_t val)
{
	uint8_t pkt[8] = {
		(uint8_t)address, (uint8_t)(address >> 8), (uint8_t)(address >> 16), (uint8_t)(address >> 24),
		(uint8_t)val, (uint8_t)(val >> 8), (uint8_t)(val >> 16), (uint8_t)(val >> 24),
	};

	if (hx_write(0x00, pkt, sizeof(pkt)) != 0) {
		errors++;
		return -1;
	}
	return 0;
}

static int
hx_reg_read(uint32_t address, uint8_t *data, uint32_t len)
{
	uint8_t a[4] = { (uint8_t)address, (uint8_t)(address >> 8), (uint8_t)(address >> 16), (uint8_t)(address >> 24) };
	uint8_t zero = 0;

	hx_burst(len > 4);
	if (hx_write(0x00, a, sizeof(a)) != 0 || hx_write(0x0C, &zero, 1) != 0 || hx_read(0x08, data, len) != 0) {
		if (len > 4) {
			hx_burst(false);
		}
		errors++;
		return -1;
	}
	if (len > 4) {
		hx_burst(false);
	}
	return 0;
}

/* ---- the chip ------------------------------------------------------------------------------------ */

static void
chip_reset(void)
{
	pin_function(gpg1, RST_PIN, 1);         /* output */
	pin_write(gpg1, RST_PIN, false);
	sleep_ms(20);
	say("hx83102: reset low: gpg1 CON %08x DAT %08x (bit %u %s)\n", rd(gpg1, BANK_CON), rd(gpg1, BANK_DAT), RST_PIN,
	    (rd(gpg1, BANK_DAT) >> RST_PIN) & 1 ? "high" : "low");
	pin_write(gpg1, RST_PIN, true);
	sleep_ms(50);
	say("hx83102: reset high: gpg1 CON %08x DAT %08x (bit %u %s)\n", rd(gpg1, BANK_CON), rd(gpg1, BANK_DAT), RST_PIN,
	    (rd(gpg1, BANK_DAT) >> RST_PIN) & 1 ? "high" : "low");
}

/* Safe mode (hx83102e_sense_off in Samsung's driver): required before reading IC ID / flash. */
static bool
hx_sense_off(void)
{
	uint8_t tmp[4] = { 0 };
	uint8_t psw_lb = 0x27, psw_ub = 0x95;

	(void)hx_read(0x13, tmp, 1);
	(void)hx_reg_write(0x9000005C, 0x000000A5);
	sleep_ms(20);
	for (int try = 0; try < 5; try++) {
		(void)hx_write(0x31, &psw_lb, 1);
		(void)hx_write(0x32, &psw_ub, 1);
		if (hx_reg_read(0x900000A8, tmp, 4) == 0) {
			say("hx83102: safe mode check try %d: 0x900000a8 = %02x %02x %02x %02x\n", try,
			    tmp[0], tmp[1], tmp[2], tmp[3]);
			if (tmp[0] == 0x0C) {
				/*
				 * Samsung's hx83102_sense_off resets the scan engines here, a pulse of 0 then 1 to each,
				 * before it returns true. Without the trailing 1 the TCON and ADC stay held in reset and
				 * the chip never scans again after sense_on: the event stack then reads 0xff.
				 */
				(void)hx_reg_write(0x80020020, 0x00000000);     /* TCON reset */
				sleep_ms(1);
				(void)hx_reg_write(0x80020020, 0x00000001);
				(void)hx_reg_write(0x80020094, 0x00000000);     /* ADC reset */
				sleep_ms(1);
				(void)hx_reg_write(0x80020094, 0x00000001);
				return true;
			}
		}
		sleep_ms(5);
		chip_reset();
	}
	return false;
}

/* Return from safe mode to active touch scanning (hx83102e_sense_on). */
static void
hx_sense_on(void)
{
	uint8_t dummy[4];

	(void)hx_read(0x08, dummy, sizeof(dummy));
	hx_burst(false);
	(void)hx_reg_write(0x9000005C, 0x00000000);
	sleep_ms(10);
	chip_reset();
}

static void
chip_versions(void)
{
	static const struct { const char *name; uint32_t address; } regs[] = {
		{ "IC ID", 0x900000D0 }, { "FW ver", 0x10007004 }, { "CFG ver", 0x10007084 },
		{ "CID major", 0x00E802 }, { "CID minor", 0x00E803 }, { "panel", 0x00E804 },
		{ "firmware major", 0x00E805 }, { "firmware minor", 0x00E806 }, { "config major", 0x00E900 },
	};
	uint8_t v[4];
	bool safe = hx_sense_off();

	say("hx83102: sense_off %s\n", safe ? "ok" : "FAILED");
	for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
		if (hx_reg_read(regs[i].address, v, 4) == 0) {
			say("hx83102: %s at %#x: %02x %02x %02x %02x\n", regs[i].name, regs[i].address,
			    v[0], v[1], v[2], v[3]);
		} else {
			say("hx83102: %s at %#x: no answer\n", regs[i].name, regs[i].address);
		}
	}
	hx_sense_on();
}

static void
dump(const char *what, const uint8_t *b, uint32_t len)
{
	char line[3 * 20 + 1];
	uint32_t i, at = 0;

	for (i = 0; i < len && i < 20; i++) {
		at += snprintf(line + at, sizeof(line) - at, "%02x ", b[i]);
	}
	say("hx83102: %s (%u bytes): %s\n", what, len, line);
}

/*
 * One report: which fingers are down, and where. The chip packs four bytes a finger and the count in the trailer.
 *
 * A finger that is down and has not moved is not posted again: the chip answers the same 56 bytes at every poll (8 ms),
 * and a MOVE for every one of them gave UIKit 125 points a second per finger that were the same point -- which is not
 * what a digitizer sends, and which its gesture recognizers weigh as if the finger were travelling. Reported: swipes
 * jumped. Only a finger whose position changed (or whose state changed) becomes a sample now.
 */
/* A raw coordinate of one axis, mapped to 0..max through the calibration. Clamped, never dropped. */
static uint32_t
calibrate(uint32_t raw, uint32_t low, uint32_t high, uint32_t max)
{
	if (high == low) {
		return 0;
	}
	if (raw <= low) {
		return 0;
	}
	if (raw >= high) {
		return max;
	}
	return (uint32_t)((uint64_t)(raw - low) * max / (high - low));
}

/*
 * A raw coordinate that the chip could not have measured: the sample is torn (the chip wrote it as the bus read it).
 * A value a little past the range is a finger at the edge and is kept, but only a little: a slack of an eighth of the
 * range let a torn sample through near an edge, and the jump that followed made iOS scroll instead of tap.
 */
static bool
plausible(uint32_t raw, uint32_t low, uint32_t high)
{
	uint32_t slack = EDGE_SLACK;

	return raw + slack >= low && raw <= high + slack && raw != 0xffff;
}

static void
report(void)
{
	uint8_t b[REPORT_BYTES];
	uint32_t x, y, rx, ry, fingers, mask = 0;
	uint64_t when = mach_absolute_time();      /* the sample's time, not the time it takes to read and post it */
	static uint32_t last_x[FINGERS], last_y[FINGERS];
	static uint32_t down_mask;
	static uint32_t gone[FINGERS];          /* samples in a row a finger that was down has been missing */
	static uint32_t pending_x[FINGERS], pending_y[FINGERS];
	static bool pending[FINGERS];           /* a far sample is waiting for a second one to agree with it */
	static uint32_t says;

	frames++;
	if (hx_read(0x30, b, sizeof(b)) != 0) {
		if (errors++ < 5) {
			say("hx83102: the report read failed\n");
		}
		return;
	}
	if (reports < 5) {
		reports++;
		dump("report", b, sizeof(b));
	}
	fingers = b[FINGER_COUNT_AT] & 0x0f;
	if (fingers > FINGERS || fingers == 0x0f) {
		fingers = 0;            /* 0xff: a bus with nothing on it, not fifteen fingers */
	}
	/*
	 * The count says how many fingers there are, not which slots they are in. Samsung's driver ignores the count
	 * for placement: it reads every slot (himax_parse_report_points) and a slot whose point is in range is a
	 * finger in that slot. Keeping the slot number is what stops the second finger's tap looking like the first
	 * finger moving across the glass when the first finger lifts and the packed slots shift down. Use all slots
	 * when the in-range slots are exactly the count the chip claims; otherwise fall back to the packed slots, so
	 * a bus with nothing on it cannot invent a finger at 0,0.
	 */
	bool all_slots = false;
	uint32_t limit = fingers;
	if (fingers > 0) {
		uint32_t valid = 0;
		for (uint32_t s = 0; s < FINGERS; s++) {
			uint32_t sx = (uint32_t)b[4 * s] << 8 | b[4 * s + 1];
			uint32_t sy = (uint32_t)b[4 * s + 2] << 8 | b[4 * s + 3];
			if (swap_xy) { uint32_t tmp = sx; sx = sy; sy = tmp; }
			if (plausible(sx, swap_xy ? raw_y_min : raw_x_min, swap_xy ? raw_y_max : raw_x_max) &&
			    plausible(sy, swap_xy ? raw_x_min : raw_y_min, swap_xy ? raw_x_max : raw_y_max)) {
				valid++;
			}
		}
		all_slots = valid == fingers;
		if (all_slots) {
			limit = FINGERS;
		}
	}
	/*
	 * One torn coordinate spoils the sample, not the finger: with no sample the finger stays where it was, and only a
	 * finger that is missing from three samples in a row is lifted (a single torn frame used to lift it and drop it
	 * again, which is what a jump or a dead tap looked like).
	 */
	for (uint32_t i = 0; i < limit; i++) {
		rx = (uint32_t)b[4 * i] << 8 | b[4 * i + 1];
		ry = (uint32_t)b[4 * i + 2] << 8 | b[4 * i + 3];
		if (swap_xy) {
			uint32_t t = rx;

			rx = ry;
			ry = t;
		}
		if (!plausible(rx, swap_xy ? raw_y_min : raw_x_min, swap_xy ? raw_y_max : raw_x_max) ||
		    !plausible(ry, swap_xy ? raw_x_min : raw_y_min, swap_xy ? raw_x_max : raw_y_max)) {
			torn++;
			continue;
		}
		raw_seen_x_min = rx < raw_seen_x_min ? rx : raw_seen_x_min;
		raw_seen_x_max = rx > raw_seen_x_max ? rx : raw_seen_x_max;
		raw_seen_y_min = ry < raw_seen_y_min ? ry : raw_seen_y_min;
		raw_seen_y_max = ry > raw_seen_y_max ? ry : raw_seen_y_max;
		x = calibrate(rx, swap_xy ? raw_y_min : raw_x_min, swap_xy ? raw_y_max : raw_x_max, x_max);
		y = calibrate(ry, swap_xy ? raw_x_min : raw_y_min, swap_xy ? raw_x_max : raw_y_max, y_max);
		if (flip_x) {
			x = x_max - x;
		}
		if (flip_y) {
			y = y_max - y;
		}
		mask |= 1u << i;
		gone[i] = 0;
		/* pending is cleared only when a move is accepted (below): clearing it here made the hold-back need
		 * two agreeing samples in a row within one sample, so a real fast flick never got through. */
		if (log_samples && says++ < 2000) {
			say("hx83102: raw %u,%u -> %u,%u of %u,%u\n", rx, ry, x, y, x_max, y_max);
		}
		x = x * 65535 / (x_max ? x_max : 1);
		y = y * 65535 / (y_max ? y_max : 1);
		if (down_mask & (1u << i)) {
			/* deadband is in the panel's pixels; the queue's units are 0..65535 */
			uint32_t band_x = deadband * 65535 / (x_max ? x_max : 1) + 1;
			uint32_t band_y = deadband * 65535 / (y_max ? y_max : 1) + 1;
			uint32_t dx = x > last_x[i] ? x - last_x[i] : last_x[i] - x;
			uint32_t dy = y > last_y[i] ? y - last_y[i] : last_y[i] - y;

			if (dx < band_x && dy < band_y) {
				continue;        /* the hand's own tremor: not a swipe */
			}
		}
		/*
		 * A finger cannot cross the glass between two samples. A move further than max_jump pixels in one sample is a
		 * torn read; it is held back, and only a second sample that agrees with it is let through (a real fast flick).
		 */
		if ((down_mask & (1u << i)) && max_jump) {
			uint32_t jump_x = max_jump * 65535 / (x_max ? x_max : 1) + 1;
			uint32_t jump_y = max_jump * 65535 / (y_max ? y_max : 1) + 1;
			uint32_t dx = x > last_x[i] ? x - last_x[i] : last_x[i] - x;
			uint32_t dy = y > last_y[i] ? y - last_y[i] : last_y[i] - y;

			if (dx > jump_x || dy > jump_y) {
				uint32_t back_x = x > pending_x[i] ? x - pending_x[i] : pending_x[i] - x;
				uint32_t back_y = y > pending_y[i] ? y - pending_y[i] : pending_y[i] - y;

				if (!pending[i] || back_x > jump_x || back_y > jump_y) {
					pending[i] = true;
					pending_x[i] = x;
					pending_y[i] = y;
					if (jumps++ < 20) {
						say("hx83102: finger %u held back: %u,%u is too far from %u,%u\n", i, x, y, last_x[i], last_y[i]);
					}
					continue;
				}
			}
		}
		pending[i] = false;
		last_x[i] = x;
		last_y[i] = y;
		hakios_touch_post_at((down_mask & (1u << i)) ? HAKIOS_TOUCH_MOVE : HAKIOS_TOUCH_DOWN, i, last_x[i], last_y[i],
		    when);
		if (!(down_mask & (1u << i))) {
			say("hx83102: finger %u down at %u,%u (of %u)\n", i, x, y, fingers);
		}
	}
	for (uint32_t i = 0; i < FINGERS; i++) {
		if (!(down_mask & (1u << i)) || (mask & (1u << i))) {
			continue;
		}
		if (++gone[i] < 3) {
			mask |= 1u << i;        /* still down until three samples in a row miss it */
			continue;
		}
		hakios_touch_post_at(HAKIOS_TOUCH_UP, i, last_x[i], last_y[i], when);
		say("hx83102: finger %u up at %u,%u\n", i, last_x[i] * x_max / 65535, last_y[i] * y_max / 65535);
	}
	down_mask = mask;
}

static void
touch_thread(__unused void *arg, __unused wait_result_t wr)
{
	uint32_t steps = 4, seen = 0;

	if (!PE_parse_boot_argn("hx83102_steps", &steps, sizeof(steps))) {
		steps = 4;
	}
	(void)PE_parse_boot_argn("hx_x_min", &raw_x_min, sizeof(raw_x_min));
	(void)PE_parse_boot_argn("hx_x_max", &raw_x_max, sizeof(raw_x_max));
	(void)PE_parse_boot_argn("hx_y_min", &raw_y_min, sizeof(raw_y_min));
	(void)PE_parse_boot_argn("hx_y_max", &raw_y_max, sizeof(raw_y_max));
	(void)PE_parse_boot_argn("hx_swap", &swap_xy, sizeof(swap_xy));
	(void)PE_parse_boot_argn("hx_flip_x", &flip_x, sizeof(flip_x));
	(void)PE_parse_boot_argn("hx_flip_y", &flip_y, sizeof(flip_y));
	(void)PE_parse_boot_argn("hx83102_log", &log_samples, sizeof(log_samples));
	(void)PE_parse_boot_argn("hx_deadband", &deadband, sizeof(deadband));
	(void)PE_parse_boot_argn("hx_max_jump", &max_jump, sizeof(max_jump));
	if (PE_parse_boot_argn("hx83102_poll_us", &poll_us, sizeof(poll_us)) && (poll_us < 500 || poll_us > 20000)) {
		poll_us = POLL_MS * 1000;
	}
	/*
	 * The screen is the panel, 1200 x 2000 (what S-Boot scans out and what the iOS side is told with the same two
	 * arguments). The picture covers the whole glass, so the touch covers the whole picture: one set of numbers, not
	 * a screen of one size and a touch area of another.
	 */
	{
		uint32_t fb = 0;

		if (PE_parse_boot_argn("fbwidth", &fb, sizeof(fb)) && fb >= 240 && fb <= 4096) {
			screen_w = fb;
		}
		if (PE_parse_boot_argn("fbheight", &fb, sizeof(fb)) && fb >= 240 && fb <= 4096) {
			screen_h = fb;
		}
	}
	x_max = screen_w - 1;
	y_max = screen_h - 1;
	say("hx83102: the screen is %u x %u pixels and the touch fills it; a sample every %u us, a move at %u pixels; raw\n",
	    screen_w, screen_h, poll_us, deadband);
	say("hx83102: range x %u..%u, y %u..%u%s%s%s\n", raw_x_min, raw_x_max, raw_y_min, raw_y_max,
	    swap_xy ? ", axes swapped" : "", flip_x ? ", x mirrored" : "", flip_y ? ", y mirrored" : "");
	say("hx83102: step 1: map SPI6 %#lx, its USI at %#lx, the pins at %#lx, the GPIO at %#lx\n", bus.regs_pa,
	    bus.usi_mode_pa, bus.pins_pa, EXYNOS_GPIO_ALIVE_PA);
	if (!hakios_exynos_spi_map(&bus, say)) {
		say("hx83102: a block could not be mapped: no touch\n");
		goto out;
	}
	top = ml_io_map(TOP_PA, 0x1000);
	alive = ml_io_map(EXYNOS_GPIO_ALIVE_PA, 0x1000);
	if (!top || !alive) {
		say("hx83102: the pin controllers could not be mapped: no touch\n");
		goto out;
	}
	gpg1 = top + GPG1_OFF;
	gpa0 = alive + GPA0_OFF;
	say("hx83102: gpp2 CON %08x PUD %08x, gpg1 CON %08x DAT %08x (reset pin %u), gpg2 CON %08x DAT %08x, gpa0 CON %08x DAT %08x (irq pin %u)\n",
	    rd(top, GPP2_OFF + BANK_CON), rd(top, GPP2_OFF + BANK_PUD), rd(gpg1, BANK_CON), rd(gpg1, BANK_DAT), RST_PIN,
	    rd(top, GPG2_OFF + BANK_CON), rd(top, GPG2_OFF + BANK_DAT), rd(gpa0, BANK_CON), rd(gpa0, BANK_DAT), IRQ_PIN);
	if (steps < 2) {
		goto out;
	}

	say("hx83102: step 2: the clocks on, the USI to SPI, the pins to the bus, then the chip out of reset\n");
	hakios_exynos_spi_power(&bus);
	hakios_exynos_spi_reset(&bus);
	pin_function(gpa0, IRQ_PIN, 0);         /* input */
	pin_pull(gpa0, IRQ_PIN, 3);             /* pulled up: the chip holds it low when it has data */
	chip_reset();
	say("hx83102: after setup gpp2 CON %08x PUD %08x (0x2222 is function 2 on pins 0..3), gpa0 CON %08x DAT %08x\n",
	    rd(top, GPP2_OFF + BANK_CON), rd(top, GPP2_OFF + BANK_PUD), rd(gpa0, BANK_CON), rd(gpa0, BANK_DAT));
	chip_versions();
	if (steps < 3) {
		goto out;
	}

	say("hx83102: step 3: one report, as it comes\n");
	hakios_exynos_spi_report(&bus, say);
	/* The firmware boots from the chip's flash after reset; give it time, then look a few times. */
	sleep_ms(150);
	for (int i = 0; i < 5; i++) {
		report();
		sleep_ms(20);
	}
	if (steps < 4) {
		goto out;
	}

	say("hx83102: step 4: the report is read when the chip says it has one (IRQ low) and at least every %u us\n",
	    POLL_MS * 1000);
	{
		uint64_t last_read = 0, slow;

		nanoseconds_to_absolutetime((uint64_t)POLL_MS * NSEC_PER_MSEC, &slow);
		for (;;) {
			bool low = (rd(gpa0, BANK_DAT) & (1u << IRQ_PIN)) == 0;
			uint64_t now = mach_absolute_time();

			/*
			 * Read when the chip raises its IRQ, and otherwise at least every POLL_MS: the chip rewrites its report on
			 * each scan (about 120 times a second) and a read that overlaps a write is torn. The IRQ line is a level
			 * that this board's pin controller has also shown stuck high, so the slower look stays as the fallback that
			 * keeps a tap working.
			 */
			if (low || last_read == 0 || now - last_read >= slow) {
				report();
				last_read = now;
			}
			if (++seen % (60 * 1000 * 1000 / poll_us) == 0) {
				say("hx83102: a minute: %llu looks, %llu reports, %llu errors, %llu torn, %llu held back, IRQ %s; seen x %u..%u, y %u..%u\n",
				    frames, reports, errors, torn, jumps, low ? "low" : "high",
				    raw_seen_x_min == 0xffff ? 0 : raw_seen_x_min, raw_seen_x_max, raw_seen_y_min == 0xffff ? 0 : raw_seen_y_min,
				    raw_seen_y_max);
			}
			delay_for_interval(poll_us, NSEC_PER_USEC);
		}
	}
out:
	say("hx83102: stopping here (hx83102_steps=%u)\n", steps);
	thread_terminate(current_thread());
}

void
hakios_hx83102_init(void)
{
	uint32_t enabled = 0;
	thread_t thread;

	if (!PE_parse_boot_argn("hx83102", &enabled, sizeof(enabled)) || enabled == 0) {
		return;
	}
	if (kernel_thread_start(touch_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}
