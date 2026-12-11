/* simpletext_blob.S - SimpleText's application (the LO64 fragment, its data fork) and resource fork (its icons, BNDL and FREFs), embedded until the volume comes from the HFS+
 * partition. Empty when resources/apps/SimpleText/SimpleText.icons.rsrc is not on this machine (it is not in the repository). */
    .section .rodata
    .align 16
    .globl simpletext_rsrc
simpletext_rsrc:
    .incbin "build/SimpleText.rsrc"
    .globl simpletext_rsrc_end
simpletext_rsrc_end:
    .align 16
    .globl simpletext_pef
simpletext_pef:
    .incbin "build/lib/SimpleText.pef"
    .globl simpletext_pef_end
simpletext_pef_end:
    .align 16
    .globl macpaint_rsrc
macpaint_rsrc:
    .incbin "build/MacPaint.rsrc"
    .globl macpaint_rsrc_end
macpaint_rsrc_end:
    .align 16
    .globl macpaint_pef
macpaint_pef:
    .incbin "build/lib/MacPaint.pef"
    .globl macpaint_pef_end
macpaint_pef_end:
    .section .note.GNU-stack,"",@progbits
