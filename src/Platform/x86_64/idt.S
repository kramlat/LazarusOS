/*
 * idt.S - x86_64 IRQ and exception stubs
 *
 * Long-mode frames always push SS:RSP:RFLAGS:CS:RIP, error code or not, and
 * there is no pusha. Each stub normalises to <vector, error code>, saves the
 * caller-saved GPRs (the C handlers follow the SysV ABI, so callee-saved
 * registers survive on their own), and keeps the stack 16-byte aligned at calls.
 */
    .section .text
    .code64

.macro IRQ n
    .globl irq\n
irq\n:
    pushq $\n
    jmp irq_common
.endm
    IRQ 0
    IRQ 1
    IRQ 2
    IRQ 3
    IRQ 4
    IRQ 5
    IRQ 6
    IRQ 7
    IRQ 8
    IRQ 9
    IRQ 10
    IRQ 11
    IRQ 12
    IRQ 13
    IRQ 14
    IRQ 15
    /* MSI lines (IRQ numbers 16-31, IDT vectors 0x40-0x4F): delivered by the local APIC, see lapic.h */
    IRQ 16
    IRQ 17
    IRQ 18
    IRQ 19
    IRQ 20
    IRQ 21
    IRQ 22
    IRQ 23
    IRQ 24
    IRQ 25
    IRQ 26
    IRQ 27
    IRQ 28
    IRQ 29
    IRQ 30
    IRQ 31

.macro PUSH_VOLATILE
    pushq %rax
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
.endm
.macro POP_VOLATILE
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rax
.endm

irq_common:
    PUSH_VOLATILE                   /* 9 regs + irq number = 80 bytes; entry rsp was 8 mod 16 -> aligned */
    movq 72(%rsp), %rdi             /* irq number */
    movq 88(%rsp), %rsi             /* the interrupted code segment: RPL 3 = a user process was running */
    movq %rsp, %rax                 /* keep the old rsp on the (re-aligned) stack: no callee-saved reg clobbered */
    andq $-16, %rsp
    subq $8, %rsp
    pushq %rax
    call irq_dispatch
    popq %rax
    movq %rax, %rsp
    POP_VOLATILE
    addq $8, %rsp                   /* drop irq number */
    iretq

    .globl isr_default
isr_default:
    iretq

.macro EXC_NOERR vec
    .globl exc\vec
exc\vec:
    pushq $0
    pushq $\vec
    jmp exc_common
.endm
.macro EXC_ERR vec
    .globl exc\vec
exc\vec:
    pushq $\vec
    jmp exc_common
.endm
    EXC_NOERR 0
    EXC_NOERR 1
    EXC_NOERR 2
    EXC_NOERR 3
    EXC_NOERR 4
    EXC_NOERR 5
    EXC_NOERR 6
    EXC_NOERR 7
    EXC_ERR   8
    EXC_NOERR 9
    EXC_ERR   10
    EXC_ERR   11
    EXC_ERR   12
    EXC_ERR   13
    EXC_ERR   14
    EXC_NOERR 15
    EXC_NOERR 16
    EXC_ERR   17
    EXC_NOERR 18
    EXC_NOERR 19

exc_common:
    /* stack: [vector][error][rip][cs][rflags][rsp][ss]; fatal path, never returns,
     * so nothing needs saving - just hand the three values to C. */
    movq 0(%rsp), %rdi              /* vector */
    movq 8(%rsp), %rsi              /* error code */
    movq 16(%rsp), %rdx             /* faulting rip */
    movq 24(%rsp), %rcx             /* cs: its low two bits are the privilege level the fault came from */
    andq $-16, %rsp
    call exception_dispatch
    cli
1:  hlt
    jmp 1b

    .section .note.GNU-stack,"",@progbits
