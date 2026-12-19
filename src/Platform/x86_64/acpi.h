/*
 * acpi.h - ACPI tables, stage 1: find them and read the fixed-layout ones
 *
 * The loader copies the firmware's RSDP into a Multiboot2 tag (14 for ACPI 1.0, 15 for 2.0+). From it the kernel reaches the XSDT (or
 * RSDT) and reads the tables whose layout is fixed: MADT (CPUs, IOAPICs, interrupt overrides), FADT (power-management blocks, reset
 * register, legacy-device flags), MCFG (PCIe extended configuration space) and HPET. No AML interpreter: the DSDT is only located.
 */
#ifndef X86_ACPI_H
#define X86_ACPI_H

#include <stdbool.h>
#include <stdint.h>

#define ACPI_MAX_CPUS    64
#define ACPI_MAX_IOAPICS 8
#define ACPI_MAX_ISOS    24

typedef struct { uint8_t id; uint32_t addr; uint32_t gsi_base; } acpi_ioapic_t;
typedef struct { uint8_t source; uint32_t gsi; uint16_t flags; } acpi_iso_t;   /* ISA IRQ `source` arrives on global interrupt `gsi` */

typedef struct {
    bool present;
    uint8_t revision;                   /* RSDP revision: 0 = ACPI 1.0, 2 = 2.0 and later */
    char oem[7];
    uint64_t lapic_addr;
    uint32_t cpu_count;                 /* enabled processors */
    uint32_t apic_ids[ACPI_MAX_CPUS];
    bool pic_present;                   /* MADT PCAT_COMPAT: a pair of 8259s exists */
    uint32_t ioapic_count;
    acpi_ioapic_t ioapic[ACPI_MAX_IOAPICS];
    uint32_t iso_count;
    acpi_iso_t iso[ACPI_MAX_ISOS];
    uint64_t ecam_base;                 /* MCFG, segment 0 */
    uint8_t ecam_bus_start, ecam_bus_end;
    uint64_t hpet_base;
    uint16_t sci_irq;
    uint32_t smi_cmd, pm1a_evt, pm1a_cnt, pm_timer;
    uint16_t boot_arch;                 /* FADT IAPC_BOOT_ARCH: bit 1 = an 8042 (PS/2) controller exists */
    uint32_t fadt_flags;
    bool reset_supported;
    uint8_t reset_space;                /* 0 memory, 1 I/O port, 2 PCI config */
    uint64_t reset_addr;
    uint8_t reset_value;
    uint64_t dsdt;
    uint8_t acpi_enable_value;          /* written to smi_cmd to switch the firmware into ACPI mode */
    uint32_t pm1b_evt, pm1b_cnt, gpe0_blk, gpe1_blk;
    uint8_t pm1_evt_len, gpe0_len, gpe1_len, gpe1_base;
    const uint8_t* vfct;                /* AMD's VFCT: the video BIOS images the firmware used (VBIOS for the card), or NULL */
} acpi_info_t;

bool acpi_init(const void *mb2_info);  /* reads the tables once; false when there is no RSDP */
const acpi_info_t *acpi_get(void);     /* NULL before acpi_init or without ACPI */

/* Stage 2: switch the firmware into ACPI mode and take the SCI. Every general-purpose event is disabled (with no AML nobody could
 * answer one, and an unanswered level-triggered SCI would fire forever); the fixed power button is enabled. */
bool acpi_sci_init(void);
bool acpi_power_button_pressed(void);  /* true once per press (test and clear) */

/* Stage 3 (needs the Memory Manager): load the DSDT and SSDTs into the AML interpreter, tell the firmware the interrupt model (_PIC),
 * run \\_SB._INI, and build the PCI interrupt routing table from every _PRT (link devices through their _CRS, bridges without a _PRT
 * by the standard swizzle). */
bool acpi_aml_init(void);
/* The global interrupt a PCI device's INTx pin (1 = INTA) is wired to, from _PRT. */
bool acpi_pci_gsi(uint8_t bus, uint8_t dev, uint8_t pin, uint32_t *gsi, bool *level, bool *low);

/* Stage 4, from the main loop: run the AML handlers (_Lxx/_Exx) of the general-purpose events the SCI latched, and act on the Notify
 * calls AML made (a control-method power button becomes the power key). Interrupt context never runs AML. */
void acpi_poll_events(void);

#endif /* X86_ACPI_H */
