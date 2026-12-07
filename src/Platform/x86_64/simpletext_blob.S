/* simpletext_blob.S - SimpleText's resource fork (its icons, BNDL and FREFs), embedded until the volume comes from the HFS+
 * partition. Empty when resources/apps/SimpleText/SimpleText.icons.rsrc is not on this machine (it is not in the repository). */
    .section .rodata
    .align 16
    .globl simpletext_rsrc
simpletext_rsrc:
    .incbin "build/SimpleText.rsrc"
    .globl simpletext_rsrc_end
simpletext_rsrc_end:
    .section .note.GNU-stack,"",@progbits
