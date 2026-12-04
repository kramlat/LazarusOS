/* userhello_blob.S - the first ring-3 program (tests/user/userhello.c as an LO64 PEF), embedded for the
 * user-mode self-test until programs come from files. */
    .section .rodata
    .align 16
    .globl userhello_pef
userhello_pef:
    .incbin "build/lib/UserHello.pef"
    .globl userhello_pef_end
userhello_pef_end:
    .section .note.GNU-stack,"",@progbits
