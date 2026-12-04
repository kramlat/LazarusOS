/*
 * platform_boot.S - x86_64 kernel entry (called by the LazarusOS EFI loader)
 *
 * Contract with efi/bootx86_64.c: long mode, interrupts off, rdi = Multiboot2
 * magic, rsi = pointer to the Multiboot2-format info block (below 4 GiB).
 * Firmware's page tables and GDT are still live but live in memory this kernel
 * is free to overwrite later, so the first job is to switch to our own paging
 * (identity map of the low 4 GiB, 2 MiB pages) before anything can reuse them.
 */
    .section .text
    .code64
    .globl _start
_start:
    cli
    cld
    movq %rdi, %r12                 /* magic  (callee-saved across the calls below) */
    movq %rsi, %r13                 /* info   */
    leaq stack_top(%rip), %rsp

    /* Early COM1 marker, before anything C runs. */
    movw $0x3F8, %dx
    movb $'B', %al; outb %al, %dx
    movb $'O', %al; outb %al, %dx
    movb $'O', %al; outb %al, %dx
    movb $'T', %al; outb %al, %dx
    movb $'\n', %al; outb %al, %dx

    /* PML4[0] -> PDPT; PDPT[0..3] -> four PDs; each PD entry maps 2 MiB. */
    leaq pml4(%rip), %rdi
    leaq pdpt(%rip), %rax
    orq  $3, %rax
    movq %rax, (%rdi)

    leaq pdpt(%rip), %rdi
    leaq pd(%rip), %rax
    orq  $3, %rax
    movl $4, %ecx
1:  movq %rax, (%rdi)
    addq $8, %rdi
    addq $4096, %rax
    decl %ecx
    jnz  1b

    leaq pd(%rip), %rdi
    movq $0x83, %rax                /* present | write | page-size(2 MiB) */
    movl $2048, %ecx
2:  movq %rax, (%rdi)
    addq $8, %rdi
    addq $0x200000, %rax
    decl %ecx
    jnz  2b

    leaq pml4(%rip), %rax
    movq %rax, %cr3

    /* Enable SSE: the compiler emits SSE for doubles and block moves. UEFI usually
     * leaves it on, but a kernel must not depend on that. */
    movq %cr0, %rax
    andq $~4, %rax                  /* CR0.EM = 0 */
    orq  $2, %rax                   /* CR0.MP = 1 */
    movq %rax, %cr0
    movq %cr4, %rax
    orq  $0x600, %rax               /* OSFXSR | OSXMMEXCPT */
    movq %rax, %cr4

    pushq $0
    popfq

    movl %r12d, %edi                /* boot_main(uint32_t magic, uint32_t *info) */
    movq %r13, %rsi
    call boot_main

hang:
    cli
    hlt
    jmp hang

    .section .bss
    .align 4096
pml4:   .space 4096
pdpt:   .space 4096
pd:     .space 4096*4
    .align 16
stack_bottom:
    .space 65536
stack_top:

    .section .note.GNU-stack,"",@progbits
