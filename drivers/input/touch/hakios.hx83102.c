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
#define GPG1_OFF                0x0E0           /* gpg1: the chip's reset */
#define GPA0_OFF                0x020           /* ALIVE: the chip's IRQ */
#define RST_PIN                 4
#define IRQ_PIN                 0

#define BANK_CON                0x00
#define BANK_DAT                0x04
#define BANK_PUD                0x08

#define X_MAX                   1199            /* the panel's display-coords, less one */
#define Y_MAX                   1999
#define FINGERS                 10
#define AREA_BYTES              12              /* (10 / 4 + 1) * 4: the width of each finger */
#define REPORT_BYTES            (4 * FINGERS + AREA_BYTES + 4)  /* 56: the points, the areas, and the trailer */
#define FINGER_COUNT_AT         (REPORT_BYTES - 4)

#define POLL_MS                 8

static struct hakios_exynos_spi bus = {
	.name = "hx83102-spi",
	.regs_pa = EXYNOS_SPI6_PA,
	.usi_mode_pa = EXYNOS_USI_PERI_SPI0_MODE_PA,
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
	.div_ratio = 0xff,                              /* the divider as the firmware left it */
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
	uint8_t buf[8];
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
	uint8_t request[3] = { 0xF3, command, 0x00 };
	uint32_t status;

	hakios_exynos_spi_select(&bus, true);
	status = hakios_exynos_spi_transfer(&bus, request, NULL, sizeof(request));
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

static void
chip_versions(void)
{
	static const struct { const char *name; uint32_t address; } regs[] = {
		{ "CID major", 0x00E802 }, { "CID minor", 0x00E803 }, { "panel", 0x00E804 },
		{ "firmware major", 0x00E805 }, { "firmware minor", 0x00E806 }, { "config major", 0x00E900 },
	};
	uint8_t v[4];

	for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
		if (hx_reg_read(regs[i].address, v, 4) == 0) {
			say("hx83102: %s at %#x: %02x\n", regs[i].name, regs[i].address, v[0]);
		} else {
			say("hx83102: %s at %#x: no answer\n", regs[i].name, regs[i].address);
		}
	}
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

/* One report: is any finger down, and where. */
static void
report(void)
{
	uint8_t b[REPORT_BYTES];
	uint32_t x, y, fingers;
	static uint32_t last_x, last_y;
	static bool down;

	frames++;
	if (hx_read(0x00, b, sizeof(b)) != 0) {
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
	x = (uint32_t)b[0] << 8 | b[1];
	y = (uint32_t)b[2] << 8 | b[3];
	if (fingers == 0 || x > X_MAX || y > Y_MAX) {
		if (down) {
			down = false;
			hakios_touch_post(HAKIOS_TOUCH_UP, 0, last_x, last_y);
			say("hx83102: finger up at %u,%u\n", x, y);
		}
		return;
	}
	last_x = x * 65535 / X_MAX;
	last_y = y * 65535 / Y_MAX;
	hakios_touch_post(down ? HAKIOS_TOUCH_MOVE : HAKIOS_TOUCH_DOWN, 0, last_x, last_y);
	if (!down) {
		down = true;
		say("hx83102: finger down at %u,%u (of %u)\n", x, y, fingers);
	}
}

static void
touch_thread(__unused void *arg, __unused wait_result_t wr)
{
	uint32_t steps = 4, seen = 0;
	bool was_low = false;

	if (!PE_parse_boot_argn("hx83102_steps", &steps, sizeof(steps))) {
		steps = 4;
	}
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
	say("hx83102: gpp2 CON %08x PUD %08x, gpg1 CON %08x (reset is pin %u), gpa0 CON %08x DAT %08x (irq is pin %u)\n",
	    rd(top, GPP2_OFF + BANK_CON), rd(top, GPP2_OFF + BANK_PUD), rd(gpg1, BANK_CON), RST_PIN, rd(gpa0, BANK_CON),
	    rd(gpa0, BANK_DAT), IRQ_PIN);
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
	report();
	if (steps < 4) {
		goto out;
	}

	say("hx83102: step 4: watching the IRQ pin every %u ms; a tap should say finger down\n", POLL_MS);
	for (;;) {
		bool low = (rd(gpa0, BANK_DAT) & (1u << IRQ_PIN)) == 0;

		if (low && !was_low) {
			report();
		} else if (low) {
			report();               /* the chip keeps it low while a finger moves */
		}
		was_low = low;
		if (++seen % (60 * 1000 / POLL_MS) == 0) {
			say("hx83102: a minute: %llu looks, %llu reports, %llu errors, IRQ %s\n", frames, reports, errors,
			    				    low ? "low" : "high");
		}
		sleep_ms(POLL_MS);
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
