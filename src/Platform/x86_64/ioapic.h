/*
 * ioapic.h - I/O APIC routing of the ISA interrupt lines (ACPI stage 2)
 *
 * With an IOAPIC listed in the MADT, the legacy lines a driver asks for (timer, PS/2, the ACPI SCI, ...) are routed through it to the
 * local APIC, on the same IDT vectors the 8259 used (0x20 + line), honouring the MADT's interrupt source overrides (the PIT is usually
 * on global interrupt 2, the SCI is level-triggered). PCI devices still on legacy INTx stay on the 8259 ("mixed mode") until AML can
 * read _PRT. If the IOAPIC turns out not to deliver, everything goes back to the 8259.
 */
#ifndef X86_IOAPIC_H
#define X86_IOAPIC_H

#include <stdbool.h>
#include <stdint.h>

bool ioapic_init(void);                 /* program from the MADT; false (8259 only) when there is none or no local APIC */
bool ioapic_active(void);
bool ioapic_owns(uint8_t isa_irq);      /* the line is delivered by the IOAPIC (its end-of-interrupt goes to the local APIC) */
bool ioapic_route(uint8_t isa_irq);     /* take the line from the 8259 and unmask it in the IOAPIC */
void ioapic_mask(uint8_t isa_irq);
void ioapic_fallback(void);             /* give every line back to the 8259 */
/* A PCI interrupt (from ACPI _PRT) on IDT vector `vector`; level-triggered/active-low as _PRT says. */
bool ioapic_route_gsi(uint32_t gsi, uint8_t vector, bool level, bool low);

#endif /* X86_IOAPIC_H */
