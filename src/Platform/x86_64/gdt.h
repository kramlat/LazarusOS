/*
 * gdt.h - x86 Global Descriptor Table setup
 */

#ifndef PLATFORM_X86_GDT_H
#define PLATFORM_X86_GDT_H
#include <stdint.h>

/* Install the kernel's own GDT and reload all segment registers.
 * Must run before idt_init() - the IDT's gate selectors are resolved against
 * whatever GDT is live when an interrupt fires. */
void gdt_init(void);

/* The top of the kernel stack the CPU switches to when an interrupt or fault arrives from ring 3. */
uint64_t tss_rsp0_top(void);
void tss_set_rsp0(uint64_t top);

#define GDT_KCODE 0x08
#define GDT_KDATA 0x10
#define GDT_UDATA (0x18 | 3)
#define GDT_UCODE (0x20 | 3)

#endif /* PLATFORM_X86_GDT_H */
