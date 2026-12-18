/*
 * pci_irq.c - minimal PCI IRQ helper
 */

#include "pci_irq.h"
#include "pic.h"
#include "lapic.h"
#include "ioapic.h"
#include "acpi.h"
#include "Platform/x86_64/mmio.h"
#include "System71StdLib.h"
#include <stdio.h>

typedef struct {
    uint8_t bus;
    uint8_t slot;
    uint8_t func;
    uint8_t pin;
    uint8_t line;
} pci_irq_entry_t;

static pci_irq_entry_t g_irq_table[32];
static int g_irq_table_count = 0;

static void pci_irq_record(const pci_device_t *dev) {
    if (!dev || g_irq_table_count >= (int)(sizeof(g_irq_table) / sizeof(g_irq_table[0]))) {
        return;
    }
    g_irq_table[g_irq_table_count].bus = dev->bus;
    g_irq_table[g_irq_table_count].slot = dev->slot;
    g_irq_table[g_irq_table_count].func = dev->func;
    g_irq_table[g_irq_table_count].pin = dev->irq_pin;
    g_irq_table[g_irq_table_count].line = dev->irq_line;
    g_irq_table_count++;
}

uint8_t pci_irq_line(const pci_device_t *dev) {
    if (!dev) {
        return 0xFF;
    }
    return dev->irq_line;
}

/* PCI INTx through the IOAPIC: one line per global interrupt, shared by every device wired to it (INTx is level-triggered and
 * shareable, so each handler on the line is called and checks its own device). */
#define GSI_LINES 8
#define GSI_SHARE 4
static struct { uint32_t gsi; uint8_t n; irq_handler_t h[GSI_SHARE]; } g_gsi_line[GSI_LINES];

static void gsi_dispatch(uint8_t irq) {
    int k = (int)irq - MSI_IRQ_GSI0;
    if (k < 0 || k >= GSI_LINES) return;
    for (uint8_t i = 0; i < g_gsi_line[k].n; i++) g_gsi_line[k].h[i](irq);
}

static bool pci_irq_via_prt(const pci_device_t *dev, irq_handler_t handler) {
    uint32_t gsi; bool level, low;
    if (!ioapic_active() || !dev->irq_pin || !acpi_pci_gsi(dev->bus, dev->slot, dev->irq_pin, &gsi, &level, &low)) return false;
    int k = -1;
    for (int i = 0; i < GSI_LINES && k < 0; i++) if (g_gsi_line[i].n && g_gsi_line[i].gsi == gsi) k = i;
    for (int i = 0; i < GSI_LINES && k < 0; i++) if (!g_gsi_line[i].n) k = i;
    if (k < 0 || g_gsi_line[k].n >= GSI_SHARE) return false;
    bool fresh = g_gsi_line[k].n == 0;
    g_gsi_line[k].gsi = gsi;
    g_gsi_line[k].h[g_gsi_line[k].n++] = handler;
    if (fresh) {
        irq_register_handler((uint8_t)(MSI_IRQ_GSI0 + k), gsi_dispatch);
        if (!ioapic_route_gsi(gsi, (uint8_t)(LAPIC_MSI_VECTOR_BASE + MSI_IRQ_GSI0 - MSI_IRQ_FIRST + k), level, low)) {
            g_gsi_line[k].n = 0;
            irq_unregister_handler((uint8_t)(MSI_IRQ_GSI0 + k));
            return false;
        }
    }
    char line[96];
    snprintf(line, sizeof line, "[PCI] %02x:%02x.%x INT%c -> GSI %u (%s, %s) via ACPI _PRT\n", dev->bus, dev->slot, dev->func,
             'A' + dev->irq_pin - 1, (unsigned)gsi, level ? "level" : "edge", low ? "low" : "high");
    serial_puts(line);
    return true;
}

bool pci_irq_register_handler(const pci_device_t *dev, irq_handler_t handler) {
    if (!dev || !handler) {
        return false;
    }
    if (pci_irq_via_prt(dev, handler)) return true;
    if (dev->irq_line == 0 || dev->irq_line == 0xFF) {
        return false;
    }
    pci_irq_record(dev);
    irq_register_handler(dev->irq_line, handler);
    pic_unmask_irq(dev->irq_line);
    return true;
}

/* The MSI capability (PCI Local Bus spec 6.8.1): id 5 in the capability list. Message Control is the upper half of its first dword; bit 7
 * says whether the address is 64-bit, which moves the data register from +8 to +12. One message, edge-triggered, fixed delivery to the
 * boot CPU: address 0xFEE00000 | (APIC id << 12), data = the IDT vector. */
static uint8_t pci_find_cap(const pci_device_t *dev, uint8_t id) {
    uint32_t status = pci_read_config_dword(dev->bus, dev->slot, dev->func, 0x04) >> 16;
    if (!(status & (1u << 4))) return 0;                                   /* no capability list */
    uint8_t off = (uint8_t)(pci_read_config_dword(dev->bus, dev->slot, dev->func, 0x34) & 0xFC);
    for (int guard = 0; off && guard < 48; guard++) {
        uint32_t cap = pci_read_config_dword(dev->bus, dev->slot, dev->func, off);
        if ((cap & 0xFF) == id) return off;
        off = (uint8_t)((cap >> 8) & 0xFC);
    }
    return 0;
}

/* MSI-X (PCI spec 6.8.2), for devices without plain MSI (QEMU's xHCI, for one). The vectors live in a table in one of the device's BARs;
 * only entry 0 is used, which is the one interrupter 0 of an xHCI (and the first queue of most devices) signals on. */
static bool pci_msix_enable(const pci_device_t *dev, uint8_t irq, irq_handler_t handler) {
    uint8_t cap = pci_find_cap(dev, 0x11);
    if (!cap) return false;
    uint32_t hdr = pci_read_config_dword(dev->bus, dev->slot, dev->func, cap);
    uint32_t tbl = pci_read_config_dword(dev->bus, dev->slot, dev->func, (uint8_t)(cap + 4));
    unsigned bir = tbl & 7u, entries = ((hdr >> 16) & 0x7FFu) + 1u;
    if (bir > 5 || !dev->bar_addrs[bir] || dev->bar_is_io[bir]) return false;
    uint64_t phys = dev->bar_addrs[bir];
    if (((dev->bars[bir] >> 1) & 3) == 2 && bir < 5) phys |= (uint64_t)dev->bar_addrs[bir + 1] << 32;
    volatile uint32_t *t = (volatile uint32_t *)Mmio_Map(phys + (tbl & ~7u), entries * 16u);
    if (!t) return false;

    uint32_t vector = LAPIC_MSI_VECTOR_BASE + (uint32_t)(irq - MSI_IRQ_FIRST);
    pci_write_config_dword(dev->bus, dev->slot, dev->func, cap, (hdr & 0xFFFFu) | ((((hdr >> 16) | (1u << 14)) & ~(1u << 15)) << 16));   /* off, all masked */
    irq_register_handler(irq, handler);
    for (unsigned i = 1; i < entries; i++) t[i * 4 + 3] |= 1u;               /* every other entry masked */
    t[0] = 0xFEE00000u | ((lapic_id() & 0xFFu) << 12);
    t[1] = 0;
    t[2] = vector;
    t[3] = 0;                                                               /* entry 0 unmasked */
    pci_write_config_dword(dev->bus, dev->slot, dev->func, cap, (hdr & 0xFFFFu) | ((((hdr >> 16) | (1u << 15)) & ~(1u << 14)) << 16)); /* on, unmasked */

    uint32_t cmd = pci_read_config_dword(dev->bus, dev->slot, dev->func, 0x04);
    pci_write_config_dword(dev->bus, dev->slot, dev->func, 0x04, (cmd & 0xFFFFu) | (1u << 10) | (1u << 2));
    char line[80];
    snprintf(line, sizeof line, "[PCI] %02x:%02x.%x MSI-X entry 0 -> vector 0x%02x\n", dev->bus, dev->slot, dev->func, (unsigned)vector);
    serial_puts(line);
    return true;
}

bool pci_msi_enable(const pci_device_t *dev, uint8_t irq, irq_handler_t handler) {
    if (!dev || !handler || irq < MSI_IRQ_FIRST || irq > MSI_IRQ_LAST) return false;
    if (!lapic_init()) return false;
    uint8_t cap = pci_find_cap(dev, 0x05);
    if (!cap) {
        if (pci_msix_enable(dev, irq, handler)) return true;
        char line[80];                                   /* serial_printf drops [PCI] lines */
        snprintf(line, sizeof line, "[PCI] %02x:%02x.%x has neither MSI nor a usable MSI-X\n", dev->bus, dev->slot, dev->func);
        serial_puts(line);
        return false;
    }

    uint32_t hdr = pci_read_config_dword(dev->bus, dev->slot, dev->func, cap);
    uint32_t ctrl = hdr >> 16;
    bool is64 = (ctrl & (1u << 7)) != 0;
    uint32_t vector = LAPIC_MSI_VECTOR_BASE + (uint32_t)(irq - MSI_IRQ_FIRST);

    pci_write_config_dword(dev->bus, dev->slot, dev->func, cap, hdr & ~(1u << 16));      /* MSI off while it is reprogrammed */
    irq_register_handler(irq, handler);
    pci_write_config_dword(dev->bus, dev->slot, dev->func, (uint8_t)(cap + 4), 0xFEE00000u | ((lapic_id() & 0xFFu) << 12));
    if (is64) {
        pci_write_config_dword(dev->bus, dev->slot, dev->func, (uint8_t)(cap + 8), 0);
        pci_write_config_dword(dev->bus, dev->slot, dev->func, (uint8_t)(cap + 12), vector);
    } else {
        pci_write_config_dword(dev->bus, dev->slot, dev->func, (uint8_t)(cap + 8), vector);
    }
    ctrl &= ~(7u << 4);                                                     /* Multiple Message Enable = 1 message */
    ctrl |= 1u;                                                             /* MSI Enable */
    pci_write_config_dword(dev->bus, dev->slot, dev->func, cap, (hdr & 0xFFFFu) | (ctrl << 16));

    uint32_t cmd = pci_read_config_dword(dev->bus, dev->slot, dev->func, 0x04);
    cmd = (cmd & 0xFFFFu) | (1u << 10) | (1u << 2);                         /* INTx off, bus master on (MSI is a memory write); keep status */
    pci_write_config_dword(dev->bus, dev->slot, dev->func, 0x04, cmd);
    char line[80];
    snprintf(line, sizeof line, "[PCI] %02x:%02x.%x MSI -> vector 0x%02x\n", dev->bus, dev->slot, dev->func, (unsigned)vector);
    serial_puts(line);
    return true;
}
