/* pict_blob.S - embeds PICT -16506, the smiling sun the startup card shows (build/startup_sun.pict). */
    .section .rdata,"dr"
    .balign 16
    .globl lz_pict_start
lz_pict_start:
    .incbin PICT_PATH
    .globl lz_pict_end
lz_pict_end:
    .byte 0
