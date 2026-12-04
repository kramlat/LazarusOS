/*
 * usermode.S - entering ring 3, and the SYSCALL entry point
 *
 * user_enter(entry, user_rsp, arg, cr3): switches to the process's page tables and drops to ring 3 with an
 * iretq; it "returns" (as an int) when the process makes the exit system call or faults, through user_return.
 * syscall_entry is LSTAR: SYSCALL arrives with rcx = user rip, r11 = user rflags, rax = the call number, and
 * the arguments in rdi, rsi, rdx, r10, r8, r9 (the Linux register convention). Interrupts stay off
 * (SFMASK clears IF) for the whole call; the kernel stack is the dedicated one below.
 */
    .section .text
    .code64

    .globl user_enter
user_enter:
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, kctx_rsp(%rip)
    movq %cr3, %rax
    movq %rax, kctx_cr3(%rip)
    movq %rdi, %r8                  /* entry */
    movq %rdx, %rdi                 /* the process's first argument */
    movq %rcx, %cr3                 /* its address space (the kernel half is the same in all of them) */
    movw $0x1B, %ax                 /* ring-3 data selector for ds/es */
    movw %ax, %ds
    movw %ax, %es
    pushq $0x1B                     /* ss */
    pushq %rsi                      /* user rsp */
    pushq $0x202                    /* rflags: IF set */
    pushq $0x23                     /* cs: ring-3 64-bit code */
    pushq %r8                       /* rip */
    xorl %eax, %eax
    xorl %ebx, %ebx
    xorl %ecx, %ecx
    xorl %edx, %edx
    xorl %esi, %esi
    xorl %ebp, %ebp
    xorl %r8d, %r8d
    xorl %r9d, %r9d
    xorl %r10d, %r10d
    xorl %r11d, %r11d
    xorl %r12d, %r12d
    xorl %r13d, %r13d
    xorl %r14d, %r14d
    xorl %r15d, %r15d
    iretq

    .globl user_return
user_return:                         /* edi = status; never returns to its caller, returns from user_enter */
    movq kctx_cr3(%rip), %rax
    movq %rax, %cr3
    movq kctx_rsp(%rip), %rsp
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movl %edi, %eax
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx
    ret

    .globl syscall_entry
syscall_entry:
    movq %rsp, usr_rsp(%rip)
    movq syscall_kstack_top(%rip), %rsp
    pushq usr_rsp(%rip)
    pushq %rcx
    pushq %r11
    pushq %r9
    pushq %r8
    pushq %r10
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rax
    movq %rsp, %rdi                 /* the saved registers: rax, rdi, rsi, rdx, r10, r8, r9 */
    call syscall_dispatch
    movq %rax, (%rsp)               /* the result goes back in rax */
    popq %rax
    addq $48, %rsp                  /* rdi rsi rdx r10 r8 r9: not restored */
    popq %r11
    popq %rcx
    popq %rsp
    sysretq

    .section .data
    .align 8
    .globl syscall_kstack_top
syscall_kstack_top: .quad 0
kctx_rsp: .quad 0
kctx_cr3: .quad 0
usr_rsp:  .quad 0

    .section .note.GNU-stack,"",@progbits
