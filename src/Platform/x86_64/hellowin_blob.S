/* hellowin_blob.S - tests/user/hellowin.c as an LO64 PEF, embedded only when built with SEED_HELLO=1 (launcher test). */
    .section .rodata
    .align 16
    .globl hellowin_pef
hellowin_pef:
    .incbin "build/lib/HelloWin.pef"
    .globl hellowin_pef_end
hellowin_pef_end:
    .section .note.GNU-stack,"",@progbits
