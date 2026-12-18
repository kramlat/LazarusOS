/*
 * ioapic.c - I/O APIC routing of the ISA interrupt lines (see ioapic.h)
 *
 * An IOAPIC is two registers in memory: IOREGSEL (+0x00) picks a register, IOWIN (+0x10) reads or writes it. Register 1 holds the
 * number of redirection entries; entry n is the pair of registers 0x10 + 2n (vector, delivery, polarity, trigger, mask) and
 * 0x11 + 2n (destination APIC id in bits 24-31).
 */
#include "ioapic.h"
#include "acpi.h"
#include "lapic.h"
#include "pic.h"
#include "Platform/x86_64/mmio.h"
#include "System71StdLib.h"
#include <stdio.h>

#define IOAPIC_MASKED   (1u << 16)
#define IOAPIC_LEVEL    (1u << 15)
#define IOAPIC_ACTLOW   (1u << 13)

typedef struct { volatile uint32_t *regs; uint32_t gsi_base, count; } ioapic_t;

static ioapic_t g_io[ACPI_MAX_IOAPICS];
static uint32_t g_io_count;
static bool g_active;
static uint16_t g_owned;                /* ISA lines currently delivered by an IOAPIC */

static uint32_t io_read(const ioapic_t *a, uint32_t reg) { a->regs[0] = reg; return a->regs[4]; }
static void io_write(const ioapic_t *a, uint32_t reg, uint32_t v) { a->regs[0] = reg; a->regs[4] = v; }

static void log_line(const char *s) { serial_puts(s); }   /* serial_printf drops [APIC] */

/* The global interrupt an ISA line arrives on, with its polarity and trigger (ISA default: edge, active high). */
static uint32_t isa_gsi(uint8_t irq, uint32_t *flags_out) {
    const acpi_info_t *a = acpi_get();
    uint32_t flags = 0;
    uint32_t gsi = irq;
    if (a) for (uint32_t i = 0; i < a->iso_count; i++) {
        if (a->iso[i].source == irq) { gsi = a->iso[i].gsi; flags = a->iso[i].flags; break; }
    }
    uint32_t pol = flags & 3u, trig = (flags >> 2) & 3u, bits = 0;
    if (a && irq == a->sci_irq) {                                   /* the SCI: level, active low unless an override says otherwise */
        if (pol == 0) pol = 3;
        if (trig == 0) trig = 3;
    }
    if (pol == 3) bits |= IOAPIC_ACTLOW;
    if (trig == 3) bits |= IOAPIC_LEVEL;
    *flags_out = bits;
    return gsi;
}

static const ioapic_t *ioapic_for(uint32_t gsi, uint32_t *pin) {
    for (uint32_t i = 0; i < g_io_count; i++) {
        if (gsi >= g_io[i].gsi_base && gsi < g_io[i].gsi_base + g_io[i].count) { *pin = gsi - g_io[i].gsi_base; return &g_io[i]; }
    }
    return NULL;
}

bool ioapic_init(void) {
    const acpi_info_t *a = acpi_get();
    if (g_active) return true;
    if (!a || !a->ioapic_count || !lapic_ready()) { log_line("[APIC] no IOAPIC in use: the 8259 delivers every line\n"); return false; }
    char line[120];
    for (uint32_t i = 0; i < a->ioapic_count && g_io_count < ACPI_MAX_IOAPICS; i++) {
        ioapic_t *io = &g_io[g_io_count];
        io->regs = (volatile uint32_t *)Mmio_Map(a->ioapic[i].addr, 0x20);
        if (!io->regs) continue;
        io->gsi_base = a->ioapic[i].gsi_base;
        io->count = ((io_read(io, 1) >> 16) & 0xFFu) + 1u;
        for (uint32_t p = 0; p < io->count; p++) {                    /* start with every entry masked: firmware may have left some on */
            io_write(io, 0x10 + 2 * p, IOAPIC_MASKED);
            io_write(io, 0x11 + 2 * p, 0);
        }
        snprintf(line, sizeof line, "[APIC] IOAPIC id %u: %u inputs from GSI %u\n", a->ioapic[i].id, (unsigned)io->count, (unsigned)io->gsi_base);
        log_line(line);
        g_io_count++;
    }
    g_active = g_io_count > 0;
    return g_active;
}

bool ioapic_active(void) { return g_active; }
bool ioapic_owns(uint8_t irq) { return irq < 16 && (g_owned & (1u << irq)) != 0; }

bool ioapic_route(uint8_t irq) {
    if (!g_active || irq >= 16 || irq == 2) return false;           /* 2 is the 8259 cascade, never a device */
    uint32_t flags, pin, gsi = isa_gsi(irq, &flags);
    const ioapic_t *io = ioapic_for(gsi, &pin);
    if (!io) return false;
    pic_mask_irq(irq);                                              /* never delivered twice */
    io_write(io, 0x11 + 2 * pin, (lapic_id() & 0xFFu) << 24);
    io_write(io, 0x10 + 2 * pin, (0x20u + irq) | flags);           /* fixed delivery, physical destination, unmasked */
    g_owned |= (uint16_t)(1u << irq);
    char line[96];
    snprintf(line, sizeof line, "[APIC] ISA IRQ %u -> GSI %u (%s, %s)\n", irq, (unsigned)gsi,
             (flags & IOAPIC_LEVEL) ? "level" : "edge", (flags & IOAPIC_ACTLOW) ? "low" : "high");
    log_line(line);
    return true;
}

bool ioapic_route_gsi(uint32_t gsi, uint8_t vector, bool level, bool low) {
    uint32_t pin;
    const ioapic_t *io = g_active ? ioapic_for(gsi, &pin) : NULL;
    if (!io) return false;
    io_write(io, 0x11 + 2 * pin, (lapic_id() & 0xFFu) << 24);
    io_write(io, 0x10 + 2 * pin, vector | (level ? IOAPIC_LEVEL : 0u) | (low ? IOAPIC_ACTLOW : 0u));
    return true;
}

void ioapic_mask(uint8_t irq) {
    if (!ioapic_owns(irq)) return;
    uint32_t flags, pin, gsi = isa_gsi(irq, &flags);
    const ioapic_t *io = ioapic_for(gsi, &pin);
    if (io) io_write(io, 0x10 + 2 * pin, io_read(io, 0x10 + 2 * pin) | IOAPIC_MASKED);
}

void ioapic_fallback(void) {
    uint16_t owned = g_owned;
    for (uint8_t irq = 0; irq < 16; irq++) if (owned & (1u << irq)) ioapic_mask(irq);
    g_owned = 0;
    g_active = false;
    for (uint8_t irq = 0; irq < 16; irq++) if (owned & (1u << irq)) pic_unmask_irq(irq);
    if (owned & 0xFF00u) pic_unmask_irq(2);                       /* the slave 8259's lines need the cascade */
    log_line("[APIC] IOAPIC did not deliver: back to the 8259\n");
}
