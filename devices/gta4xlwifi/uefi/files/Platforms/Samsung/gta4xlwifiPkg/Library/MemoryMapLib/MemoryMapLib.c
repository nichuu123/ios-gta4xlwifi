/**
  Memory map of the Samsung Galaxy Tab S6 Lite (2020) Wi-Fi (SM-P610, gta4xlwifi, Exynos 9611, 4 GB).

  Where the numbers come from (this tablet, LineageOS 23.2, 2026-12-08):
    - RAM: /proc/iomem, four banks, 0x80000000-0xBAAFFFFF, 0xC0000000-0xDFFFFFFF,
      0xE1900000-0xFFFFFFFF, 0x880000000-0x8FFFFFFFF.
    - carve-outs: /reserved-memory of the tablet's own device tree (sec_debug_magic 0x80000000 +
      0x1000, seclog_mem 0xC0000000 + 0x80000, abox_rmem 0xE9400000 + 0x2800000, modem_if 0xED000000 +
      0x8A00000, cp_ram_logging 0xF5A00000 + 0x1E00000, gnss_if 0xFB000000 + 0x800000, chub_rmem
      0xFD000000 + 0x80000, debug_snapshot 0xF9000000) and S-Boot's command line (sec_avc_log,
      sec_tsp_log, sec_disp_log, sec_debug_next all inside 0x91200000-0x91B88000; pstore/ramoops at
      0xF9000000).
    - the panel's own reservation (0xE1900000 + 0x2000000, "secure_mem_info" of hx83102e) and the frame
      S-Boot leaves live at 0xCA000000 (s3cfb.bootloaderfb=0xca000000).
    - registers: the device tree's nodes and /proc/iomem.

  The UEFI lives at 0xA0000000, away from S-Boot's debug logs (0x912xxxxx) and from the kernel/initrd
  addresses (0x10008000 / 0x11000000) the boot shim is started from.

  Two regions are carried from the A51 map without a node of their own to confirm them on this tablet,
  and are kept reserved because reserving too much is harmless while giving away RAM the bootloader
  still owns is not: "EL2 Code" (0x87000000, Samsung's uH runs there on every 9611) and "EL2 Early Mem"
  (0x8FE600000). Everything else here is a node or a command-line argument of this tablet.

  Regions must not overlap and are listed in ascending order within each bank.
**/
#include <Library/MemoryMapLib.h>

STATIC
EFI_MEMORY_REGION_DESCRIPTOR
gMemoryDescriptor[] = {
  // Name, Address, Length, HobOption, ResourceType, ResourceAttribute, MemoryType, ArmAttribute

  //
  // DRAM bank 0: 0x80000000 - 0xBAB00000
  //
  {"Sec Debug Magic",    0x80000000, 0x00001000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},  // sec_debug_magic
  {"RAM Partition",      0x80001000, 0x06FFF000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  {"EL2 Code",           0x87000000, 0x00200000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},  // el2_code (Samsung uH)
  {"RAM Partition",      0x87200000, 0x0A000000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  {"Sec Debug Logs",     0x91200000, 0x00A00000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},  // sec_avc/tsp/disp/debug_next
  {"RAM Partition",      0x91C00000, 0x0E400000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  {"UEFI FD",            0xA0000000, 0x00200000, AddMem, SYS_MEM, SYS_MEM_CAP, BsData, WRITE_BACK},
  {"UEFI Stack",         0xA0200000, 0x00040000, AddMem, SYS_MEM, SYS_MEM_CAP, BsData, WRITE_BACK},
  {"DXE Heap",           0xA0240000, 0x05400000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  {"RAM Partition",      0xA5640000, 0x154C0000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},

  //
  // DRAM bank 1: 0xC0000000 - 0xE0000000
  //
  {"Sec Log",            0xC0000000, 0x00080000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},  // seclog_mem
  {"RAM Partition",      0xC0080000, 0x00F80000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  {"XNU Payload",        0xC1000000, 0x04000000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},  // the boot shim copies the XNUP container here
  {"RAM Partition",      0xC5000000, 0x05000000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  // three framebuffers of 1200x2000x4 = 0x927C00 each: S-Boot's at 0xCA000000 (s3cfb.bootloaderfb), and
  // two more that the display driver switches DECON between (fb_decon_double, fb_decon_second,
  // fb_decon_third: a frame is written into one DECON neither reads nor is about to, without waiting)
  {"Display Reserved",   0xCA000000, 0x01E00000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_THROUGH},
  {"RAM Partition",      0xCBE00000, 0x14200000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},

  //
  // DRAM bank 2: 0xE1900000 - 0x100000000
  //
  {"Secure Camera",      0xE1900000, 0x02000000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},  // the panel's secure_mem_info
  {"RAM Partition",      0xE3900000, 0x05B00000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  {"ABOX",               0xE9400000, 0x02800000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},
  {"RAM Partition",      0xEBC00000, 0x01400000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  {"Modem",              0xED000000, 0x08A00000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},  // modem_if: reserved by the firmware even on this Wi-Fi-only board
  {"CP RAM Logging",     0xF5A00000, 0x01E00000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},
  {"RAM Partition",      0xF7800000, 0x01800000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  {"Debug Snapshot",     0xF9000000, 0x01800000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},  // ess_setup=0xf9000000, pstore
  {"RAM Partition",      0xFA800000, 0x00800000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  {"GNSS",               0xFB000000, 0x00800000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},
  {"RAM Partition",      0xFB800000, 0x01800000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  {"CHUB",               0xFD000000, 0x00080000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},
  {"RAM Partition",      0xFD080000, 0x02F80000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},

  //
  // DRAM bank 3: 0x880000000 - 0x900000000
  //
  {"RAM Partition",     0x880000000, 0x7E600000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  {"EL2 Early Mem",     0x8FE600000, 0x01A00000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},

  //
  // Registers
  //
  // Not here: the GPIO controllers (PcdGpioCtrlAddr) and the Speedy bus (PcdSpeedyBusAddr). GpioDxe and SpeedyDxe map
  // them themselves with MapMemoryRegion(), whose gDS->AddMemorySpace() fails on a range already in this map; GpioDxe
  // then leaves the controller out and every key read returns EFI_NOT_READY (seen on the A51: Vol Up did nothing).
  //
  {"Chip Info",          0x10000000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"PMU",                0x11860000, 0x00010000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"Clock Controller",   0x12100000, 0x00010000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"GICD",               0x12301000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"GICC",               0x12302000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"GICH",               0x12304000, 0x00002000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"GICV",               0x12306000, 0x00002000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"CMU USB",            0x13030000, 0x00008000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"USB DRD PHY",        0x131D0000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},  // USBCON v3.0.0
  {"USB DRD Link",       0x13200000, 0x00010000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},  // DWC3
  {"CMU FSYS",           0x13400000, 0x00008000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"SYSREG FSYS",        0x13410000, 0x00002000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"UFS UniPro",         0x13510000, 0x00008000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"UFS HCI",            0x13520000, 0x00010000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},  // HCI, vendor HCI, PHY
  {"UFSP",               0x13530000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"UART",               0x13820000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"Decon",              0x148B0000, 0x00010000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
};

VOID
GetMemoryMap (
  OUT EFI_MEMORY_REGION_DESCRIPTOR **MemoryDescriptor,
  OUT UINT8                         *MemoryDescriptorCount)
{
  // Pass Data
  *MemoryDescriptor      = gMemoryDescriptor;
  *MemoryDescriptorCount = ARRAY_SIZE (gMemoryDescriptor);
}
