/*
 * The Exynos 9810's always-on power processor (APM), asked through its ACPM firmware: the S2MPS18 PMIC's registers
 * (over SPEEDY, which the APM owns) and the clocks' DVFS rates. For the Galaxy S9's drivers (the GPU's supply:
 * drivers/gpu/mali/hakios.mali.c; the touch screen's: hakios.s6sy761.c; ABOX's rate); sys/hakios.exynos_acpm.h says how to
 * call it.
 *
 * The boot loader has started the APM with its firmware; nothing is to be done first (Linux's driver maps the two
 * regions, reads the firmware's table and masks the interrupts it polls, nothing more). The AP and the APM share:
 *   the mailbox   0x14100000: INTGR0 0x08 rings the APM (bit 16 + channel), INTCR1 0x20 clears and INTSR1 0x28 shows
 *                 its answer pending for us (bit = channel); INTMR1 0x24 masks that interrupt
 *   the SRAM      0x02039000, 0x30000 bytes, of which the first three pages (below +0x3000) fault when touched: only
 *                 what lies above is mapped, and an offset below it in a table is refused. At +0x7F00 the firmware's
 *                 "initdata" -- +0x08 where the channel table is, +0x0C how many, +0x18 how many are the AP's, +0x60
 *                 two strings, its version and build time -- and every place in it an offset from the SRAM's start.
 *                 Every access 32 bits wide (the S9+ port: anything narrower is a bus error)
 *   a channel     0x48 bytes: +0x00 its id (the low byte; the rest is not ours), +0x08 its owner, +0x0C its type,
 *                 +0x10/+0x14/+0x18 where the index the APM reads at, the index we write at and the queue of our
 *                 requests are (the firmware's "rx": what it receives); +0x28/+0x2C/+0x30 the same for its answers (it
 *                 writes at +0x2C's, we read at +0x28's); +0x34 the queue's length, +0x38 its elements' size (16 or
 *                 more: four words are used), +0x44 whether the AP polls it. The two queues the wrong way round is
 *                 the one mistake the S9+ port warns of: the requests land in the answers' queue, it fills after four,
 *                 and the APM answers nothing more until the next restart
 * A request on a QUEUE (a length of 2 or more): any answer still in our queue first taken out of the way (all of them:
 * one request at a time, under the lock, so none of them is awaited -- left there, they fill the queue, and a full
 * answer queue stops the APM for the rest of the boot); four words written into the request queue at our index, the
 * index moved on, the doorbell rung; bits 21-16 of the first word a number of ours (1 to 63) that its answer carries
 * back, found between the APM's answer index and ours, copied out, and the queue emptied. 600 ms for an answer, three
 * sends (the PMIC is on a slow bus behind the APM; the S9+ port's tool waits 500 ms and has never needed more).
 * A request on a single-slot BUFFER (a length of 0 or 1, the firmware's type 2): the four words written at the request
 * queue's base, the doorbell rung, INTSR1's bit waited for (1 s), the answer read at the answer queue's base and the bit
 * cleared.
 *   the PMIC (channel 2)   word 0 = type << 8 | register (type: the S2MPS18's block, 0 top, 1 PMIC, 2 RTC -- what its
 *                          driver calls the i2c address), word 1 = function (0 read, 1 write, 2 update) | value << 8 |
 *                          mask << 16; the answer's word 1: the value [15:8], the status [31:24] (0 good, else SPEEDY
 *                          failed)
 *   DVFS (channel 0)       word 0 = the domain's index, word 1 = kHz, word 2 = 0 set, 1 get; a get's answer in word 1.
 *                          Channel 0 because that is where Samsung's kernel sends them: its acpm_dvfs client takes its
 *                          channel from the clock node's "acpm-ipc-channel", which the S9's device tree does not have,
 *                          and keeps 0. (The S9+ port's tool asks on 5, the acpm_dvfs node's -- the channel the APM
 *                          announces MIF changes on -- and finds its requests refused.) Not used for the GPU any more.
 * Sources: the phone's device tree (acpm_ipc, the mailbox, the SRAM, s2mps18mfd's acpm-ipc-channel 2) and Linux's
 * drivers/soc/samsung/acpm (acpm_ipc.c, acpm_mfd.c) and cal-if (acpm_dvfs.c, cal-if.c) of the S9's kernel; the mainline
 * Linux port to the S9+ (github.com/SheroAbi/galaxy-s9plus-mainline-linux: src/soc/s9p-acpm.c and extras/debug-tools'
 * s9p-acpm, what was measured on that phone: the faulting pages, 32-bit accesses, the queues' direction, the stale
 * answers, the timeout). All GPL: read for these facts, not one line copied.
 */
#include <pexpert/pexpert.h>
#include <kern/clock.h>
#include <kern/locks.h>
#include <libkern/libkern.h>
#include <mach/mach_time.h>
#include <mach/mach_types.h>
#include <sys/errno.h>
#include <sys/hakios.exynos_acpm.h>
#include <sys/hakios.exynos_soc.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>
#include <kern/thread.h>
#include <stdarg.h>
#include <sys/systm.h>
#include "hakios.exynos_cpufreq_ceiling.h"	/* (the M3s' rule above 1794000: cpufreq_big= too) */

#define MBOX_PA         EXYNOS_APM_MBOX_PA
#define MBOX_INTGR0     0x08
#define MBOX_INTCR1     0x20
#define MBOX_INTMR1     0x24
#define MBOX_INTSR1     0x28
#define SRAM_PA         EXYNOS_APM_SRAM_PA
#define SRAM_SIZE       EXYNOS_ACPM_SRAM_SIZE
#define SRAM_FIRST      EXYNOS_ACPM_SRAM_FIRST          /* below: pages that fault; not mapped, never read */
#define INITDATA        EXYNOS_ACPM_INITDATA

#define ID_CHANNELS     0x08
#define ID_NCHANNELS    0x0C
#define ID_AP_MAX       0x18
#define ID_BUILD        0x6C            /* three words more before build_info than the BSP's header has (0x007f0000 0x10 0x40), then "92dbdb1" */

#define CH_SIZE         0x48
#define CH_ID           0x00
#define CH_OWNER        0x08
#define CH_TYPE         0x0C
#define CH_IN_REAR      0x10    /* our requests: where the APM reads */
#define CH_IN_FRONT     0x14    /* ... where we write */
#define CH_IN_BASE      0x18
#define CH_OUT_REAR     0x28    /* its answers: where we read */
#define CH_OUT_FRONT    0x2C    /* ... where it writes */
#define CH_OUT_BASE     0x30
#define CH_QLEN         0x34
#define CH_ELEM         0x38
#define CH_MBOX         0x40    /* this channel's mailbox: the APM's shards each have one (framework.h channel_info.mbox_addr) */
#define CH_AP_POLL      0x44

#define SEQ_SHIFT       16
#define SEQ_MASK        (0x3Fu << SEQ_SHIFT)
#define ROOM_US         20000   /* for a place in the request queue */
#define ANSWER_US       600000  /* for an answer, each send */
#define SENDS           3
#define BUFFER_US       1000000 /* for a buffer channel's answer */
#define POLL_US         50
#define CHANNELS_MOST   16

static vm_offset_t mbox, sram;          /* sram: SRAM_PA + SRAM_FIRST */
static struct channel {
	bool usable, buffer;
	uint32_t in_rear, in_front, in_base, out_rear, out_front, out_base, len, elem;
	uint32_t mbox;          /* this channel's own mailbox (0: the fixed one above) */
	uint32_t seq;
} channels[CHANNELS_MOST];
/*
 * One lock for everything here: a request, and the first call's setup, which the touch screen's, ABOX's and Mali's threads
 * may make at the same moment (each calls hakios_acpm_init() from its own thread): the second waits for the first's
 * answer instead of taking an unfinished one (acpm_tried set, acpm_ready not yet) for "no ACPM".
 */
static LCK_GRP_DECLARE(acpm_lock_group, "hakios-acpm");
static LCK_MTX_DECLARE(acpm_lock, &acpm_lock_group);
static bool acpm_ready, acpm_tried;
static uint32_t dvfs_id = HAKIOS_ACPM_CH_DVFS;  /* where the DVFS requests go (see acpm_setup) */
static uint32_t acpm_unmask = 1;        /* acpm_unmask=0: leave the mailbox's masks as the boot left them */
static uint32_t acpm_gates = 1;         /* acpm_gates=0: do not open the APM's clock gates (see acpm_setup) */
/*
 * Off by default: esp-194 showed the APM's peritimer already counting (TCON 0x10051, TCNTO 0xffff, TCNTB 0xad8c), and
 * the vendor's write zeroed TCNTB and dropped TCON's start bit, so the timer is not the reason the shards are silent and
 * touching it only changes state the firmware owns.
 */
static uint32_t acpm_timer;             /* acpm_timer=1: write peritimer-cnt to the APM's timer as the vendor does */
static uint32_t acpm_probe_mbox2;       /* acpm_probe_mbox2=1: print the block at 0x11901000 */
#define EXYNOS_CMU_APM_PA       0x11800000u
#define EXYNOS_APM_TIMER_PA     0x11820000u
static bool timeout_said[CHANNELS_MOST];        /* a channel's first timeout is said with the queue's state, once */

/* a moment `us` microseconds from now, by the clock: a loop bounded by it ends on time, however long delay() takes */
static uint64_t
deadline_us(uint64_t us)
{
	uint64_t interval;

	nanoseconds_to_absolutetime(us * NSEC_PER_USEC, &interval);
	return mach_absolute_time() + interval;
}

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

/* an offset into the SRAM that may be touched: above the faulting pages, inside, 32-bit aligned */
static inline bool
sram_ok(uint32_t off, uint32_t bytes)
{
	return off >= SRAM_FIRST && off <= SRAM_SIZE && bytes <= SRAM_SIZE - off && (off & 3) == 0;
}

static inline uint32_t
srd(uint32_t off)
{
	return rd(sram, off - SRAM_FIRST);
}

static inline void
swr(uint32_t off, uint32_t v)
{
	wr(sram, off - SRAM_FIRST, v);
}

static bool
printable(uint32_t off, uint32_t len)
{
	for (uint32_t i = 0; i < len; i++) {
		uint8_t c = (uint8_t)(srd((off + i) & ~3u) >> (8 * ((off + i) & 3)));

		if (c == 0) {
			return i > 0;
		}
		if (c < 0x20 || c > 0x7e) {
			return false;
		}
	}
	return true;
}

static void
copy_string(uint32_t off, char *out, uint32_t len)
{
	uint32_t i;

	for (i = 0; i + 1 < len; i++) {
		char c = (char)(srd((off + i) & ~3u) >> (8 * ((off + i) & 3)));

		if (c == 0) {
			break;
		}
		out[i] = c;
	}
	out[i] = 0;
}

/* every answer in a queue channel's answer queue taken out (none is awaited), and its interrupt cleared */
/*
 * The mailbox a channel is rung on. The value in the table is a physical address (the APM's shards each have one),
 * so it is used only when it looks like that part of the address space; anything else falls back to the fixed mailbox.
 */
static inline vm_offset_t
ch_mbox(const struct channel *c)
{
	return c->mbox >= 0x10000000u && c->mbox < 0x20000000u ? c->mbox : mbox;
}

static void
drain(struct channel *c, uint32_t id)
{
	uint32_t front = srd(c->out_front);

	if (front < c->len && srd(c->out_rear) != front) {
		swr(c->out_rear, front);
	}
	wr(ch_mbox(c), MBOX_INTCR1, 1u << id);
}

static bool
acpm_setup(int (*say)(const char *, ...))
{
	uint32_t table, count, ap_max;
	char version[26], built[26];

	/*
	 * The APM's own clock gates, from Samsung's cal-if tables for this SoC (drivers/soc/samsung/cal-if/exynos9610,
	 * cmucal-sfr.c and cmucal-qch.c): the CMU_APM block is at 0x11800000, and inside it QCH_CON_APM_CMU_APM_QCH is
	 * +0x302c, QCH_CON_INTMEM_QCH (the ACPM's SRAM) +0x3038, QCH_CON_MAILBOX_AP2CP_QCH (the AP-to-APM mailbox) +0x3058
	 * and QCH_CON_MAILBOX_APM2AP_QCH (the answers' way back) +0x306c. Bit 0 of each is its enable, bit 1 its clock
	 * request. Without them the mailbox block reads all zero and a doorbell written to it lands nowhere -- which is
	 * what every boot so far showed, while the PMIC's channel still answered because that shard polls the SRAM.
	 */
	if (acpm_gates) {
		static const struct { uint32_t off, bits; const char *name; } gates[] = {
			{ 0x302c, 1, "APM_CMU_APM_QCH" }, { 0x3038, 1, "INTMEM_QCH" },
			{ 0x3058, 3, "MAILBOX_AP2CP_QCH" }, { 0x306c, 3, "MAILBOX_APM2AP_QCH" },
		};
		vm_offset_t cmu_apm = ml_io_map(EXYNOS_CMU_APM_PA, 0x8000);

		if (cmu_apm == 0) {
			say("acpm: cannot map the APM's clock controller (%#x)\n", EXYNOS_CMU_APM_PA);
		} else {
			for (uint32_t g = 0; g < sizeof(gates) / sizeof(gates[0]); g++) {
				uint32_t before = rd(cmu_apm, gates[g].off);

				wr(cmu_apm, gates[g].off, before | gates[g].bits);
				say("acpm: gate %s at %#x: %#x -> %#x\n", gates[g].name, EXYNOS_CMU_APM_PA + gates[g].off,
				    before, rd(cmu_apm, gates[g].off));
			}
		}
	}
	/*
	 * The APM's own peritimer, at 0x11820000 ("timer_apm" in the device tree, TCVR at +0x08). The vendor's acpm probe
	 * ends with exynos_acpm_timer_clear(): it writes "peritimer-cnt" (0xffff here) to that register. A firmware whose
	 * shard tasks are woken by that timer would run nothing but a busy-polling shard if the timer never counts -- which
	 * is exactly the state this port has been in: the PMIC's shard answers, every interrupt-driven one does not.
	 */
	if (acpm_timer) {
		vm_offset_t apm_timer = ml_io_map(EXYNOS_APM_TIMER_PA, 0x1000);

		if (apm_timer == 0) {
			say("acpm: cannot map the APM's timer (%#x)\n", EXYNOS_APM_TIMER_PA);
		} else {
			say("acpm: timer: TCON %#x, TCNTO %#x, TCNTB %#x, TCVR %#x before\n", rd(apm_timer, 0x00),
			    rd(apm_timer, 0x04), rd(apm_timer, 0x08), rd(apm_timer, 0x0c));
			wr(apm_timer, 0x08, 0xffff);        /* peritimer-cnt, as exynos_acpm_timer_clear() writes it */
			__builtin_arm_dsb(0xf);
			say("acpm: timer: TCON %#x, TCNTO %#x, TCNTB %#x, TCVR %#x after\n", rd(apm_timer, 0x00),
			    rd(apm_timer, 0x04), rd(apm_timer, 0x08), rd(apm_timer, 0x0c));
		}
	}
	/*
	 * A second, 4K-aligned mailbox block: the device tree's acpm_ipc node starts at 0x11900000, and the AP2CP_S gate in
	 * that same CMU block is a separate instance. Print the first words of 0x11901000 so a later boot knows whether it
	 * is a register block at all.
	 */
	if (acpm_probe_mbox2) {
		vm_offset_t m2 = ml_io_map(MBOX_PA + 0x1000, 0x1000);

		if (m2 != 0) {
			say("acpm: %#x: %#x %#x %#x %#x / %#x %#x %#x %#x\n", MBOX_PA + 0x1000, rd(m2, 0x00),
			    rd(m2, 0x04), rd(m2, 0x08), rd(m2, 0x0c), rd(m2, 0x10), rd(m2, 0x14), rd(m2, 0x18),
			    rd(m2, 0x20));
		}
	}
	mbox = ml_io_map(MBOX_PA, 0x1000);
	sram = ml_io_map(SRAM_PA + SRAM_FIRST, SRAM_SIZE - SRAM_FIRST);
	if (mbox == 0 || sram == 0) {
		say("acpm: cannot map the mailbox (%#lx) or the APM's SRAM (%#lx)\n", MBOX_PA, SRAM_PA + SRAM_FIRST);
		return false;
	}
	if (!printable(INITDATA + ID_BUILD, 25)) {
		say("acpm: no firmware's table at SRAM +%#x (its version string is not text): not used\n", INITDATA);
		for (uint32_t o = 0; o < 0x80; o += 0x20) {
			say("acpm: SRAM +%#x: %08x %08x %08x %08x %08x %08x %08x %08x\n", INITDATA + o, srd(INITDATA + o),
			    srd(INITDATA + o + 4), srd(INITDATA + o + 8), srd(INITDATA + o + 12), srd(INITDATA + o + 16),
			    srd(INITDATA + o + 20), srd(INITDATA + o + 24), srd(INITDATA + o + 28));
		}
		return false;
	}
	copy_string(INITDATA + ID_BUILD, version, sizeof(version));
	copy_string(INITDATA + ID_BUILD + 25, built, sizeof(built));
	table = srd(INITDATA + ID_CHANNELS);
	count = srd(INITDATA + ID_NCHANNELS);
	ap_max = srd(INITDATA + ID_AP_MAX);
	say("acpm: firmware \"%s\" built \"%s\"; %u channels at SRAM +%#x, %u the AP's; mailbox INTMR1 %#x, INTSR1 %#x\n",
	    version, built, count, table, ap_max, rd(mbox, MBOX_INTMR1), rd(mbox, MBOX_INTSR1));
	if (ap_max > count || count > 64 || !sram_ok(table, count * CH_SIZE)) {
		say("acpm: the table is not where it may be read (above SRAM +%#x, inside): not used\n", SRAM_FIRST);
		return false;
	}
	for (uint32_t i = 0; i < ap_max; i++) {
		uint32_t at = table + i * CH_SIZE, id = srd(at + CH_ID) & 0xff;
		struct channel *c;
		struct channel n = { 0 };

		n.in_rear = srd(at + CH_IN_REAR);
		n.in_front = srd(at + CH_IN_FRONT);
		n.in_base = srd(at + CH_IN_BASE);
		n.out_rear = srd(at + CH_OUT_REAR);
		n.out_front = srd(at + CH_OUT_FRONT);
		n.out_base = srd(at + CH_OUT_BASE);
		n.len = srd(at + CH_QLEN);
		n.elem = srd(at + CH_ELEM);
		n.mbox = srd(at + CH_MBOX);
		n.buffer = n.len <= 1;
		say("acpm: channel %u: owner %u, type %u, %s of %u x %u bytes, %s; requests at +%#x, answers at +%#x, mailbox %#x\n", id,
		    srd(at + CH_OWNER), srd(at + CH_TYPE), n.buffer ? "a single-slot buffer" : "a queue", n.len, n.elem,
		    srd(at + CH_AP_POLL) ? "polled" : "by interrupt", n.in_base, n.out_base, n.mbox);
		if (id >= CHANNELS_MOST) {
			continue;
		}
		if (n.buffer) {
			n.usable = sram_ok(n.in_base, 16) && sram_ok(n.out_base, 16);
		} else {
			n.usable = n.len <= 64 && n.elem >= 16 && n.elem <= 256 && sram_ok(n.in_rear, 4) &&
			    sram_ok(n.in_front, 4) && sram_ok(n.out_rear, 4) && sram_ok(n.out_front, 4) &&
			    sram_ok(n.in_base, n.len * n.elem) && sram_ok(n.out_base, n.len * n.elem);
		}
		if (!n.usable) {
			say("acpm: channel %u: a place in it is outside what may be read: not used\n", id);
			continue;
		}
		c = &channels[id];
		*c = n;
		if (!c->buffer) {
			drain(c, id);   /* answers nobody read (a kernel before this one, or none): out of the way */
		}
	}
	/*
	 * DVFS requests go on channel 0, the clock-controller node's channel. Samsung's cal-if gives acpm_dvfs that
	 * node (cal-if.c exynos_cal_set_device -> exynos_acpm_set_device): acpm_dvfs_init asks it for its channel and
	 * exynos_acpm_set_rate sends {domain, kHz, FREQ_REQ, 0} there. The acpm_dvfs node's own channel (5 on the
	 * 9610/9611) is only the probe-side MIF notice channel (acpm_noti_mif): a single-slot TYPE_BUFFER the APM
	 * posts into, which never answers a request (166b/166c: INTSR1 0, answer slot all zero). The GPU driver's
	 * clock thread sends on 0 for the same reason (hakios.a51gpu.c ACPM_DVFS_CHANNEL).
	 */
	dvfs_id = HAKIOS_ACPM_CH_DVFS;
	/*
	 * The mailbox as the boot left it, and both masks cleared: INTMR0 is the AP-to-APM direction's mask. Only channel
	 * 2 was ever read by the firmware, and a channel whose APM-side interrupt is masked would look exactly like that
	 * (its shard waits for the interrupt instead of polling). Nothing in Samsung's driver writes INTMR0, but nothing
	 * in it needs to: the bootloader leaves what its own kernel expects.
	 */
	say("acpm: mailbox 0x00..0x3c: %08x %08x %08x %08x %08x %08x %08x %08x / %08x %08x %08x %08x %08x %08x %08x %08x\n",
	    rd(mbox, 0x00), rd(mbox, 0x04), rd(mbox, 0x08), rd(mbox, 0x0C), rd(mbox, 0x10), rd(mbox, 0x14),
	    rd(mbox, 0x18), rd(mbox, 0x1C), rd(mbox, 0x20), rd(mbox, 0x24), rd(mbox, 0x28), rd(mbox, 0x2C),
	    rd(mbox, 0x30), rd(mbox, 0x34), rd(mbox, 0x38), rd(mbox, 0x3C));
	if (acpm_unmask) {
		wr(mbox, 0x10, 0);
		wr(mbox, MBOX_INTMR1, 0);
		say("acpm: the masks cleared: INTMR0 %#x INTMR1 %#x\n", rd(mbox, 0x10), rd(mbox, MBOX_INTMR1));
	}
	say("acpm: the PMIC's channel %s, DVFS's %u %s\n", channels[HAKIOS_ACPM_CH_PMIC].usable ? "usable" : "NOT usable",
	    dvfs_id, channels[dvfs_id].usable ? "usable" : "NOT usable");
	return channels[HAKIOS_ACPM_CH_PMIC].usable || channels[dvfs_id].usable;
}

bool
hakios_acpm_init(int (*say)(const char *, ...))
{
	bool ready;

	if (!HAKIOS_SOC_HAS(APM_MBOX_PA)) {
		return false;
	}
	lck_mtx_lock(&acpm_lock);
	if (!acpm_tried) {
		acpm_tried = true;
		acpm_ready = acpm_setup(say);
	}
	ready = acpm_ready;
	lck_mtx_unlock(&acpm_lock);
	return ready;
}

/* the answer with our number, if it has come: copied out, and the answer queue emptied */
static bool
take_answer(struct channel *c, uint32_t id, uint32_t seq, uint32_t cmd[4])
{
	uint32_t rear = srd(c->out_rear), front = srd(c->out_front);
	bool found = false;

	if (rear >= c->len || front >= c->len ||
	    (rear == front && !(rd(ch_mbox(c), MBOX_INTSR1) & (1u << id)))) {
		return false;
	}
	for (uint32_t i = rear; i != front; i = (i + 1) % c->len) {
		uint32_t slot = c->out_base + i * c->elem;

		if (((srd(slot) & SEQ_MASK) >> SEQ_SHIFT) == seq) {
			for (uint32_t w = 0; w < 4; w++) {
				cmd[w] = srd(slot + 4 * w);
			}
			found = true;
		}
	}
	drain(c, id);
	return found;
}

static int
request_queue(struct channel *c, uint32_t id, uint32_t cmd[4])
{
	uint32_t sent[4], front, next;
	uint64_t deadline;

	for (uint32_t w = 0; w < 4; w++) {
		sent[w] = cmd[w];
	}
	for (int send = 0; send < SENDS; send++) {
		drain(c, id);                   /* never into a queue with stale answers in it */
		front = srd(c->in_front);
		if (front >= c->len) {
			return EIO;
		}
		next = (front + 1) % c->len;
		for (deadline = deadline_us(ROOM_US); srd(c->in_rear) == next && mach_absolute_time() < deadline;) {
			delay(POLL_US);         /* the queue is full: the APM has not read our last requests yet */
		}
		if (srd(c->in_rear) == next) {
			continue;
		}
		c->seq = c->seq % 63 + 1;
		sent[0] = (sent[0] & ~SEQ_MASK) | c->seq << SEQ_SHIFT;
		for (uint32_t w = 0; w < 4; w++) {
			swr(c->in_base + front * c->elem + 4 * w, sent[w]);
		}
		__builtin_arm_dsb(0xf);         /* DSB SY: the words before the index, the index before the doorbell */
		swr(c->in_front, next);
		__builtin_arm_dsb(0xf);
		wr(ch_mbox(c), MBOX_INTGR0, 1u << (16 + id));
		for (deadline = deadline_us(ANSWER_US); mach_absolute_time() < deadline;) {
			if (take_answer(c, id, c->seq, cmd)) {
				return 0;
			}
			delay(POLL_US);
		}
		if (take_answer(c, id, c->seq, cmd)) {
			return 0;
		}
	}
	/*
	 * No answer, three sends long (10 December 2026, the tablet: DVFS get and set both ended here, error 60). The
	 * queue's two indices say which half is missing: if the APM's in_rear has not moved, it never read the request
	 * (the doorbell or the wake-up is wrong); if it has moved and its out_front has not, it read it and made no answer
	 * (the request's own words are wrong for this firmware). Said once a channel, with the words we sent.
	 */
	if (id < CHANNELS_MOST && !timeout_said[id]) {
		timeout_said[id] = true;
		printf("acpm: channel %u: no answer in %u us to %08x %08x %08x %08x; its in %u..%u, its out %u..%u, INTSR1 %#x INTMR1 %#x\n",
		    id, (uint32_t)(SENDS * ANSWER_US), cmd[0], cmd[1], cmd[2], cmd[3], srd(c->in_rear), srd(c->in_front),
		    srd(c->out_rear), srd(c->out_front), rd(ch_mbox(c), MBOX_INTSR1), rd(ch_mbox(c), MBOX_INTMR1));
	}
	return ETIMEDOUT;
}

static int
request_buffer(struct channel *c, uint32_t id, uint32_t cmd[4])
{
	uint64_t deadline;

	c->seq = c->seq % 63 + 1;
	cmd[0] = (cmd[0] & ~SEQ_MASK) | c->seq << SEQ_SHIFT;
	wr(ch_mbox(c), MBOX_INTCR1, 1u << id);
	for (uint32_t w = 0; w < 4; w++) {
		swr(c->in_base + 4 * w, cmd[w]);
	}
	__builtin_arm_dsb(0xf);
	wr(ch_mbox(c), MBOX_INTGR0, 1u << (16 + id));
	for (deadline = deadline_us(BUFFER_US); !(rd(ch_mbox(c), MBOX_INTSR1) & (1u << id));) {
		if (mach_absolute_time() >= deadline) {
			/*
			 * No interrupt bit. The answer slot still says whether the APM took the request: an answer there
			 * with our number and no INTSR1 bit is a doorbell that did not reach the AP, or an interrupt
			 * that is not routed (INTMR1); an untouched slot is a request the APM never read.
			 */
			if (id < CHANNELS_MOST && !timeout_said[id]) {
				timeout_said[id] = true;
				printf("acpm: channel %u (buffer): no answer in %u us to %08x %08x %08x %08x; INTSR1 %#x INTMR1 "
				    "%#x, the slot now %08x %08x %08x %08x\n", id, BUFFER_US, cmd[0], cmd[1], cmd[2], cmd[3],
				    rd(ch_mbox(c), MBOX_INTSR1), rd(ch_mbox(c), MBOX_INTMR1), srd(c->out_base), srd(c->out_base + 4),
				    srd(c->out_base + 8), srd(c->out_base + 12));
			}
			return ETIMEDOUT;
		}
		delay(POLL_US);
	}
	for (uint32_t w = 0; w < 4; w++) {
		cmd[w] = srd(c->out_base + 4 * w);
	}
	wr(ch_mbox(c), MBOX_INTCR1, 1u << id);
	return 0;
}

int
hakios_acpm_request(uint32_t id, uint32_t cmd[4])
{
	int error;

	if (!acpm_ready || id >= CHANNELS_MOST || !channels[id].usable) {
		return ENXIO;
	}
	lck_mtx_lock(&acpm_lock);
	error = channels[id].buffer ? request_buffer(&channels[id], id, cmd) : request_queue(&channels[id], id, cmd);
	lck_mtx_unlock(&acpm_lock);
	return error;
}

int
hakios_acpm_pmic_read(uint32_t type, uint32_t reg, uint8_t *value)
{
	uint32_t cmd[4] = { (type & 0xf) << 8 | (reg & 0xff), 0, 0, 0 };
	int error = hakios_acpm_request(HAKIOS_ACPM_CH_PMIC, cmd);

	if (error == 0 && (cmd[1] >> 24) != 0) {
		error = EIO;
	}
	if (error == 0) {
		*value = (uint8_t)(cmd[1] >> 8);
	}
	return error;
}

int
hakios_acpm_pmic_write(uint32_t type, uint32_t reg, uint8_t value)
{
	uint32_t cmd[4] = { (type & 0xf) << 8 | (reg & 0xff), 1u | (uint32_t)value << 8, 0, 0 };
	int error = hakios_acpm_request(HAKIOS_ACPM_CH_PMIC, cmd);

	return error == 0 && (cmd[1] >> 24) != 0 ? EIO : error;
}

int
hakios_acpm_pmic_update(uint32_t type, uint32_t reg, uint8_t value, uint8_t mask)
{
	uint32_t cmd[4] = { (type & 0xf) << 8 | (reg & 0xff), 2u | (uint32_t)value << 8 | (uint32_t)mask << 16, 0, 0 };
	int error = hakios_acpm_request(HAKIOS_ACPM_CH_PMIC, cmd);

	return error == 0 && (cmd[1] >> 24) != 0 ? EIO : error;
}

int
hakios_acpm_dvfs_get(uint32_t index, uint32_t *khz)
{
	uint32_t cmd[4] = { index, 0, 1, 0 };
	int error = hakios_acpm_request(dvfs_id, cmd);

	if (error == 0) {
		*khz = cmd[1];
	}
	return error;
}

int
hakios_acpm_dvfs_set(uint32_t index, uint32_t khz)
{
	uint32_t cmd[4] = { index, khz, 0, 0 };

	return hakios_acpm_request(dvfs_id, cmd);
}

/*
 * A DVFS domain's levels as the APM holds them, read only: its rate and voltage per level, the fastest first. Samsung's
 * kernel reads the same "fvmap" once at start (cal-if/fvmap.c fvmap_copy_from_sram, from acpm/acpm.c plugins_init) and
 * only reads it: the voltages in it are the ones the APM itself applies with each rate (ASV already applied by the boot;
 * Linux adds a margin to them only when its command line asks). A DVFS request names a rate, never a voltage.
 *   initdata +0x00   where the APM's plugins are (an offset into the SRAM), +0x04 how many (acpm_framework, framework.h)
 *   a plugin         0x30 bytes (struct plugin, fw_header/common.h, as the 32-bit APM lays it out): +0x04 its base (bit 0
 *                    a flag), +0x20 attached (a byte), +0x24 its size, +0x28 stays attached (a byte), +0x2C its name
 *   the DVFS plugin  the one whose name has "dvfs" in it; its map at base + the acpm node's fvmap_offset (0x6700 in the
 *                    phone's device tree) when the boot left it attached, at base + size when Linux loads it itself
 *   the map          a 24-byte header per domain, in the order of the DVFS indexes (struct fvmap_header, fvmap.h): +0x01
 *                    how many levels, +0x14 (16 bits) where they are from the map's start; a level is two words, the
 *                    rate (kHz) and the voltage (uV)
 * Returns how many levels it read into khz[] and uv[] (at most `most`), 0 when the map is not found or does not look
 * like one (each step said with `say`).
 */
#define ID_PLUGINS      0x00
#define ID_NPLUGINS     0x04
#define PL_SIZE         0x30
#define PL_BASE         0x04
#define PL_ATTACHED     0x20
#define PL_FWSIZE       0x24
#define PL_STAYS        0x28
#define PL_NAME         0x2C
#define FVMAP_OFFSET    EXYNOS_ACPM_FVMAP_OFFSET          /* the device tree's acpm { fvmap_offset = <26368>; } */
#define FV_HEADER       24
#define FV_NUM_LV       0x01
#define FV_O_RATEVOLT   0x14

static uint32_t
srd8(uint32_t off)
{
	return (srd(off & ~3u) >> (8 * (off & 3))) & 0xff;
}

static uint32_t
srd16(uint32_t off)
{
	return (srd(off & ~3u) >> (8 * (off & 2))) & 0xffff;
}

static bool
names_dvfs(const char *name)
{
	for (const char *p = name; p[0] && p[1] && p[2] && p[3]; p++) {
		if ((p[0] | 0x20) == 'd' && (p[1] | 0x20) == 'v' && (p[2] | 0x20) == 'f' && (p[3] | 0x20) == 's') {
			return true;
		}
	}
	return false;
}

/* where the DVFS plugin's map is in the SRAM; 0 when it is not found (said with `say`) */
static uint32_t
fvmap_at(int (*say)(const char *, ...))
{
	uint32_t plugins, count, map = 0;
	char name[24];

	plugins = srd(INITDATA + ID_PLUGINS);
	count = srd(INITDATA + ID_NPLUGINS);
	if (count == 0 || count > 32 || !sram_ok(plugins, count * PL_SIZE)) {
		say("acpm: fvmap: the plugins' table (+%#x, %u of them) is not where it may be read\n", plugins, count);
		return 0;
	}
	for (uint32_t i = 0; i < count && map == 0; i++) {
		uint32_t p = plugins + i * PL_SIZE, at_name = srd(p + PL_NAME), base = srd(p + PL_BASE) & ~1u;
		uint32_t attached = srd8(p + PL_ATTACHED), stays = srd8(p + PL_STAYS), size = srd(p + PL_FWSIZE);

		if (at_name == 0 || !sram_ok(at_name & ~3u, sizeof(name) + 4) || !printable(at_name, sizeof(name) - 1)) {
			continue;
		}
		copy_string(at_name, name, sizeof(name));
		if (!names_dvfs(name)) {
			continue;
		}
		map = base + (attached ? FVMAP_OFFSET : size);
		say("acpm: fvmap: plugin %u \"%s\": base +%#x, attached %u, stays %u, size %#x: the map at +%#x\n", i, name,
		    base, attached, stays, size, map);
	}
	if (map == 0) {
		say("acpm: fvmap: no plugin named for DVFS among %u\n", count);
	}
	return map;
}

uint32_t
hakios_acpm_dvfs_table(uint32_t index, uint32_t *khz, uint32_t *uv, uint32_t most, int (*say)(const char *, ...))
{
	uint32_t map, header, levels, at;

	if (!acpm_ready || (map = fvmap_at(say)) == 0) {
		return 0;
	}
	header = map + index * FV_HEADER;
	if (!sram_ok(header & ~3u, FV_HEADER + 4)) {
		say("acpm: fvmap: domain %u's header (+%#x) is not where it may be read\n", index, header);
		return 0;
	}
	levels = srd8(header + FV_NUM_LV);
	at = map + srd16(header + FV_O_RATEVOLT);
	if (levels == 0 || levels > most || !sram_ok(at, levels * 8)) {
		say("acpm: fvmap: domain %u: %u levels at +%#x: not a table (at most %u, inside the SRAM)\n", index, levels, at,
		    most);
		return 0;
	}
	for (uint32_t l = 0; l < levels; l++) {
		khz[l] = srd(at + 8 * l);
		uv[l] = srd(at + 8 * l + 4);
		if (khz[l] < 100000 || khz[l] > 4000000 || uv[l] < 300000 || uv[l] > 1500000 || (l > 0 && khz[l] >= khz[l - 1])) {
			say("acpm: fvmap: domain %u: level %u reads %u kHz %u uV: not a table (the fastest first, kHz and uV)\n",
			    index, l, khz[l], uv[l]);
			return 0;
		}
	}
	return levels;
}

/*
 * The APM asked to stop, as Samsung's kernel does before every power-off and restart (exynos_acpm_reboot() ->
 * acpm_enter_wfi(), drivers/soc/samsung/acpm/acpm.c:250-292): one request, word 0 the protocol's STOP bit (bit 22,
 * ACPM_IPC_PROTOCOL_STOP in include/soc/samsung/acpm_ipc_ctrl.h), on the channel of the acpm node itself (4 in the S9's
 * device tree; acpm_dvfs's is 5, s2mps18's 2). Samsung skips it on the 9810's first revision (EVT0) only. Its answer is
 * waited for as any other's; after it the APM answers nothing more, so nothing may come after it but PS_HOLD or a restart.
 */
#define ACPM_STOP       (1u << 22)

int
hakios_acpm_stop(void)
{
	uint32_t cmd[4] = { ACPM_STOP, 0, 0, 0 };

	return hakios_acpm_request(HAKIOS_ACPM_CH_ACPM, cmd);
}

/*
 * The other DVFS domains: the memory bus (MIF), the internal bus (INT, which also clocks the video codec's CLKCMU_MFC_BUS),
 * the display (DISP) and the rest. Their indexes are Samsung's (Apollo drivers/soc/samsung/cal-if/exynos9810/
 * acpm_dvfs_exynos9810.h:2-16: mif 0, int 1, cpucl0 2, cpucl1 3, g3d 4, intcam 5, fsys0 6, cam 7, disp 8, aud 9, iva 10,
 * score 11, cp 12; the devfreq nodes' dfs_id 0xb04000N carry the same N). Samsung's devfreq sets each with
 * cal_dfs_set_rate(dfs_id, kHz) -> exynos_acpm_set_rate(N, kHz) (exynos9810_bus_mif.c:216-224, cal-if.c:49-66), the
 * request hakios_acpm_dvfs_set() sends; the APM applies the level's voltage itself.
 * Samsung's limits, star2lte_kor_26.dts devfreq_* freq_info = <initial default_qos suspend min MAX reboot> (exynos-devfreq.c:
 * 959-970) and boot_info = <seconds kHz>: MIF max 2093000, boot 1794000 for 40 s (:9489-9490); INT max 667000, boot 667000
 * (:9511-9512); DISP max 640000, boot 640000 (:9553-9554). A rate asked here is never above Samsung's max nor the APM's top.
 *
 * Boot-args:
 *   bus_log=0   do not log the APM's tables at boot (default: one line per domain, read only)
 *   bus_max=1   MIF, INT and DISP to their top at boot, kept there (re-asked every 10 s, cheap)
 *   bus_max=2   MIF, INT and DISP at their top while frames are shown or video decoded (hakios_exynos_bus_busy()), back
 *               to Samsung's boot rates (1794000 / 667000 / 640000) after 5 s of neither
 *   bus_mask=N  which of the pinned domains bus_max moves, a bit per DVFS index (default 0x1a2: INT 1, INTCAM 5, CAM 7,
 *               DISP 8; MIF is bit 0). S-Boot leaves DISP at 400 MHz, INTCAM and CAM at their slowest (630 / 590 MHz) and MIF
 *               at 1794 MHz; Samsung's devfreq starts them at initial_freq (DISP 640000, INTCAM and CAM 690000 --
 *               star2lte_kor_26.dts devfreq_intcam/_cam freq_info). bus_max=1 with all of them hung the S9+ at once
 *               (build 17, a purple screen, nothing logged): bus_mask=0x1a2 leaves MIF where S-Boot put it.
 *   bus_mif_delay=S  MIF is moved only S seconds after the others (default 45: the console is up by then, so a hang
 *               says where), one APM level at a time (2002000, then 2093000), a line and a second between steps.
 *               It hangs the S9+ at the first step (build 20: green screen right after "asking for 2002000 kHz"): the
 *               bare request is not enough. Samsung's devfreq first sends the APM the MIF table and its INT min-lock
 *               pairs from the ECT (exynos9810_mif_constraint_parse: DATA_INIT per level, SET_CONST) -- not done here.
 */
#define BUS_DOMAINS_MOST        13
#define BUS_LEVELS_MOST         32
#define BUS_POLL_US             250000u
#define BUS_HOLD_MS             1000u   /* bus_max=2: busy if a frame or a decode came within this */
#define BUS_IDLE_MS             5000u   /* ... and back to the boot rates after this much without */
#define BUS_REASK_MS            10000u  /* bus_max=1: asked again this often (the APM may have been asked otherwise) */
#define CMU_MIF_PA              0x1B800000u     /* Apollo cal-if exynos9810 cmucal-sfr.c: CMU_MIF; PLL_CON0_PLL_MIF +0x120 */
#define CMU_MIF_PLL_CON0        0x120

static const char *const bus_names[BUS_DOMAINS_MOST] = {
	"MIF", "INT", "CPUCL0", "CPUCL1", "G3D", "INTCAM", "FSYS0", "CAM", "DISP", "AUD", "IVA", "SCORE", "CP",
};
static const struct bus_pin { uint32_t index, samsung_max, samsung_boot; } bus_pins[] = {
	{ 0, 2093000, 1794000 },        /* MIF  star2lte_kor_26.dts:9489-9490 */
	{ 1, 667000, 667000 },          /* INT  :9511-9512 */
	{ 8, 640000, 640000 },          /* DISP :9553-9554 */
	{ 5, 690000, 640000 },          /* INTCAM devfreq_intcam: freq_info initial/max 690000, boot_info 640000 */
	{ 7, 690000, 630000 },          /* CAM devfreq_cam: initial/max 690000, boot_info 630000 */
};
#define BUS_PINS        (sizeof(bus_pins) / sizeof(bus_pins[0]))
static uint32_t bus_top[BUS_DOMAINS_MOST];      /* the APM's fastest level of each domain, kHz (0: not read) */
static uint32_t bus_max, bus_log = 1, bus_level, bus_mask = 0x1a2, bus_mif_delay = 45, bus_probe, acpm_attach = 1;
static bool bus_mif_ready;              /* MIF stepped up already (bus_mif_step()): bus_set() may ask it */  /* bus_level: 0 not set, 1 the boot rates, 2 the top */
static uint64_t bus_busy_at;

static void acpm_probe(uint32_t how);        /* below; the DVFS thread's, from acpm_probe=1 */
static void acpm_attach_early(void);        /* below; the plugins the APM expects, as the vendor kernel does it early */

static void
bus_say(const char *format, ...)
{
	char line[480];
	va_list ap;

	va_start(ap, format);
	vsnprintf(line, sizeof(line), format, ap);
	va_end(ap);
	printf("%s", line);
	loader_log_line(line);
}

/* a frame shown (hakios.mali.c hakios_mali_frame) or a picture decoded (hakios.exynos_mfc.c): any context, a stamp only */
void hakios_exynos_bus_busy(void);
void
hakios_exynos_bus_busy(void)
{
	__atomic_store_n(&bus_busy_at, mach_absolute_time(), __ATOMIC_RELAXED);
}

/* PLL_MIF as the CMU has it, MHz (the DRAM's bus at about half); 0 when it cannot be read */
static uint32_t
bus_mif_pll_mhz(void)
{
	static vm_offset_t cmu_mif;
	uint32_t con0, m, p, s;

	if (cmu_mif == 0 && (cmu_mif = ml_io_map(CMU_MIF_PA, 0x1000)) == 0) {
		return 0;
	}
	con0 = rd(cmu_mif, CMU_MIF_PLL_CON0);
	m = (con0 >> 16) & 0x3ff;
	p = (con0 >> 8) & 0x3f;
	s = con0 & 7;
	return p != 0 && (con0 & (1u << 31)) ? (uint32_t)(26ull * m / p >> s) : 0;
}

/* every domain's levels, one line each, read only; bus_top[] filled */
static void
bus_report(void)
{
	uint32_t map = fvmap_at(say);

	if (map == 0) {
		return;
	}
	for (uint32_t d = 0; d < BUS_DOMAINS_MOST; d++) {
		uint32_t header = map + d * FV_HEADER, levels, init_lv, at, n = 0;
		char line[400];

		if (!sram_ok(header & ~3u, FV_HEADER + 4)) {
			break;
		}
		levels = srd8(header + FV_NUM_LV);
		init_lv = srd8(header + 0x08);  /* fvmap.h struct fvmap_header: init_lv, the level the boot left */
		at = map + srd16(header + 0x14);
		if (levels == 0 || levels > BUS_LEVELS_MOST || !sram_ok(at, levels * 8)) {
			bus_say("bus: DVFS %u (%s): %u levels at +%#x: not a table\n", d, bus_names[d], levels, at);
			continue;
		}
		n = (uint32_t)snprintf(line, sizeof(line), "bus: DVFS %u (%s): %u levels, the boot's level %u; kHz/uV:", d,
		    bus_names[d], levels, init_lv);
		for (uint32_t l = 0; l < levels && n < sizeof(line) - 24; l++) {
			uint32_t khz = srd(at + 8 * l), uv = srd(at + 8 * l + 4);

			if (l == 0 && khz >= 1000 && khz <= 4000000) {
				bus_top[d] = khz;
			}
			n += (uint32_t)snprintf(line + n, sizeof(line) - n, " %u/%u", khz, uv);
		}
		if (n < sizeof(line) - 2) {
			line[n] = '\n';
			line[n + 1] = 0;
		}
		if (bus_log) {
			bus_say("%s", line);
		}
	}
}

/* the pinned domains to their top (top true) or to Samsung's boot rates */
static void
bus_set(bool top, bool quiet)
{
	uint32_t before = bus_mif_pll_mhz();

	for (uint32_t i = 0; i < BUS_PINS; i++) {
		const struct bus_pin *b = &bus_pins[i];
		uint32_t want = b->samsung_boot;
		int e;

		if ((bus_mask & (1u << b->index)) == 0 || (b->index == 0 && !bus_mif_ready)) {
			continue;
		}
		if (top) {
			want = bus_top[b->index] != 0 && bus_top[b->index] < b->samsung_max ? bus_top[b->index] : b->samsung_max;
		}
		e = hakios_acpm_dvfs_set(b->index, want);
		if (!quiet || e != 0) {
			bus_say("bus: %s (DVFS %u) asked for %u kHz (%s; the APM's top %u, Samsung's max %u): %d\n",
			    bus_names[b->index], b->index, want, top ? "the top" : "Samsung's boot rate", bus_top[b->index],
			    b->samsung_max, e);
		}
	}
	if (!quiet) {
		bus_say("bus: PLL_MIF %u MHz before, %u MHz after (the memory bus at about half)\n", before, bus_mif_pll_mhz());
	}
	bus_level = top ? 2 : 1;
}

/* MIF from where it is to its top a level at a time, each step said before it is asked (a hang names its step) */
static void
bus_mif_step(void)
{
	static const uint32_t steps[] = { 2002000, 2093000 };
	uint32_t top = bus_top[0] != 0 && bus_top[0] < bus_pins[0].samsung_max ? bus_top[0] : bus_pins[0].samsung_max;

	for (uint32_t i = 0; i < sizeof(steps) / sizeof(steps[0]) && steps[i] <= top; i++) {
		int e;

		bus_say("bus: MIF: asking for %u kHz (PLL_MIF %u MHz now)\n", steps[i], bus_mif_pll_mhz());
		delay(100000);
		e = hakios_acpm_dvfs_set(0, steps[i]);
		bus_say("bus: MIF: %u kHz asked: %d; PLL_MIF %u MHz\n", steps[i], e, bus_mif_pll_mhz());
		if (e != 0) {
			return;
		}
		delay(1000000);
	}
	bus_mif_ready = true;
}

static void
bus_thread(__unused void *arg, __unused wait_result_t wr)
{
	uint64_t hold, idle, reask, last_ask = 0;

	for (int tries = 0; !hakios_acpm_init(say); tries++) {
		if (tries >= 40) {
			bus_say("bus: no ACPM: the DVFS domains are left as they are\n");
			return;
		}
		delay(BUS_POLL_US);
	}
	if (acpm_attach) {
		acpm_attach_early();
	}
	if (bus_probe) {
		acpm_probe(bus_probe);
	}
	bus_report();
	if (bus_max == 0) {
		return;
	}
	nanoseconds_to_absolutetime((uint64_t)BUS_HOLD_MS * NSEC_PER_MSEC, &hold);
	nanoseconds_to_absolutetime((uint64_t)BUS_IDLE_MS * NSEC_PER_MSEC, &idle);
	nanoseconds_to_absolutetime((uint64_t)BUS_REASK_MS * NSEC_PER_MSEC, &reask);
	bus_say("bus: bus_max=%u, bus_mask %#x: the pinned domains (MIF, INT, INTCAM, CAM, DISP) %s\n", bus_max, bus_mask, bus_max == 1 ? "at their top from now on" :
	    "at their top while frames are shown or video decoded, Samsung's boot rates after 5 s of neither");
	uint64_t mif_at = mach_absolute_time(), mif_wait;

	nanoseconds_to_absolutetime((uint64_t)bus_mif_delay * NSEC_PER_SEC, &mif_wait);
	for (;;) {
		uint64_t now = mach_absolute_time(), busy = __atomic_load_n(&bus_busy_at, __ATOMIC_RELAXED);

		if ((bus_mask & 1u) != 0 && !bus_mif_ready && mif_at != 0 && now - mif_at >= mif_wait) {
			mif_at = 0;     /* (once: a step refused leaves MIF where it got to) */
			bus_mif_step();
		}

		if (bus_max == 1) {
			if (bus_level == 0 || now - last_ask >= reask) {
				bus_set(true, bus_level != 0);
				last_ask = now;
			}
		} else if (busy != 0 && now - busy < hold) {
			if (bus_level != 2) {
				bus_set(true, bus_level != 0);
			}
		} else if (bus_level == 2 && (busy == 0 || now - busy >= idle)) {
			bus_set(false, true);
		}
		delay(BUS_POLL_US);
	}
}

/*
 * The plugins the APM expects the AP to load and attach, done here and early.
 *
 * The vendor kernel does this at 0.8 s of its boot (fs_initcall_sync), before user space: "Loading
 * exynos9610_acpm_fvp.fw firmware ... OK" then "[ACPM] plugin(id = 2) attach done!", the same for the tmu plugin
 * (id 4). This kernel did it from the GPU driver's thread, which only starts after the small image is mounted, so the
 * attach came tens of seconds late and no channel but the PMIC's ever read a request. Each plugin's channels are
 * dead until it is attached (the shards behind them do not run), so the attach is done here, as soon as the RAM disk
 * can answer for a file -- the same time the vendor kernel does it.
 *
 * A plugin to attach has is_attached 0 and stay_attached 1 (struct plugin, 0x30 bytes: id, base, ops, masks, timer,
 * is_attached at 0x20, size at 0x24, stay_attached at 0x28, fw_name at 0x2C). Its file goes to SRAM at base & ~1 and
 * the attach is { 1 << 25 | id << 26 } with a sequence number (IPC_PRTC_DP_ATTACH).
 *
 * acpm_attach=0 turns it off.
 */
extern const uint8_t *hakios_image_file(const char *dir, const char *name, uint64_t *size, int *disk_out);

static int
acpm_attach_one(uint32_t id, uint32_t channel, uint32_t cmd[4])
{
	struct channel *c = &channels[channel];
	uint32_t front, next, seq;
	uint64_t deadline;

	if (!c->usable || c->buffer) {
		return ENXIO;
	}
	drain(c, channel);
	front = srd(c->in_front);
	if (front >= c->len) {
		return EIO;
	}
	next = (front + 1) % c->len;
	for (deadline = deadline_us(ROOM_US); srd(c->in_rear) == next && mach_absolute_time() < deadline;) {
		delay(POLL_US);
	}
	if (srd(c->in_rear) == next) {
		return EBUSY;
	}
	c->seq = c->seq % 63 + 1;
	seq = c->seq;
	cmd[0] = (1u << 25) | (id << 26) | (seq << SEQ_SHIFT);
	cmd[1] = cmd[2] = cmd[3] = 0;
	for (uint32_t w = 0; w < 4; w++) {
		swr(c->in_base + front * c->elem + 4 * w, cmd[w]);
	}
	__builtin_arm_dsb(0xf);
	swr(c->in_front, next);
	__builtin_arm_dsb(0xf);
	__builtin_arm_dsb(0xf);
	/*
	 * Which bit of INTGR0 is this channel's doorbell? The port has been ringing bit 16 + channel, and the bit stays
	 * pending forever with the mask clear -- a handler that does not know an interrupt does not clear it. Try the plain
	 * bit number instead: take the bit as gone as the sign that the firmware consumed it.
	 */
	{
		uint32_t doors[2] = { 1u << channel, 1u << (16 + channel) };
		int taken = -1;

		for (int d = 0; d < 2 && taken < 0; d++) {
			wr(ch_mbox(c), MBOX_INTGR0, doors[d]);
			__builtin_arm_dsb(0xf);
			bus_say("acpm: attach: channel %u: rang %#x, INTGR0 %#x, INTSR0 %#x INTMSR0 %#x, INTMR0 %#x\n",
			    channel, doors[d], rd(ch_mbox(c), 0x08), rd(ch_mbox(c), 0x14), rd(ch_mbox(c), 0x18),
			    rd(ch_mbox(c), 0x10));
			for (int i = 0; i < 20000; i++) {
				if ((rd(ch_mbox(c), 0x08) & doors[d]) == 0) { taken = d; break; }
			}
		}
		bus_say("acpm: attach: channel %u: %s; the queue reads %u of %u after\n", channel,
		    taken < 0 ? "no bit was taken" : (taken == 0 ? "the plain bit is taken" : "the bit 16 + channel is taken"),
		    srd(c->in_rear), srd(c->in_front));
	}
	/*
	 * The answer is taken by where it is, not by its sequence number: the firmware's reply to a dynamic-plugin
	 * command carries the plugin's id in bits 26..28 (the same field), so a match on the sequence alone can miss it.
	 */
	for (deadline = deadline_us(500000); mach_absolute_time() < deadline;) {
		uint32_t rear = srd(c->out_rear), outfront = srd(c->out_front);

		if (rear < c->len && rear != outfront) {
			for (uint32_t w = 0; w < 4; w++) {
				cmd[w] = srd(c->out_base + rear * c->elem + 4 * w);
			}
			drain(c, channel);
			return 0;
		}
		delay(POLL_US);
	}
	return ETIMEDOUT;
}

static void
acpm_attach_early(void)
{
	static uint32_t tried[] = { 4, 0, 1, 5, 6, 7 };     /* (4 is the acpm node's own, from the device tree) */
	uint32_t plugins = srd(INITDATA + ID_PLUGINS), count = srd(INITDATA + ID_NPLUGINS);

	if (count == 0 || count > 32 || !sram_ok(plugins, count * PL_SIZE)) {
		bus_say("acpm: attach: the plugins' table (+%#x, %u) is not where it may be read\n", plugins, count);
		return;
	}
	for (uint32_t i = 0; i < count; i++) {
		uint32_t p = plugins + i * PL_SIZE, id = srd(p), base = srd(p + PL_BASE) & ~1u;
		uint32_t size = srd(p + PL_FWSIZE), attached = srd8(p + PL_ATTACHED), stays = srd8(p + PL_STAYS);
		uint32_t at_name = srd(p + PL_NAME), cmd[4];
		char name[40];
		const uint8_t *file;
		uint64_t fsize = 0;
		int e = ENXIO;

		if (attached || !stays || at_name == 0 || size == 0 || (size & 3) || id > 31) {
			continue;
		}
		copy_string(at_name, name, sizeof(name));
		file = name[0] ? hakios_image_file("fw", name, &fsize, NULL) : NULL;
		if (file == NULL || fsize == 0 || fsize > size || !sram_ok(base, (uint32_t)fsize)) {
			bus_say("acpm: attach: plugin %u (\"%s\"): %s (%llu bytes at %#x, room %u)\n", id, name,
			    file == NULL ? "its file is not in the small image" : "does not fit", fsize, base, size);
			continue;
		}
		for (uint64_t off = 0; off + 4 <= fsize; off += 4) {
			swr(base + off, (uint32_t)file[off] | (uint32_t)file[off + 1] << 8 |
			    (uint32_t)file[off + 2] << 16 | (uint32_t)file[off + 3] << 24);
		}
		__builtin_arm_dsb(0xf);
		for (uint32_t t = 0; t < sizeof(tried) / sizeof(tried[0]) && e != 0; t++) {
			if (!channels[tried[t]].usable) {
				continue;
			}
			e = acpm_attach_one(id, tried[t], cmd);
			bus_say("acpm: attach: plugin %u (\"%s\", %llu bytes at %#x) on channel %u: %d (answer %08x %08x %08x %08x)\n",
			    id, name, fsize, base, tried[t], e, cmd[0], cmd[1], cmd[2], cmd[3]);
		}
		bus_say("acpm: attach: plugin %u is %u now (the firmware writes it)\n", id, srd8(p + PL_ATTACHED));
	}
}

/*
 * acpm_probe=N: which channels answer at all. Only read-only requests (a DVFS get, word 2 = 1) are sent, so nothing
 * in the firmware is changed: on this tablet the PMIC's channel 2 answers and the DVFS channel 0 does not, and the
 * reason (a task that does not run, or a request it refuses) is told apart by the queue's indices: an in_rear that
 * moved past our request means the firmware read it. One line a channel, 500 ms each.
 *
 *   acpm_probe=1   a DVFS get of every domain 0..9 on every usable channel
 *   acpm_probe=2   the same, and then the attach of plugin 2 (fvp) on every channel (the firmware may panic on a
 *                  plugin it was not meant to load: off by default)
 */
static int
probe_queue(uint32_t id, uint32_t cmd[4], uint32_t ms)
{
	struct channel *c = &channels[id];
	uint32_t front, next, seq;
	uint64_t deadline;

	if (c->buffer) {
		return EINVAL;
	}
	drain(c, id);
	front = srd(c->in_front);
	if (front >= c->len) {
		return EIO;
	}
	next = (front + 1) % c->len;
	/*
	 * Only into a queue with room, as the real requests do: a probe that writes over the firmware's index moves
	 * in_front past its in_rear and leaves the channel desynchronised for the rest of the boot (187's probe did
	 * that to channels 0 and 2: the PMIC stopped answering too).
	 */
	for (uint64_t room = deadline_us(ROOM_US); srd(c->in_rear) == next && mach_absolute_time() < room;) {
		delay(POLL_US);
	}
	if (srd(c->in_rear) == next) {
		return EBUSY;
	}
	c->seq = c->seq % 63 + 1;
	seq = c->seq;
	cmd[0] = (cmd[0] & ~SEQ_MASK) | seq << SEQ_SHIFT;
	for (uint32_t w = 0; w < 4; w++) {
		swr(c->in_base + front * c->elem + 4 * w, cmd[w]);
	}
	__builtin_arm_dsb(0xf);
	swr(c->in_front, next);
	__builtin_arm_dsb(0xf);
	wr(ch_mbox(c), MBOX_INTGR0, 1u << (16 + id));
	for (deadline = deadline_us((uint64_t)ms * 1000); mach_absolute_time() < deadline;) {
		if (take_answer(c, id, seq, cmd)) {
			return 0;
		}
		delay(POLL_US);
	}
	return ETIMEDOUT;
}

static void
acpm_probe(uint32_t how)
{
	uint32_t ap_max = srd(INITDATA + ID_AP_MAX), sent[4];

	bus_say("acpm: probe %u: %u channels of the AP's, framework pid %u\n", how, ap_max, srd(INITDATA + 4 * 4));
	for (uint32_t id = 0; id < ap_max && id < CHANNELS_MOST; id++) {
		if (!channels[id].usable || id == HAKIOS_ACPM_CH_PMIC) {
			continue;    /* (the PMIC's channel is the one that works, and the battery's; leave it alone) */
		}
		for (uint32_t d = 0; d < 10; d++) {
			sent[0] = d;
			sent[1] = 0;
			sent[2] = 1;    /* a get: nothing is changed */
			sent[3] = 0;
			int e = probe_queue(id, sent, 500);

			bus_say("acpm: probe: ch %u DVFS get %u -> %d; words %08x %08x %08x %08x; in %u..%u out %u..%u INTSR1 %#x\n",
			    id, d, e, sent[0], sent[1], sent[2], sent[3], srd(channels[id].in_rear),
			    srd(channels[id].in_front), srd(channels[id].out_rear), srd(channels[id].out_front),
			    rd(ch_mbox(&channels[id]), MBOX_INTSR1));
		}
		if (how >= 2) {
			sent[0] = (1u << 25) | (2u << 26);      /* the attach of plugin 2, exynos9610_acpm_fvp.fw */
			sent[1] = sent[2] = sent[3] = 0;
			int e = probe_queue(id, sent, 500);

			bus_say("acpm: probe: ch %u attach plugin 2 -> %d; words %08x %08x %08x %08x\n", id, e, sent[0],
			    sent[1], sent[2], sent[3]);
		}
	}
}

static void
hakios_exynos_bus_start(void)
{
	thread_t thread;

	if (!HAKIOS_SOC_HAS(APM_MBOX_PA)) {
		return;
	}
	(void)PE_parse_boot_argn("bus_max", &bus_max, sizeof(bus_max));
	(void)PE_parse_boot_argn("bus_log", &bus_log, sizeof(bus_log));
	(void)PE_parse_boot_argn("bus_mask", &bus_mask, sizeof(bus_mask));
	(void)PE_parse_boot_argn("bus_mif_delay", &bus_mif_delay, sizeof(bus_mif_delay));
	(void)PE_parse_boot_argn("acpm_probe", &bus_probe, sizeof(bus_probe));
	(void)PE_parse_boot_argn("acpm_attach", &acpm_attach, sizeof(acpm_attach));
	(void)PE_parse_boot_argn("acpm_unmask", &acpm_unmask, sizeof(acpm_unmask));
	(void)PE_parse_boot_argn("acpm_gates", &acpm_gates, sizeof(acpm_gates));
	(void)PE_parse_boot_argn("acpm_timer", &acpm_timer, sizeof(acpm_timer));
	(void)PE_parse_boot_argn("acpm_probe_mbox2", &acpm_probe_mbox2, sizeof(acpm_probe_mbox2));
	if ((bus_max == 0 && bus_log == 0 && bus_probe == 0) || bus_max > 2 || bus_probe > 2) {
		return;
	}
	if (kernel_thread_start(bus_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}

/*
 * The Galaxy S9's CPU clocks through ACPM's DVFS (Samsung's cal_dfs_set_rate -> exynos_acpm_set_rate: domain index,
 * kHz, FREQ_REQ). acpm_dvfs_exynos9810.h: dvfs_cpucl0 (the A55s) is index 2, dvfs_cpucl1 (the M3s) index 3.
 * boot-args cpufreq_lit=kHz, cpufreq_big=kHz; nothing without them. With cpufreq_gov=1 the governor
 * (drivers/power/exynos/hakios.exynos_cpufreq.c) sets both clusters' rates instead, and these two are not used. The M3s at
 * 1794000 at most here (no governor, so no over-current guard: hakios.exynos_cpufreq_ceiling.h's rule refuses).
 */
void hakios_exynos_dvfs_start(void);
void
hakios_exynos_dvfs_start(void)
{
	static const struct { const char *arg, *name; uint32_t index; } doms[] = {
		{ "cpufreq_lit", "the A55s (cpucl0)", 2 }, { "cpufreq_big", "the M3s (cpucl1)", 3 },
	};

	hakios_exynos_bus_start();
	if (hakios_exynos_cpufreq_gov_start()) {
		return;
	}
	for (uint32_t i = 0; i < sizeof(doms) / sizeof(doms[0]); i++) {
		uint32_t want = 0, before = 0, after = 0, held;
		int e1, e2, e3;
		char line[256];

		if (!PE_parse_boot_argn(doms[i].arg, &want, sizeof(want)) || want == 0) {
			continue;
		}
		if (!hakios_acpm_init(printf)) {
			printf("dvfs: no ACPM: %s left as they are\n", doms[i].name);
			return;
		}
		held = doms[i].index == 3 ? ceil_big(want, ceil_why(&(struct ceil_in){ .guard = 0 })) : want;
		e1 = hakios_acpm_dvfs_get(doms[i].index, &before);
		e2 = hakios_acpm_dvfs_set(doms[i].index, held);
		e3 = hakios_acpm_dvfs_get(doms[i].index, &after);
		snprintf(line, sizeof(line), "dvfs: %s: %u kHz (%d) -> asked %u kHz (%d) -> now %u kHz (%d)%s\n", doms[i].name, before,
		    e1, held, e2, after, e3, held < want ? "; cpufreq_big= held at 1794 MHz: needs ocp_guard=4 (docs/ios27/OCP.md)" : "");
		printf("%s", line);
		loader_log_line(line);
	}
}
