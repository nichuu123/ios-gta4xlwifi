/*
 * The S-Pen of the Galaxy Tab S6 Lite: a Wacom W9019 digitiser under the glass, on the Exynos 9611's CMGP HSI2C 6
 * (0x11D40000, the USI's mode word at 0x11C12020), address 0x56. Only with boot-arg epen=1.
 *
 * The chip is a second digitiser, not a part of the touch screen: the Himax HX83102E reads fingers, this one reads the
 * pen's own field (hover, pressure, tilt). Its report is a plain I2C read of 14 bytes; Samsung's driver
 * (drivers/input/wacom/wacom_i2c.c, wacom_i2c_coord) says what they are:
 *   byte 0   bit 7 ready, the rest: the pen's state (bit 1: the side button)
 *   1, 2     x, high byte first
 *   3, 4     y
 *   5, 6     pressure (0: the pen is up, or hovering)
 *   7        the height above the glass
 *   8, 9     tilt about x and y (signed)
 * and the device tree (exynos9611-gta4xl_common.dtsi, wacom@56) gives the rest:
 *   power  gpg3-1 high enables the 3.3V rail (the "wacom_ldo_en" fixed regulator)
 *   irq    gpa2-6, low while there is a report
 *   pdct   gpg0-1, high while the pen is out of its holder (the digitiser scans only then)
 *   wacom,max_coords = <22560 13536>: x runs along the long edge of the glass, y along the short one
 *   wacom,invert = <0 1 1>: x as it is, y mirrored, then the two swapped into the screen's own x and y
 *
 * The pen is posted on /dev/hakios-touch with finger 16 (PEN_FINGER), which userland/src/inject.c turns into a stylus
 * event rather than a finger's. Pressure and tilt are read and logged, but the queue's record has room for a position
 * only: a drawing application sees the pen touch at full pressure (docs/porting/drivers.md).
 */
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/hakios.input.h>
#include <sys/systm.h>
#include <sys/hakios.exynos_soc.h>
#include <sys/hakios.exynos_hsi2c.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>

#define TOP_PA                  EXYNOS_PINCTRL_TOP_PA
#define ALIVE_PA                EXYNOS_GPIO_ALIVE_PA
#define GPG0_OFF                0x0C0           /* the pen's detect (pin 1) and firmware (pin 0) */
#define GPG3_OFF                0x120           /* the digitiser's 3.3V rail enable (pin 1) */
#define GPA2_OFF                0x060           /* the pen's IRQ (pin 6) */
#define PWR_PIN                 1
#define PDCT_PIN                1
#define IRQ_PIN                 6

#define BANK_CON                0x00
#define BANK_DAT                0x04
#define BANK_PUD                0x08

#define PEN_ADDR                0x56
#define PEN_X_MAX               22559           /* wacom,max_coords = <22560 13536> */
#define PEN_Y_MAX               13535
#define PEN_BYTES               14
#define PEN_FINGER              16              /* inject.c: a stylus, not a finger */
#define POLL_US                 4000            /* 250 looks a second: the pen scans at about 240 */

static struct hakios_hsi2c bus = {
	.name = "epen-i2c",
	.regs_pa = 0x11D40000UL,                /* DT: hsi2c_6 (USI_2_CMGP) */
	.usi_mode_pa = 0x11C12020UL,            /* DT: usi_2_cmgp */
	.cmu_pa = 0x11C10000UL, .cmu_size = 0x1000,     /* CMU_CMGP (DT: the ADC's sysreg, 0x11C10000) */
	/*
	 * No clock gates are written. The CMU_CMGP registers (CMGP_BUS +0x2000, SYSREG_CMGP2CP +0x205c, I2C_CMGP02's
	 * PCLK +0x202c and IPCLK +0x2028) were tried in build 166b and the write to that block ended the boot with
	 * "Unhandled implementation specific error" (an SError from an access to a block the APM has powered down), so
	 * the block is left as S-Boot set it. Until the clocks are raised the right way, the bus stays silent.
	 */
	.ngates = 0,
	.qch = 0,
	.pins_pa = 0, .pins_mask = 0, .pins_want = 0,   /* gpm8/gpm9 stay in the function the boot gave them */
	.ipclk_mhz = 200, .bus_hz = 400000,
};

static vm_offset_t top, alive;
static uint64_t samples, errors;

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
pin_function(vm_offset_t bank, uint32_t pin, uint32_t function)
{
	uint32_t shift = 4 * pin, con = rd(bank, BANK_CON);

	wr(bank, BANK_CON, (con & ~(0xfu << shift)) | ((function & 0xf) << shift));
}

static void
pin_pull(vm_offset_t bank, uint32_t pin, uint32_t pull)
{
	uint32_t shift = 2 * pin, pud = rd(bank, BANK_PUD);

	wr(bank, BANK_PUD, (pud & ~(3u << shift)) | ((pull & 3) << shift));
}

static void
pin_write(vm_offset_t bank, uint32_t pin, bool high)
{
	uint32_t dat = rd(bank, BANK_DAT);

	wr(bank, BANK_DAT, high ? dat | (1u << pin) : dat & ~(1u << pin));
}

/* One report; 0 when the chip answered with PEN_BYTES bytes. */
static uint32_t
pen_read(uint8_t *data)
{
	return hakios_hsi2c_message(&bus, PEN_ADDR, true, data, PEN_BYTES, true);
}

/*
 * The digitiser's coordinates to the screen's: x along the long edge becomes the screen's y, y along the short edge
 * becomes its x, and the pen's y is mirrored (the DT's <0 1 1>). Both come out in the queue's 0..65535.
 */
static void
pen_map(uint32_t raw_x, uint32_t raw_y, uint32_t *x, uint32_t *y)
{
	uint32_t sy = PEN_Y_MAX > raw_y ? PEN_Y_MAX - raw_y : 0;   /* y mirrored */

	*x = sy * 65535 / PEN_Y_MAX;
	*y = (raw_x > PEN_X_MAX ? PEN_X_MAX : raw_x) * 65535 / PEN_X_MAX;
}

static void
pen_thread(__unused void *arg, __unused wait_result_t wr_arg)
{
	uint32_t steps = 3, log = 0, poll = POLL_US, said = 0;
	uint32_t last_x = 0, last_y = 0;
	bool down = false;
	uint8_t data[PEN_BYTES];

	if (!PE_parse_boot_argn("epen_steps", &steps, sizeof(steps))) {
		steps = 3;
	}
	(void)PE_parse_boot_argn("epen_log", &log, sizeof(log));
	(void)PE_parse_boot_argn("epen_poll_us", &poll, sizeof(poll));
	if (poll < 1000 || poll > 40000) {
		poll = POLL_US;
	}
	top = ml_io_map(TOP_PA, 0x1000);
	alive = ml_io_map(ALIVE_PA, 0x1000);
	if (!top || !alive) {
		say("epen: the pin controllers could not be mapped: no S-Pen\n");
		goto out;
	}
	say("epen: step 1: gpg3 CON %08x DAT %08x (rail enable, pin %u), gpg0 CON %08x DAT %08x (pdct, pin %u), "
	    "gpa2 CON %08x DAT %08x (irq, pin %u)\n", rd(top + GPG3_OFF, BANK_CON), rd(top + GPG3_OFF, BANK_DAT),
	    PWR_PIN, rd(top + GPG0_OFF, BANK_CON), rd(top + GPG0_OFF, BANK_DAT), PDCT_PIN, rd(alive + GPA2_OFF, BANK_CON),
	    rd(alive + GPA2_OFF, BANK_DAT), IRQ_PIN);
	if (steps < 2) {
		goto out;
	}

	say("epen: step 2: the 3.3V rail on, the pen's pins in, the bus reset\n");
	pin_function(top + GPG3_OFF, PWR_PIN, 1);       /* output */
	pin_write(top + GPG3_OFF, PWR_PIN, true);
	delay_for_interval(20, NSEC_PER_MSEC);
	pin_function(top + GPG0_OFF, PDCT_PIN, 0);      /* input */
	pin_pull(top + GPG0_OFF, PDCT_PIN, 3);
	pin_function(alive + GPA2_OFF, IRQ_PIN, 0);     /* input */
	pin_pull(alive + GPA2_OFF, IRQ_PIN, 3);
	if (!hakios_hsi2c_map(&bus, say)) {
		say("epen: the I2C block could not be mapped: no S-Pen\n");
		goto out;
	}
	hakios_hsi2c_power(&bus);
	hakios_hsi2c_reset(&bus);
	say("epen: the pen is %s its holder (pdct %s); the bus answered %u of %llu messages\n",
	    (rd(top + GPG0_OFF, BANK_DAT) >> PDCT_PIN) & 1 ? "out of" : "in",
	    (rd(top + GPG0_OFF, BANK_DAT) >> PDCT_PIN) & 1 ? "high" : "low", bus.transfers - bus.errors,
	    (unsigned long long)bus.transfers);
	if (steps < 3) {
		goto out;
	}

	say("epen: step 3: reading a report every %u us; put the pen on the glass\n", poll);
	for (;;) {
		bool low = (rd(alive + GPA2_OFF, BANK_DAT) & (1u << IRQ_PIN)) == 0;
		uint32_t x, y, pressure, status = pen_read(data);

		if (status != 0) {
			errors++;
			if (errors < 5) {
				say("epen: the chip did not answer (bus status %#x)\n", status);
			}
			samples++;
			delay_for_interval(poll, NSEC_PER_USEC);
			continue;
		}
		samples++;
		if (!(data[0] & 0x80)) {        /* not this one: the chip has not written a fresh report */
			delay_for_interval(poll, NSEC_PER_USEC);
			continue;
		}
		pressure = (uint32_t)data[5] << 8 | data[6];
		pen_map((uint32_t)data[1] << 8 | data[2], (uint32_t)data[3] << 8 | data[4], &x, &y);
		if (log && said++ < 4000) {
			say("epen: %u,%u pressure %u height %u tilt %d,%d%s%s\n", x, y, pressure, data[7], (int8_t)data[8],
			    (int8_t)data[9], data[0] & 0x02 ? ", side button" : "", low ? ", irq low" : "");
		}
		if (pressure != 0 && !down) {
			down = true;
			last_x = x;
			last_y = y;
			hakios_touch_post(HAKIOS_TOUCH_DOWN, PEN_FINGER, x, y);
			say("epen: pen down at %u,%u (pressure %u)\n", x, y, pressure);
		} else if (pressure != 0 && down && (x != last_x || y != last_y)) {
			last_x = x;
			last_y = y;
			hakios_touch_post(HAKIOS_TOUCH_MOVE, PEN_FINGER, x, y);
		} else if (pressure == 0 && down) {
			down = false;
			hakios_touch_post(HAKIOS_TOUCH_UP, PEN_FINGER, last_x, last_y);
			say("epen: pen up at %u,%u\n", last_x * 1200 / 65535, last_y * 2000 / 65535);
		}
		delay_for_interval(poll, NSEC_PER_USEC);
	}
out:
	say("epen: stopping here (epen_steps=%u)\n", steps);
	thread_terminate(current_thread());
}

void
hakios_epen_init(void)
{
	uint32_t enabled = 0;
	thread_t thread;

	if (!PE_parse_boot_argn("epen", &enabled, sizeof(enabled)) || enabled == 0) {
		return;
	}
	if (kernel_thread_start(pen_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_set_thread_name(thread, "epen");
		thread_deallocate(thread);
	}
}
