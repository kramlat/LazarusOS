/* RISC-V 64 kernel stub: proves the boot path (OpenSBI -> _start -> C) and reports what the firmware handed over. */
#include <stdint.h>
#include "uart.h"

void kmain(uint64_t hartid, uint64_t dtb);

void kmain(uint64_t hartid, uint64_t dtb) {
    uart_init();
    uart_puts("[RISCV64] ==========================================================\n");
    uart_puts("[RISCV64] System 7.1 Portable - RISC-V 64 Boot\n");
    uart_puts("[RISCV64] ==========================================================\n");
    uart_puts("[RISCV64] boot hart "); uart_put_hex(hartid); uart_puts("\n");
    uart_puts("[RISCV64] device tree at "); uart_put_hex(dtb); uart_puts("\n");

    uint64_t sstatus;
    __asm__ volatile("csrr %0, sstatus" : "=r"(sstatus));
    uart_puts("[RISCV64] running in S-mode, sstatus "); uart_put_hex(sstatus); uart_puts("\n");

    uart_puts("[KERNEL] Core boot sequence successful - entering idle loop\n");
    for (;;) __asm__ volatile("wfi");
}
