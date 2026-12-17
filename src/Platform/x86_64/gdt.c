/*
 * gdt.c - x86 Global Descriptor Table setup
 *
 * Multiboot2 hands the kernel a machine in 32-bit protected mode but leaves
 * GDTR explicitly undefined - the spec requires the OS image to install its own
 * GDT before it relies on one. Until this ran, the kernel was borrowing GRUB's
 * temporary GDT, which lives in memory the kernel later allocates over. That
 * works right up until the first interrupt fires: the IDT gate's 0x08 selector
 * is resolved against a table that no longer exists, which raises #GP, then
 * #DF, then a triple fault (the machine silently resets).
 *
 * Layout matches the selectors the IDT and boot code already assume:
 *   0x00  null
 *   0x08  ring-0 code, 64-bit (L=1)
 *   0x10  ring-0 data
 *   0x18  ring-3 data   (SYSRET loads SS = STAR[63:48] + 8)
 *   0x20  ring-3 code, 64-bit (SYSRET loads CS = STAR[63:48] + 16)
 *   0x28  TSS (a 16-byte system descriptor): the kernel stack a ring-3 interrupt or fault lands on
 */

#include "gdt.h"

#include <stdint.h>

typedef struct __attribute__((packed)) {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  granularity; /* high nibble = flags, low nibble = limit[19:16] */
    uint8_t  base_high;
} gdt_entry_t;

typedef struct __attribute__((packed)) {
    uint16_t limit;
    uint64_t base;
} gdt_ptr_t;

typedef struct __attribute__((packed)) {
    uint32_t reserved0;
    uint64_t rsp[3];            /* RSP0..RSP2 */
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
} tss_t;

static gdt_entry_t g_gdt[7];     /* null, kcode, kdata, udata, ucode, TSS (two slots) */
static tss_t g_tss;
static uint8_t g_ist1_stack[16384] __attribute__((aligned(16)));   /* double fault, NMI, machine check: a corrupt kernel stack must not turn them into a triple fault */
static uint8_t g_rsp0_stack[16384] __attribute__((aligned(16)));    /* ring-3 interrupts and faults land here */
static gdt_ptr_t g_gdt_ptr;

static void gdt_set_gate(int index, uint32_t base, uint32_t limit,
                         uint8_t access, uint8_t flags) {
    g_gdt[index].base_low    = (uint16_t)(base & 0xFFFF);
    g_gdt[index].base_mid    = (uint8_t)((base >> 16) & 0xFF);
    g_gdt[index].base_high   = (uint8_t)((base >> 24) & 0xFF);
    g_gdt[index].limit_low   = (uint16_t)(limit & 0xFFFF);
    g_gdt[index].granularity = (uint8_t)(((limit >> 16) & 0x0F) | (flags & 0xF0));
    g_gdt[index].access      = access;
}

void gdt_init(void) {
    /* 0x9A = present, ring 0, code, executable, readable
     * 0x92 = present, ring 0, data, writable
     * 0xA0 = 4 KiB granularity + L (64-bit code); data uses 0xC0 (L/D ignored) */
    gdt_set_gate(0, 0, 0x00000, 0x00, 0x00);
    gdt_set_gate(1, 0, 0xFFFFF, 0x9A, 0xA0);
    gdt_set_gate(2, 0, 0xFFFFF, 0x92, 0xC0);
    gdt_set_gate(3, 0, 0xFFFFF, 0xF2, 0xC0);     /* ring-3 data: present, DPL 3, writable */
    gdt_set_gate(4, 0, 0xFFFFF, 0xFA, 0xA0);     /* ring-3 code, 64-bit: present, DPL 3, executable, readable, L=1 */

    /* the TSS descriptor: type 0x9 (available 64-bit TSS), present, DPL 0; base spans 64 bits */
    g_tss.rsp[0] = (uint64_t)(uintptr_t)&g_rsp0_stack[sizeof g_rsp0_stack];
    g_tss.ist[0] = (uint64_t)(uintptr_t)&g_ist1_stack[sizeof g_ist1_stack];
    g_tss.iomap_base = sizeof(tss_t);            /* no I/O permission bitmap: ring 3 gets no ports */
    {
        uint64_t base = (uint64_t)(uintptr_t)&g_tss; uint32_t limit = sizeof(tss_t) - 1;
        gdt_set_gate(5, (uint32_t)base, limit, 0x89, 0x00);
        uint32_t* hi = (uint32_t*)&g_gdt[6];
        hi[0] = (uint32_t)(base >> 32); hi[1] = 0;
    }

    g_gdt_ptr.limit = (uint16_t)(sizeof(g_gdt) - 1);
    g_gdt_ptr.base  = (uint64_t)(uintptr_t)&g_gdt[0];

    /* Load the table, then reload every segment register. CS can only be
     * changed by a far transfer, so use a far return to our own label. */
    __asm__ volatile(
        "lgdt %0\n\t"
        "pushq $0x08\n\t"
        "leaq 1f(%%rip), %%rax\n\t"
        "pushq %%rax\n\t"
        "lretq\n\t"
        "1:\n\t"
        "mov $0x10, %%ax\n\t"
        "mov %%ax, %%ds\n\t"
        "mov %%ax, %%es\n\t"
        "mov %%ax, %%fs\n\t"
        "mov %%ax, %%gs\n\t"
        "mov %%ax, %%ss\n\t"
        :
        : "m"(g_gdt_ptr)
        : "rax", "memory");

    __asm__ volatile("ltr %%ax" : : "a"((uint16_t)0x28));
}

uint64_t tss_rsp0_top(void) { return g_tss.rsp[0]; }
void tss_set_rsp0(uint64_t top) { g_tss.rsp[0] = top; }      /* each process's own kernel stack */
