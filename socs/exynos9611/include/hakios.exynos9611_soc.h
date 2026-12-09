/*
 * The Samsung Exynos 9611 (S5E9611, register-compatible with the S5E9610), whatever device it is in: where its
 * blocks are, and the SoC-specific offsets the shared Exynos drivers use. Nothing but numbers, as
 * socs/exynos9810/include/hakios.exynos9810_soc.h is. A driver includes <sys/hakios.exynos_soc.h>, which picks this
 * file by the build's CONFIG_SOC, and keeps its own name for each number, so a new SoC is a new file here and no
 * edit of the driver unless the hardware itself differs.
 *
 * Before this file existed, a gta4xlwifi build fell back to the 9810's numbers (hakios.exynos_soc.h: "those kernels
 * take the 9810's numbers to compile"), so every Exynos driver in the kernel would have been pointed at the Galaxy
 * S9's blocks: DECON at 0x16030000, UFS at 0x11120000, the PMU at 0x14060000. That is fixed here.
 *
 * Where each number comes from -- nothing is guessed silently, and `unknown` means unknown:
 *
 *   UEFI  uefi/Silicon/Samsung/S5E9611Pkg (Mu-Silicium's own 9611 package, the firmware this port builds and
 *         runs; the same base addresses it drives at boot)
 *   TAB   this tablet's own device tree and /proc/iomem, read over adb on 2026-12-08 (docs/hardware.md)
 *   A51   refs/hakios-a51, the Galaxy A51 port: same SoC (Exynos 9611), its drivers name the registers they use
 *   DT    Samsung's exynos9610.dts (LineageOS 23.2 kernel tree), the one authoritative register source for 9610/9611
 *
 * The layout of the numbers is the 9810 header's, so the drivers compile unchanged. A block whose *register map*
 * differs on this SoC (DECON-F, whose window/timing registers are not the 9810 DECON's) says so beside its number.
 */
#ifndef _SYS_HAKIOS_EXYNOS9611_SOC_H_
#define _SYS_HAKIOS_EXYNOS9611_SOC_H_

/* The SoC */
#define EXYNOS_SOC_BASE_PA                      0x10000000UL    /* TAB: chipid node, chipid@10000000 */
#define EXYNOS_CHIPID_PA                        0x10000000UL    /* TAB: chipid@10000000 */
#define EXYNOS_PMU_PA                           0x11860000UL    /* UEFI: EXYNOS9611_PMU_BASE */

/*
 * Clock controllers (CMU). TOP and FSYS are the two the drivers name; UEFI's 9611 package has both, and CMU_USB for
 * the DWC3. The rest of the 9610's CMUs are not needed by a driver built for this board, so they are not listed
 * rather than listed with an address nothing verified.
 */
#define EXYNOS_CMU_TOP_PA                       0x12100000UL    /* UEFI: CMU_TOP_BASE */
#define EXYNOS_CMU_PERI_PA                      0x10030000UL    /* CAL-IF cmucal-sfr.c: SFR_BLOCK(PERI, 0x10030000, 0x8000) */
#define EXYNOS_CMU_FSYS0_PA                     0x13400000UL    /* UEFI: CMU_FSYS_BASE */
#define EXYNOS_CMU_USB_PA                       0x13030000UL    /* UEFI: CMU_USB_BASE */

/* System registers */
#define EXYNOS_SYSREG_FSYS1_PA                  0x13410000UL    /* UEFI: EXYNOS9611_SYSREG_FSYS_BASE */

/*
 * UFS 2.1 @ 0x13520000 (TAB: ufs@0x13520000, "samsung,exynos-ufs"). Every one of these is the firmware package's
 * own base, which is what the loader has already brought up when the kernel takes the controller over.
 *
 * PMU_PHY is the PMU's UFS PHY control: the 9810's offset within its PMU. The 9611 PMU is a different block
 * (0x11860000, UEFI), and its offset for the UFS PHY is not in anything this repository has, so UFS_PMU_PHY_PA is
 * deliberately absent: hakios.ufshc.c must not program an offset that belongs to another SoC's PMU. The loader
 * leaves the PHY out of isolation, and the driver's own step for it is skipped (HAKIOS_SOC_HAS).
 */
#define EXYNOS_UFS_HCI_PA                       0x13520000UL    /* UEFI: EXYNOS9611_UFS_BASE */
#define EXYNOS_UFS_VS_PA                        0x13521100UL    /* UEFI: EXYNOS9611_UFS_VS_BASE */
#define EXYNOS_UFS_UNIPRO_PA                    0x13510000UL    /* UEFI: EXYNOS9611_UNIPRO_BASE */
#define EXYNOS_UFS_PMA_PA                       0x13524000UL    /* UEFI: EXYNOS9611_PHY_PMA_BASE */
/* FSYS's coherency register: the 9810 has it at 0x11010700, i.e. SYSREG_FSYS1 + 0x700, and 9610's ufs-io-coherency
 * is the same pair (DT). Derived from those two, not read back. */
#define EXYNOS_UFS_SYSREG_COH_PA                0x13410700UL
/* the UFS protector (Samsung's "ufs-protector"), the node's fourth reg (TAB: ufs@0x13520000, 0x13530000 + 0x100) */
#define EXYNOS_UFS_PROTECTOR_PA                 0x13530000UL
#define EXYNOS_UFS_EXY_SYSREG_COH_BITS          0x300u          /* 9810 header's value for the same register field */

/* USB: DWC3 @ 0x13200000 and its controller block (UEFI: USBDRD_LINK/CTRL; TAB: usb@13200000, USB 3, USB-C) */
#define EXYNOS_USB_DWC3_PA                      0x13200000UL    /* UEFI: EXYNOS9611_USBDRD_LINK_BASE */
#define EXYNOS_USB_CON_PA                       0x131D0000UL    /* UEFI: EXYNOS9611_USBDRD_CTRL_BASE */

/*
 * Display: DECON-F @ 0x148B0000, DSIM @ 0x148E0000, the display subsystem at 0x14810000 (TAB: decon_f@0x148B0000,
 * "samsung,exynos9-decon", IRQ SPI 199; A51: EXYNOS9611_DECON_BASE_PA 0x148B0000, EXYNOS9611_DSIM_BASE_PA
 * 0x148E0000).
 *
 * DECON-F is NOT the 9810's DECON. The 9810 driver (drivers/display/dpu/hakios.exynos_dpu.c) works in
 * GLOBAL_CONTROL/IDMA/DPP terms; the 9611's controller is programmed through VIDCON/WINCON/VIDOSD registers
 * (A51's ExynosDECON.h), and the panel is started by DSIM rather than by a TE-triggered command-mode panel. So this
 * file names the bases and DECLINES the ones that only make sense with the 9810's map: a driver that asked about
 * them must keep its hands off this controller instead of writing another SoC's registers.
 */
#define EXYNOS_DECON_PA                         0x148B0000UL    /* TAB, A51 */
#define EXYNOS_DSIM0_PA                         0x148E0000UL    /* TAB, A51 */
/* EXYNOS_DPP_PA and EXYNOS_DPU_DMA_PA: absent on purpose (see above). DECON-F has no separate DPP/DMA block that
 * this repository has an address for, and the 9810's (0x16020000/0x16070000) are another SoC's. */

/* GPU: Mali-G72 MP3 @ 0x11500000 (TAB: mali@11500000, Bifrost 6.2.2 r0p1) */
#define EXYNOS_MALI_PA                          0x11500000UL    /* TAB */
/* the G3D block's DTZPC (Samsung's device-tree security controller) offset: not in the 9611 sources above */
/* EXYNOS_MALI_DTZPC_G3D: absent */

/* The ALIVE pin controller: the tablet's own DTB has pinctrl_0: pinctrl@11850000, and Linux's exynos9610 bank table puts
 * etc0/gpa0/gpa1/gpa2/gpq0 at 0x000/0x020/0x040/0x060/0x080 within it -- the same 0x20 stride the 9810 header uses. */
#define EXYNOS_GPIO_ALIVE_PA                    0x11850000UL    /* TAB: pinctrl@11850000 */

/* The keys' GPIO banks: this tablet's keys are GPA1-5/6/7 (TAB: gpio_keys, KEY_VOLUMEUP/VOLUMEDOWN/POWER), so the
 * bank the driver has to look in is GPA1, at the 9810 header's 0x20-per-bank stride from GPA0. */
#define EXYNOS_KEYS_BANK_GPA0                   0x020
#define EXYNOS_KEYS_BANK_GPA1                   0x040
/* all three keys on that one bank, so volume-up is pin 5, volume-down 6 and power 7 (TAB). The driver's table says so. */
#define EXYNOS_KEYS_BANK_A                      EXYNOS_KEYS_BANK_GPA1
#define EXYNOS_KEYS_BANK_B                      EXYNOS_KEYS_BANK_GPA1
#define EXYNOS_KEYS_ALL_ON_BANK_A               1

/*
 * SPI6: USI_PERI_SPI0 (DT: spi_6 @ 0x13900000, FIFO 64, its USI mode word at usi@10011030; pins gpp2-0..3 in function 2
 * at pinctrl@139B0000 + 0x040). The tablet's touch screen, a Himax HX83102E, is on it.
 */
#define EXYNOS_SPI6_PA                          0x13900000UL    /* DT: spi_6 */
#define EXYNOS_USI_PERI_SPI0_MODE_PA            0x10011030UL    /* DT: usi_peri_spi_0 (2 = SPI) */
#define EXYNOS_PINCTRL_TOP_PA                   0x139B0000UL    /* DT: pinctrl@139B0000 (gpp2 0x040, gpg1 0x0E0) */

/*
 * The always-on power processor (APM) and its ACPM firmware, which this SoC reaches the PMIC, the AUD clocks and the
 * Speedy buses through. The tablet's own DT (exynos9610.dts):
 *   acpm     { reg = <0x11820000 0x1000> (TIMER_APM), acpm-ipc-channel = <4>, fvmap_offset = <0x6000> }
 *   acpm_ipc { reg = <0x11900000 0x1000> (AP2APM MAILBOX), <0x02039000 0x15000> (APM SRAM),
 *              initdata-base = <0x6F00> }
 *   the S2MPU09 (s2mpu09mfd@00 under speedy@11a10000) takes its registers on "acpm-ipc-channel = <2>".
 * The first three SRAM pages are the ones the 9810 header calls unmapped (0x3000 below are not read).
 */
#define EXYNOS_APM_MBOX_PA                      0x11900000UL    /* DT: acpm_ipc, "AP2APM MAILBOX" */
#define EXYNOS_APM_SRAM_PA                      0x02039000UL    /* DT: acpm_ipc, "APM SRAM" */
#define EXYNOS_ACPM_SRAM_SIZE                   0x15000
#define EXYNOS_ACPM_SRAM_FIRST                  0x3000
#define EXYNOS_ACPM_INITDATA                    0x6F00          /* DT: acpm_ipc, initdata-base */
#define EXYNOS_ACPM_FVMAP_OFFSET                0x6000          /* DT: acpm, fvmap_offset */

/* poweroff */
#define EXYNOS_POWEROFF_PMU_PS_HOLD_CONTROL     0x330Cu          /* PMU + 0x330C, the offset the 9810 uses */

/*
 * What this SoC's header does NOT answer, for the drivers that ask before touching a block: a driver whose step is
 * about a block named here with 0 keeps its hands off it (hakios.exynos_dpu.c, hakios.exynos_acpm.c,
 * hakios.ufshc.c). Everything else keeps the generic header's default of "present".
 */
#define HAKIOS_SOC_HAS(name)                    HAKIOS_SOC_HAS_##name
#define HAKIOS_SOC_HAS_DECON_PA                 0   /* DECON-F: a different register map, see above */
#define HAKIOS_SOC_HAS_DPP_PA                   0
#define HAKIOS_SOC_HAS_DPU_DMA_PA               0
#define HAKIOS_SOC_HAS_UFS_HCI_PA               1
#define HAKIOS_SOC_HAS_APM_MBOX_PA              1   /* the ACPM mailbox at 0x11900000 (see above) */

#endif /* _SYS_HAKIOS_EXYNOS9611_SOC_H_ */
