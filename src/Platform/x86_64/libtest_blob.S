/* libtest_blob.S - tests/user/libtest.c as an LO64 PEF, embedded for the user-mode self-test of the shared libraries. */
    .section .rodata
    .align 16
    .globl libtest_pef
libtest_pef:
    .incbin "lib/LibTest.pef"
    .globl libtest_pef_end
libtest_pef_end:
    .section .note.GNU-stack,"",@progbits
