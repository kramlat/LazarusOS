/*
 * idt.c - x86 Interrupt Descriptor Table setup
 */

#include "idt.h"
#include "Platform/x86_64/usermode.h"
#include "crash.h"
#include "pic.h"
#include "lapic.h"
#include "ioapic.h"
#include "Platform/include/serial.h"

#include <stdint.h>
#include "Platform/x86_64/idt.h"

static irq_handler_t g_irq_handlers[32] = {0};   /* 0-15: the 8259 lines; 16-31: MSI lines (lapic.h) */

typedef struct __attribute__((packed)) {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t zero;
} idt_entry_t;   /* 16 bytes in long mode */

typedef struct __attribute__((packed)) {
    uint16_t limit;
    uint64_t base;
} idt_ptr_t;



static void (*const g_exception_stubs[20])(void) = {
    exc0,  exc1,  exc2,  exc3,  exc4,  exc5,  exc6,  exc7,  exc8,  exc9,
    exc10, exc11, exc12, exc13, exc14, exc15, exc16, exc17, exc18, exc19
};

static const char *const g_exception_names[20] = {
    "divide error", "debug", "NMI", "breakpoint",
    "overflow", "BOUND range exceeded", "invalid opcode", "device not available",
    "double fault", "coprocessor segment overrun", "invalid TSS",
    "segment not present", "stack-segment fault", "general protection fault",
    "page fault", "reserved", "x87 FP exception", "alignment check",
    "machine check", "SIMD FP exception"
};

static idt_entry_t g_idt[256];
static idt_ptr_t g_idt_ptr;

static void idt_set_gate(uint8_t vector, void (*handler)(void)) {
    uintptr_t addr = (uintptr_t)handler;
    g_idt[vector].offset_low = (uint16_t)(addr & 0xFFFF);
    g_idt[vector].selector = 0x08; /* Kernel code segment */
    g_idt[vector].ist = 0;
    g_idt[vector].type_attr = 0x8E; /* present, ring 0, 64-bit interrupt gate */
    g_idt[vector].offset_mid = (uint16_t)((addr >> 16) & 0xFFFF);
    g_idt[vector].offset_high = (uint32_t)(addr >> 32);
    g_idt[vector].zero = 0;
}

void idt_init(void) {
    for (int i = 0; i < 256; i++) {
        idt_set_gate((uint8_t)i, isr_default);
    }

    /* Real handlers for the CPU exceptions so a fault is reported rather than
     * silently triple-faulting the machine. */
    for (int i = 0; i < 20; i++) {
        idt_set_gate((uint8_t)i, g_exception_stubs[i]);
    }

    g_idt[2].ist = 1; g_idt[8].ist = 1; g_idt[18].ist = 1;      /* NMI, double fault, machine check run on the IST1 stack */
    idt_set_gate(0x20, irq0);
    idt_set_gate(0x21, irq1);
    idt_set_gate(0x22, irq2);
    idt_set_gate(0x23, irq3);
    idt_set_gate(0x24, irq4);
    idt_set_gate(0x25, irq5);
    idt_set_gate(0x26, irq6);
    idt_set_gate(0x27, irq7);
    idt_set_gate(0x28, irq8);
    idt_set_gate(0x29, irq9);
    idt_set_gate(0x2A, irq10);
    idt_set_gate(0x2B, irq11);
    idt_set_gate(0x2C, irq12);
    idt_set_gate(0x2D, irq13);
    idt_set_gate(0x2E, irq14);
    idt_set_gate(0x2F, irq15);
    {
        static void (*const msi_stubs[LAPIC_MSI_LINES])(void) = {
            irq16, irq17, irq18, irq19, irq20, irq21, irq22, irq23, irq24, irq25, irq26, irq27, irq28, irq29, irq30, irq31
        };
        for (int i = 0; i < LAPIC_MSI_LINES; i++) idt_set_gate((uint8_t)(LAPIC_MSI_VECTOR_BASE + i), msi_stubs[i]);
    }

    g_idt_ptr.limit = (uint16_t)(sizeof(g_idt) - 1);
    g_idt_ptr.base = (uint64_t)(uintptr_t)&g_idt[0];

    __asm__ volatile("lidt %0" : : "m"(g_idt_ptr));
}

void idt_enable_interrupts(void) {
    __asm__ volatile("sti");
}

/* Emit an 8-digit hex value without going through serial_printf.
 * A crash report that can be silenced by a log-level filter is worthless, and
 * serial_printf runs the whole SystemLog classification path - far too much
 * machinery to trust from inside a fault handler. */
static void emit_hex32(uint64_t value) {
    static const char digits[] = "0123456789ABCDEF";
    char buf[19];
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 0; i < 16; i++) {
        buf[2 + i] = digits[(value >> ((15 - i) * 4)) & 0xF];
    }
    buf[18] = '\0';
    serial_puts(buf);
}



void exception_dispatch(uint64_t vector, uint64_t error_code, uint64_t eip, uint64_t cs) {
    if ((cs & 3) == 3) user_fault(vector, error_code, eip);          /* a user process faulted: end it, keep the system */
    serial_puts("\n*** CPU EXCEPTION: ");
    serial_puts((vector < 20) ? g_exception_names[(int)vector] : "unknown");
    serial_puts(" (vector ");
    emit_hex32(vector);
    serial_puts(")\n    eip=");
    emit_hex32(eip);
    serial_puts(" err=");
    emit_hex32(error_code);

    if (vector == 14) { /* page fault - CR2 holds the offending address */
        uint64_t cr2 = 0;
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        serial_puts(" cr2=");
        emit_hex32(cr2);
    }

    /* Not recoverable: returning would re-execute the faulting instruction and
     * livelock. Halt so the report above survives instead of being buried under
     * a triple-fault reset. */
    serial_puts("\n    halted.\n");

    /* Sad Sun: the two codes come from here - the vector, and the low 32 bits of
     * the faulting address. */
    SystemFault((uint32_t)vector, (uint32_t)eip);
}



void irq_dispatch(uint64_t irq, uint64_t cs) {
    /* Announce each line once, then never again.
     *
     * This previously also logged every 1000th interrupt, forever. serial_puts
     * busy-waits on the UART at 38400 baud - roughly a quarter of a millisecond
     * per character - so a ~20 character line stalls the handler for several
     * milliseconds. Doing that from interrupt context at a 1 kHz tick rate
     * steals a large slice of every second and makes the UI visibly stutter.
     * Diagnostics that cost more than the work they measure do not belong on
     * the interrupt path. */
    static uint16_t announced = 0;
    if (irq < 16 && !(announced & (1u << irq))) {
        announced |= (uint16_t)(1u << irq);
        serial_puts("[IRQ] line active\n");
    }
    if (irq < 32 && g_irq_handlers[irq]) {
        g_irq_handlers[irq]((uint8_t)irq);
    }
    if (irq >= 16 || ioapic_owns((uint8_t)irq)) { lapic_eoi(); return; }   /* MSI and IOAPIC lines: the local APIC takes the EOI */
    pic_send_eoi((uint8_t)irq);
    if (irq == 0 && (cs & 3) == 3) Sched_Tick();       /* the timer fired in ring 3: the running process may have used its slice */
}

void irq_register_handler(uint8_t irq, irq_handler_t handler) {
    if (irq < 32) {
        g_irq_handlers[irq] = handler;
    }
}

/* Unmask a legacy (ISA) line wherever it is delivered: through the IOAPIC when one is in use, else the 8259. */
void irq_unmask(uint8_t irq) {
    if (irq >= 16) return;
    if (ioapic_active() && ioapic_route(irq)) return;
    pic_unmask_irq(irq);
    if (irq >= 8) pic_unmask_irq(2);                                    /* the slave 8259 needs the cascade */
}

void irq_mask(uint8_t irq) {
    if (irq >= 16) return;
    if (ioapic_owns(irq)) ioapic_mask(irq);
    else pic_mask_irq(irq);
}

void irq_unregister_handler(uint8_t irq) {
    if (irq < 32) {
        g_irq_handlers[irq] = 0;
    }
}
