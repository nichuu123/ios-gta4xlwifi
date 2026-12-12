/*
 * The speakers' amplifier of the Galaxy Tab S6 Lite: a Texas Instruments TAS2562, a smart amplifier whose I2S input is
 * ABOX's UAIF2 ("SPEAKER", "ABOX UAIF2 Playback" in the tablet's own sound device tree). Two addresses on hsi2c_3: 0x4c
 * takes the left slot, 0x4d the right one (`ti,left-channel`, `ti,right-channel`).
 *
 * The bus. hsi2c_3 has no driver here, so this talks to the chip directly: an open-drain I2C master in software, about
 * 100 kHz, on the pins the device tree gives that bus (exynos9611-gta4xl_sound.dtsi, `hsi2c3_bus`: gpm2-0 and gpm3-0,
 * function 3 for the controller; gpm2-0 is taken as the clock, gpm3-0 as the data, the order the tree lists them in).
 * gpm2/gpm3 are banks of the pin controller at
 * 0x11C20000 (exynos9610.dts: pinctrl_1), at 0x040 and 0x060 (pinctrl-exynos-arm64.c: EXYNOS9_PIN_BANK_EINTW
 * 0x040 "gpm2", 0x060 "gpm3"), one pin each — offsets of the controller, so the controller is what is mapped. (esp-209 and
 * esp-210 mapped from gpm2's base but kept those offsets, so every access landed a bank too far, on gpm4: the "answer" of
 * esp-210 was gpm4 reading low with nothing on it.) The chip's reset is gpg2-2 (0x139B0000 + 0x100, `spk_en`, active high).
 *
 * The registers. Book 0, page 0 only: the fields below are the ones Samsung's own tas2562.c writes for 48 kHz, 16 bits,
 * I2S, two channels (refs/kernel-gta4xl/sound/soc/codecs/tas2562: tas2562_set_bitwidth, _set_samplerate, _set_fmt,
 * _iv_slot_config, _load_init). The class-H and DSP registers of that driver are in other books and pages (book 0x64,
 * page 0xfd) and are its speaker protection; they are not touched here: this amp is left as the chip's own defaults
 * have it, and what comes out is what UAIF2 sends.
 *
 * Boot-arg tas2562=N: 1 finds the chip and reads a register (writes nothing); 2 sets both up as above and hands them to
 * ABOX (hakios_abox_set_amp): ABOX's UAIF2 start turns them on and its stop off. The samples are the tone of ABOX's
 * step 7 or what iOS writes.
 */
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/vm_param.h>
#include <pexpert/pexpert.h>
#include <sys/hakios.exynos_abox.h>
#include <sys/hakios.exynos_soc.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>
#include <sys/systm.h>
#include <vm/vm_kern.h>

#define PINCTRL_1_PA    0x11C20000u     /* pinctrl_1: gpm2-0 0x040, gpm3-0 0x060 */
#define BUS_SPAN        0x100           /* both banks, from the controller's base */
#define GPM2_OFF        0x040
#define GPM3_OFF        0x060
#define PINCTRL_4_PA    0x139B0000u     /* pinctrl_4: gpg2-2, the amplifiers' reset (`spk_en`) */
#define GPG2_OFF        0x100
#define RESET_PIN       2

#define BANK_CON        0x00
#define BANK_DAT        0x04
#define BANK_PUD        0x08
#define PUD_UP          3
#define FUNC_OUTPUT     1

#define TAS_LEFT        0x4c
#define TAS_RIGHT       0x4d
#define HALF_US         5               /* 5 us a half bit: 100 kHz */

/* book 0, page 0 */
#define R_SWRESET       0x01
#define R_POWER         0x02
#define R_MISC          0x04
#define R_TDM0          0x06
#define R_TDM1          0x07
#define R_TDM2          0x08
#define R_TDM4          0x0a
#define R_TDM5          0x0b
#define R_TDM6          0x0c
#define R_BOOSTSLOPE    0x35
#define R_CLKCFG        0x38
#define R_VBATFILTER    0x3b
#define R_CLASSHREL     0x3c

static vm_offset_t i2c_bank, reset_bank;
static uint32_t scl_off = GPM2_OFF;
static uint32_t sda_off = GPM3_OFF;
static bool chips_ready;

static inline uint32_t
rd(uint32_t off)
{
	return *(volatile uint32_t *)(i2c_bank + off);
}

static inline void
wr(uint32_t off, uint32_t v)
{
	*(volatile uint32_t *)(i2c_bank + off) = v;
}

static void
half_bit(void)
{
	delay_for_interval(HALF_US, NSEC_PER_USEC);
}

/* a pin an input with its pull-up: the line reads high unless something pulls it down */
static void
release(uint32_t bank, uint32_t pin)
{
	uint32_t shift = 4 * pin, pud = 2 * pin;

	wr(bank + BANK_CON, rd(bank + BANK_CON) & ~(0xfu << shift));
	wr(bank + BANK_PUD, (rd(bank + BANK_PUD) & ~(3u << pud)) | (PUD_UP << pud));
}

/* a pin an output, low */
static void
low(uint32_t bank, uint32_t pin)
{
	uint32_t shift = 4 * pin;

	wr(bank + BANK_DAT, rd(bank + BANK_DAT) & ~(1u << pin));
	wr(bank + BANK_CON, (rd(bank + BANK_CON) & ~(0xfu << shift)) | (1u << shift));
}

static bool
read_sda(void)
{
	return (rd(sda_off + BANK_DAT) >> 0) & 1;
}

static void
start(void)
{
	release(sda_off, 0);
	release(scl_off, 0);
	half_bit();
	low(sda_off, 0);
	half_bit();
	low(scl_off, 0);
	half_bit();
}

static void
stop(void)
{
	low(sda_off, 0);
	half_bit();
	release(scl_off, 0);
	half_bit();
	release(sda_off, 0);
	half_bit();
}

/* one byte out; true when the target acknowledged it */
static bool
write_byte(uint8_t byte)
{
	bool ack;

	for (int bit = 7; bit >= 0; bit--) {
		if (byte & (1u << bit)) {
			release(sda_off, 0);
		} else {
			low(sda_off, 0);
		}
		half_bit();
		release(scl_off, 0);
		half_bit();
		low(scl_off, 0);
	}
	release(sda_off, 0);
	half_bit();
	release(scl_off, 0);
	half_bit();
	ack = !read_sda();
	low(scl_off, 0);
	return ack;
}

static uint8_t
read_byte(bool ack)
{
	uint8_t byte = 0;

	release(sda_off, 0);
	for (int bit = 7; bit >= 0; bit--) {
		half_bit();
		release(scl_off, 0);
		half_bit();
		byte = (uint8_t)(byte << 1 | (read_sda() ? 1 : 0));
		low(scl_off, 0);
	}
	if (ack) {
		low(sda_off, 0);
	} else {
		release(sda_off, 0);
	}
	half_bit();
	release(scl_off, 0);
	half_bit();
	low(scl_off, 0);
	return byte;
}

static bool
i2c_write(uint8_t addr, uint8_t reg, uint8_t value)
{
	bool ok;

	start();
	ok = write_byte((uint8_t)(addr << 1 | 0)) && write_byte(reg) && write_byte(value);
	stop();
	return ok;
}

static bool
i2c_read(uint8_t addr, uint8_t reg, uint8_t *value)
{
	bool ok;

	start();
	ok = write_byte((uint8_t)(addr << 1 | 0)) && write_byte(reg);
	if (ok) {
		start();
		ok = write_byte((uint8_t)(addr << 1 | 1));
		if (ok) {
			*value = read_byte(false);
		}
	}
	stop();
	return ok;
}

/* a register written and read back; false when the bus did not answer or the value did not hold */
static bool
write_reg(uint8_t addr, uint8_t reg, uint8_t value, const char *what)
{
	uint8_t back = 0;

	if (!i2c_write(addr, reg, value)) {
		say("tas2562: 0x%02x: register 0x%02x (%s) did not acknowledge\n", addr, reg, what);
		return false;
	}
	if (!i2c_read(addr, reg, &back)) {
		say("tas2562: 0x%02x: register 0x%02x (%s) written 0x%02x, and it does not read back\n", addr, reg, what, value);
		return false;
	}
	say("tas2562: 0x%02x: %s (0x%02x) = 0x%02x, reads 0x%02x%s\n", addr, what, reg, value, back,
	    back == value ? "" : " (NOT what was written)");
	return back == value;
}

static void
reset_pin(bool asserted)
{
	uint32_t shift = 4 * RESET_PIN;
	uint32_t *dat = (uint32_t *)(reset_bank + BANK_DAT);
	uint32_t *con = (uint32_t *)(reset_bank + BANK_CON);

	if (asserted) {
		*dat = *dat & ~(1u << RESET_PIN);
	} else {
		*dat = *dat | (1u << RESET_PIN);
	}
	*con = (*con & ~(0xfu << shift)) | (FUNC_OUTPUT << shift);
}

/*
 * One chip as Samsung's driver has it for 48 kHz, 2 x 16 bits, I2S: soft reset, then the TDM window and slot, the rate,
 * the edge and the offset (I2S starts one bit clock after the frame), left shut down until ABOX starts the stream.
 */
static bool
configure(uint8_t addr, bool left)
{
	bool ok = true;

	reset_pin(true);
	delay_for_interval(2, NSEC_PER_MSEC);
	reset_pin(false);
	delay_for_interval(6, NSEC_PER_MSEC);
	/*
	 * The software reset is a write-only bit that clears itself (TAS2562 reg 0x01, bit 0): a chip that took it reads
	 * back 0x00. esp-213 failed the whole set-up on that readback and left both amplifiers shut down; only this one
	 * register is written without the read-back check.
	 */
	if (!i2c_write(addr, R_SWRESET, 0x01)) {
		say("tas2562: 0x%02x: the software reset was not acknowledged\n", addr);
		return false;
	}
	say("tas2562: 0x%02x: software reset written (the bit clears itself)\n", addr);
	delay_for_interval(10, NSEC_PER_MSEC);
	ok &= write_reg(addr, R_POWER, 0x02, "power control (shutdown while it is set up)");
	ok &= write_reg(addr, R_MISC, 0xcf, "misc configuration");
	ok &= write_reg(addr, R_TDM4, 0x13, "TDM configuration 4 (two channels)");
	ok &= write_reg(addr, R_CLKCFG, 0x0c, "clock configuration (BCLK to frame)");
	ok &= write_reg(addr, R_BOOSTSLOPE, 0x78, "boost slope");
	ok &= write_reg(addr, R_VBATFILTER, 0x38, "battery filter");
	ok &= write_reg(addr, R_CLASSHREL, 0x3c, "class-H release timer");
	ok &= write_reg(addr, R_TDM2, (uint8_t)(0x80 | (left ? 0x10 : 0x20)),
	    "TDM configuration 2 (16-bit words and slots, this chip's slot only)");
	ok &= write_reg(addr, R_TDM5, (uint8_t)(left ? 0x41 : 0x43), "TDM configuration 5 (slot)");
	ok &= write_reg(addr, R_TDM6, (uint8_t)(left ? 0x40 : 0x42), "TDM configuration 6 (slot)");
	ok &= write_reg(addr, R_TDM0, 0x08, "TDM configuration 0 (44.1/48 kHz)");
	ok &= write_reg(addr, R_TDM1, 0x02, "TDM configuration 1 (rising edge, I2S offset 1)");
	return ok;
}

/* ABOX's UAIF2 starts: both chips out of shutdown */
static int
tas_start(uint32_t rate, uint32_t slot_bits, uint32_t channels)
{
	if (rate != 48000 || slot_bits != 16 || channels != 2) {
		say("tas2562: %u Hz, %u bits, %u channels is not what these were set up for (48000, 16, 2)\n", rate, slot_bits,
		    channels);
		return 22;      /* EINVAL */
	}
	if (!chips_ready) {
		return 6;       /* ENXIO */
	}
	if (!i2c_write(TAS_LEFT, R_POWER, 0x00) || !i2c_write(TAS_RIGHT, R_POWER, 0x00)) {
		say("tas2562: start: an amplifier did not take the power state\n");
		return 5;       /* EIO */
	}
	say("tas2562: start: both amplifiers out of shutdown (power control 0x00)\n");
	return 0;
}

static void
tas_stop(void)
{
	(void)i2c_write(TAS_LEFT, R_POWER, 0x02);
	(void)i2c_write(TAS_RIGHT, R_POWER, 0x02);
	say("tas2562: stop: both amplifiers shut down (power control 0x02)\n");
}

static void
tas_status(const char *when)
{
	uint8_t l = 0, r = 0;

	if (!i2c_read(TAS_LEFT, R_POWER, &l) || !i2c_read(TAS_RIGHT, R_POWER, &r)) {
		say("tas2562: status %s: an amplifier does not answer\n", when);
		return;
	}
	say("tas2562: status %s: power control 0x4c %s, 0x4d %s\n", when, l == 0 ? "active (0x00)" : "not active",
	    r == 0 ? "active (0x00)" : "not active");
}

static const struct hakios_abox_amp tas_hook = {
	.name = "the two TAS2562 amplifiers (hsi2c_3, UAIF2)",
	.start = tas_start,
	.stop = tas_stop,
	.status = tas_status,
};

void
hakios_tas2562_init(void)
{
	uint32_t steps = 0;
	uint8_t id = 0;
	bool ok;

	if (!PE_parse_boot_argn("tas2562", &steps, sizeof(steps)) || steps == 0) {
		return;
	}
	i2c_bank = ml_io_map(PINCTRL_1_PA, BUS_SPAN);      /* the banks' offsets are the controller's, so map the controller */
	reset_bank = ml_io_map(PINCTRL_4_PA + GPG2_OFF, 0x40);
	if (i2c_bank == 0 || reset_bank == 0) {
		say("tas2562: the bus's or the reset's pins could not be mapped: the amplifiers are not used\n");
		return;
	}
	reset_pin(false);              /* gpg2-2 high: the amplifiers' reset (spk_en) let go */
	delay_for_interval(10, NSEC_PER_MSEC);
	say("tas2562: reset gpg2-2 driven %s, and it reads %s\n", "high",
	    (*(uint32_t *)(reset_bank + BANK_DAT) & (1u << RESET_PIN)) ? "high" : "low");
	/*
	 * The device tree names the two pins in the order the bus uses them (`hsi2c3_bus`: gpm2-0 then gpm3-0) and not which
	 * is the clock. Both orders were tried in esp-210 and esp-211; this is the first order alone, so that a boot that
	 * hangs says nothing about a probe it never runs twice (esp-212: no kernel log at all).
	 */
	scl_off = GPM2_OFF;
	sda_off = GPM3_OFF;
	release(scl_off, 0);
	release(sda_off, 0);
	half_bit();
	say("tas2562: gpm2-0 SCL %s, gpm3-0 SDA %s\n", (rd(scl_off + BANK_DAT) & 1) ? "high" : "LOW",
	    read_sda() ? "high" : "LOW");
	if (!i2c_read(TAS_LEFT, R_POWER, &id)) {
		say("tas2562: 0x%02x does not answer on hsi2c_3 with gpm2-0 SCL, gpm3-0 SDA\n", TAS_LEFT);
		return;
	}
	say("tas2562: 0x%02x answers with gpm2-0 SCL, gpm3-0 SDA; power control reads 0x%02x\n", TAS_LEFT, id);
	if (steps < 2) {
		return;
	}
	ok = configure(TAS_LEFT, true);
	ok &= configure(TAS_RIGHT, false);
	chips_ready = ok;
	if (!ok) {
		say("tas2562: the set-up did not hold on both amplifiers: not handed to ABOX\n");
		return;
	}
	say("tas2562: both set up for 48 kHz, 2 x 16 bits, I2S, shut down; handed to ABOX's UAIF2\n");
	hakios_abox_set_amp(&tas_hook);
}
