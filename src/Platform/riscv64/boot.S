/*
 * boot.S - RISC-V 64 entry for the QEMU virt machine.
 *
 * OpenSBI (M-mode firmware) jumps here in S-mode with a0 = hart id and a1 = the device tree blob. Every hart arrives; only the
 * boot hart (hart 0 after the lottery below) goes on, the others park until SMP bring-up exists.
 */
    .section .text.boot, "ax"
    .globl _start
_start:
    .option push
    .option norelax
    la gp, __global_pointer$
    .option pop
    csrw sie, zero                   /* no interrupts until there is a trap handler */
    csrw satp, zero                  /* the kernel runs on physical addresses for now */

    /* One hart wins and clears .bss; the rest wait in wfi. */
    la t0, boot_hart_taken
    li t1, 1
    amoswap.w t1, t1, (t0)
    bnez t1, park

    la t0, __bss_start
    la t1, __bss_end
1:  bgeu t0, t1, 2f
    sd zero, 0(t0)
    addi t0, t0, 8
    j 1b
2:  la sp, __stack_top
    call kmain                       /* kmain(hartid = a0, dtb = a1) */
park:
    wfi
    j park

    .section .data
    .balign 4
boot_hart_taken:
    .word 0
