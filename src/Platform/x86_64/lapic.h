/*
 * lapic.h - the boot CPU's local APIC, for message-signalled interrupts (MSI)
 *
 * The 8259 PIC stays in charge of the legacy lines (timer, PS/2). PCI devices that support MSI write their
 * interrupt straight into the local APIC instead, which needs no routing tables at all: no IOAPIC, no ACPI
 * _PRT. Those interrupts arrive on IDT vectors LAPIC_MSI_VECTOR_BASE.. and are dispatched as IRQ numbers
 * 16..31 through the same irq_register_handler table as the PIC lines.
 */
#ifndef X86_LAPIC_H
#define X86_LAPIC_H

#include <stdbool.h>
#include <stdint.h>

#define LAPIC_MSI_VECTOR_BASE 0x40      /* IDT vector of MSI line 0 (IRQ number 16) */
#define LAPIC_MSI_LINES       16        /* IRQ numbers 16..31 */
#define LAPIC_SPURIOUS_VECTOR 0xFF

/* The MSI lines each driver uses (IRQ numbers), fixed so a second pass over the hardware reuses them. */
#define MSI_IRQ_XHCI0 16                /* 16..19: xHCI controllers 0-3 */
#define MSI_IRQ_GSI0  24                /* 24..31: PCI INTx through the IOAPIC (ACPI _PRT), one line per global interrupt */
#define MSI_IRQ_FIRST 16
#define MSI_IRQ_LAST  31

bool lapic_init(void);                  /* true when the local APIC can take MSI; safe to call more than once */
bool lapic_ready(void);
uint32_t lapic_id(void);                /* the boot CPU's APIC id: the destination of every MSI */
void lapic_eoi(void);

#endif /* X86_LAPIC_H */
