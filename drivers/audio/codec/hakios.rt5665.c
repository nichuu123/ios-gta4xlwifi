/*
 * The audio codec of the Galaxy Tab S6 Lite: a Realtek RT5665 on i2c_6, address 0x1b.
 *
 * Step 1 only: find it. This driver reads its identification registers and says what came back, and writes nothing
 * to the chip. Boot-arg rt5665=1. Until it answers, no other audio work on this board means anything: the ABox
 * (0x14A50000) plays into a codec whose I2C is not proven reachable.
 *
 * The bus. i2c_6 is the tablet's own device tree node (`&i2c_6`, i2c@13890000, compatible "samsung,s3c2440-i2c", SCL
 * gpp1-5, SDA gpp1-4, `&i2c_6 { rt5665@1b { ... } }` in exynos9611-gta4xlwifi_eur_open_00.dts). Its controller has a
 * register map of its own (the S3C2440 one), so this reads the two pins directly instead: an open-drain I2C master in
 * software, about 100 kHz, on the pins the device tree names.
 *
 * The pins are the TOP pin controller at 0x139B0000, bank gpp1 at +0x020 (Samsung's own bank table,
 * refs/kernel-gta4xl/drivers/pinctrl/samsung/pinctrl-exynos-arm64.c: `EXYNOS9_PIN_BANK_EINTG(bank_type_6, 6, 0x020,
 * "gpp1", 0x04, 0x08)`): CON at +0x00 with four bits a pin (0 input, 1 output, 2+ a peripheral), DAT at +0x04, PUD at
 * +0x08 (3 is pull-up). A high level is made by letting the pin be an input with its pull-up; only a low level is
 * driven, so two masters can never fight over the line.
 *
 * The codec's registers are 16 bits of address and 8 of data (Realtek's ALSA codec: rt5665_reg_read). Register 0x0000
 * is its device ID and 0x0001 its vendor ID; the numbers are printed as they come, because which revision this tablet
 * has is one of the things to find out.
 */
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>
#include <sys/hakios.exynos_soc.h>
#include <sys/hakios.log.h>
#include <sys/systm.h>
#include <sys/hakios.xnu.h>

#define GPP1_OFF        0x020
#define SDA_PIN         4
#define SCL_PIN         5
#define BANK_CON        0x00
#define BANK_DAT        0x04
#define BANK_PUD        0x08
#define PUD_UP          3

#define RT5665_ADDR     0x1b
#define HALF_US         5               /* 5 us a half bit: 100 kHz */

static vm_offset_t bank;

static inline uint32_t
rd(uint32_t off)
{
	return *(volatile uint32_t *)(bank + off);
}

static inline void
wr(uint32_t off, uint32_t v)
{
	*(volatile uint32_t *)(bank + off) = v;
}

static void
half_bit(void)
{
	delay_for_interval(HALF_US, NSEC_PER_USEC);
}

/* the pin an input with its pull-up: the line reads high unless something pulls it down */
static void
release(uint32_t pin)
{
	uint32_t shift = 4 * pin, pud = 2 * pin;

	wr(BANK_CON, (rd(BANK_CON) & ~(0xfu << shift)));
	wr(BANK_PUD, (rd(BANK_PUD) & ~(3u << pud)) | (PUD_UP << pud));
}

/* the pin an output, low */
static void
low(uint32_t pin)
{
	uint32_t shift = 4 * pin;

	wr(BANK_DAT, rd(BANK_DAT) & ~(1u << pin));
	wr(BANK_CON, (rd(BANK_CON) & ~(0xfu << shift)) | (1u << shift));
}

static bool
read_sda(void)
{
	return (rd(BANK_DAT) >> SDA_PIN) & 1;
}

static void
start(void)
{
	release(SDA_PIN);
	release(SCL_PIN);
	half_bit();
	low(SDA_PIN);
	half_bit();
	low(SCL_PIN);
	half_bit();
}

static void
stop(void)
{
	low(SDA_PIN);
	half_bit();
	release(SCL_PIN);
	half_bit();
	release(SDA_PIN);
	half_bit();
}

/* one byte out; true when the target acknowledged it */
static bool
write_byte(uint8_t byte)
{
	bool ack;

	for (int bit = 7; bit >= 0; bit--) {
		if (byte & (1u << bit)) {
			release(SDA_PIN);
		} else {
			low(SDA_PIN);
		}
		half_bit();
		release(SCL_PIN);
		half_bit();
		low(SCL_PIN);
	}
	release(SDA_PIN);               /* the ninth clock is the target's */
	half_bit();
	release(SCL_PIN);
	half_bit();
	ack = !read_sda();
	low(SCL_PIN);
	return ack;
}

static uint8_t
read_byte(bool ack)
{
	uint8_t byte = 0;

	release(SDA_PIN);
	for (int bit = 7; bit >= 0; bit--) {
		half_bit();
		release(SCL_PIN);
		half_bit();
		byte = (uint8_t)(byte << 1 | (read_sda() ? 1 : 0));
		low(SCL_PIN);
	}
	if (ack) {
		low(SDA_PIN);
	} else {
		release(SDA_PIN);
	}
	half_bit();
	release(SCL_PIN);
	half_bit();
	low(SCL_PIN);
	return byte;
}

/* the SMBus way: the register written, a repeated start, the data read */
static bool
rt5665_read(uint16_t reg, uint8_t *value)
{
	bool ok;

	start();
	ok = write_byte((uint8_t)(RT5665_ADDR << 1 | 0)) && write_byte((uint8_t)(reg >> 8)) &&
	    write_byte((uint8_t)(reg & 0xff));
	if (ok) {
		start();
		ok = write_byte((uint8_t)(RT5665_ADDR << 1 | 1));
		if (ok) {
			*value = read_byte(false);
		}
	}
	stop();
	return ok;
}

void
hakios_rt5665_init(void)
{
	uint32_t enabled = 0;
	uint8_t id = 0, vendor = 0, extra = 0;
	bool sda, scl;

	if (!PE_parse_boot_argn("rt5665", &enabled, sizeof(enabled)) || enabled == 0) {
		return;
	}
	bank = ml_io_map(EXYNOS_PINCTRL_TOP_PA + GPP1_OFF, 0x1000);
	if (!bank) {
		say("rt5665: the gpp1 bank could not be mapped: the codec is not looked for\n");
		return;
	}
	release(SDA_PIN);
	release(SCL_PIN);
	half_bit();
	sda = read_sda();
	scl = (rd(BANK_DAT) >> SCL_PIN) & 1;
	say("rt5665: gpp1 CON %06x DAT %06x PUD %06x: SDA %s, SCL %s (both high is an idle bus; a low one is held by "
	    "something)\n", rd(BANK_CON), rd(BANK_DAT), rd(BANK_PUD), sda ? "high" : "LOW", scl ? "high" : "LOW");
	if (!sda || !scl) {
		say("rt5665: the bus is held low, so nothing can be read from the codec; nothing was written\n");
		return;
	}
	if (rt5665_read(0x0000, &id) && rt5665_read(0x0001, &vendor)) {
		say("rt5665: the codec at i2c_6 0x%02x answers: device ID 0x%02x, vendor ID 0x%02x\n", RT5665_ADDR, id, vendor);
		if (rt5665_read(0x00fd, &extra)) {
			say("rt5665: its first revision register (0x%02x) reads 0x%02x\n", 0xfd, extra);
		}
	} else {
		say("rt5665: nothing acknowledged at i2c_6 0x%02x; its supply or its reset is the next thing to check\n",
		    RT5665_ADDR);
	}
}
