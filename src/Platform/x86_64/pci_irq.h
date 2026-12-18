#ifndef PCI_IRQ_H
#define PCI_IRQ_H

#include <stdbool.h>
#include "pci.h"
#include "idt.h"

bool pci_irq_register_handler(const pci_device_t *dev, irq_handler_t handler);
uint8_t pci_irq_line(const pci_device_t *dev);

/* Point the device's MSI capability (or, failing that, entry 0 of its MSI-X table) at the boot CPU's local APIC on MSI line `irq` (16..31, see lapic.h), register `handler`, and turn
 * the legacy INTx pin off. False when the device has no MSI capability or the local APIC is not usable: the caller keeps polling. */
bool pci_msi_enable(const pci_device_t *dev, uint8_t irq, irq_handler_t handler);

#endif /* PCI_IRQ_H */
