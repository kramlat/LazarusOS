/*
 * lapic.c - the boot CPU's local APIC, as the target of message-signalled interrupts
 *
 * UEFI hands over with the local APIC enabled (the 8259's interrupts reach the CPU through its LINT0 pin in
 * "virtual wire" mode), so nothing here may disturb the LVT entries: the timer and PS/2 keep working exactly
 * as before. All this module does is make sure the APIC is software-enabled (the spurious-vector register),
 * learn its id for MSI addresses, and send end-of-interrupt for the MSI vectors.
 *
 * Both register interfaces are handled: xAPIC (memory-mapped page, usually 0xFEE00000) and x2APIC (MSRs),
 * which firmware turns on for some CPUs and which cannot be turned back off without a reset.
 */
#include "lapic.h"
#include "Platform/x86_64/mmio.h"
#include "System71StdLib.h"
#include <stdio.h>

#define IA32_APIC_BASE  0x1B
#define APIC_BASE_ENABLE (1ull << 11)
#define APIC_BASE_X2APIC (1ull << 10)

#define LAPIC_REG_ID   0x020
#define LAPIC_REG_EOI  0x0B0
#define LAPIC_REG_SVR  0x0F0
#define LAPIC_REG_LVT_TIMER   0x320
#define LAPIC_REG_LVT_THERMAL 0x330
#define LAPIC_REG_LVT_PERF    0x340
#define LAPIC_REG_LVT_ERROR   0x370
#define LAPIC_LVT_MASKED      (1u << 16)

static volatile uint32_t *g_lapic;      /* xAPIC register page; NULL in x2APIC mode */
static bool g_x2apic;
static bool g_ready;

static inline uint64_t rdmsr(uint32_t m) { uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(m)); return ((uint64_t)hi << 32) | lo; }
static inline void wrmsr(uint32_t m, uint64_t v) { __asm__ volatile("wrmsr" :: "c"(m), "a"((uint32_t)v), "d"((uint32_t)(v >> 32))); }

static uint32_t lapic_read(uint32_t reg) {
    if (g_x2apic) return (uint32_t)rdmsr(0x800 + (reg >> 4));
    return g_lapic[reg / 4];
}

static void lapic_write(uint32_t reg, uint32_t v) {
    if (g_x2apic) { wrmsr(0x800 + (reg >> 4), v); return; }
    g_lapic[reg / 4] = v;
}

bool lapic_init(void) {
    if (g_ready) return true;
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1), "c"(0));
    if (!(d & (1u << 9))) { serial_puts("[APIC] no local APIC: MSI unavailable\n"); return false; }

    uint64_t base = rdmsr(IA32_APIC_BASE);
    if (!(base & APIC_BASE_ENABLE)) {                  /* globally off: the PIC talks to the CPU directly; leave it that way */
        serial_puts("[APIC] local APIC disabled by firmware: MSI unavailable\n");
        return false;
    }
    g_x2apic = (base & APIC_BASE_X2APIC) != 0;
    if (!g_x2apic) {
        g_lapic = (volatile uint32_t *)Mmio_Map(base & 0xFFFFFF000ull, 0x1000);    /* uncached window */
        if (!g_lapic) { serial_puts("[APIC] cannot map the local APIC: MSI unavailable\n"); return false; }
    }

    /* Mask the local sources the firmware may have left armed (its APIC timer above all): with interrupts on, one of those would arrive
     * on a vector nobody acknowledges, and an unacknowledged vector blocks every MSI of the same or lower priority. LINT0/LINT1 stay as
     * they are: LINT0 is how the 8259's timer reaches the CPU. */
    lapic_write(LAPIC_REG_LVT_TIMER, lapic_read(LAPIC_REG_LVT_TIMER) | LAPIC_LVT_MASKED);
    lapic_write(LAPIC_REG_LVT_THERMAL, lapic_read(LAPIC_REG_LVT_THERMAL) | LAPIC_LVT_MASKED);
    lapic_write(LAPIC_REG_LVT_PERF, lapic_read(LAPIC_REG_LVT_PERF) | LAPIC_LVT_MASKED);
    lapic_write(LAPIC_REG_LVT_ERROR, lapic_read(LAPIC_REG_LVT_ERROR) | LAPIC_LVT_MASKED);

    uint32_t svr = lapic_read(LAPIC_REG_SVR);
    if (!(svr & 0x100)) lapic_write(LAPIC_REG_SVR, (svr & ~0xFFu) | 0x100 | LAPIC_SPURIOUS_VECTOR);   /* software-enable */
    g_ready = true;
    char line[96];                                       /* serial_printf drops lines whose tag it does not know */
    snprintf(line, sizeof line, "[APIC] local APIC id %u (%s), SVR was 0x%08x\n", (unsigned)lapic_id(), g_x2apic ? "x2APIC" : "xAPIC", svr);
    serial_puts(line);
    return true;
}

bool lapic_ready(void) { return g_ready; }

uint32_t lapic_id(void) {
    if (!g_ready) return 0;
    return g_x2apic ? lapic_read(LAPIC_REG_ID) : (lapic_read(LAPIC_REG_ID) >> 24);
}

void lapic_eoi(void) {
    if (g_ready) lapic_write(LAPIC_REG_EOI, 0);
}
