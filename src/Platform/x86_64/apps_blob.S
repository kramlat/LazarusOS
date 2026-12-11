/* apps_blob.S - the applications the system seeds into Applications (SimpleText, MacPaint, Scrapbook) and the Scrapbook File: SimpleText's application (the LO64 fragment, its data fork) and resource fork (its icons, BNDL and FREFs), embedded until the volume comes from the HFS+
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
    .align 16
    .globl scrapbook_rsrc
scrapbook_rsrc:
    .incbin "build/Scrapbook.rsrc"
    .globl scrapbook_rsrc_end
scrapbook_rsrc_end:
    .align 16
    .globl scrapbook_pef
scrapbook_pef:
    .incbin "build/lib/Scrapbook.pef"
    .globl scrapbook_pef_end
scrapbook_pef_end:
    .align 16
    .globl scrapbook_file
scrapbook_file:
    .incbin "build/ScrapbookFile.rsrc"
    .globl scrapbook_file_end
scrapbook_file_end:
    .align 16
    .globl jigsaw_rsrc
jigsaw_rsrc:
    .incbin "build/Jigsaw.rsrc"
    .globl jigsaw_rsrc_end
jigsaw_rsrc_end:
    .align 16
    .globl jigsaw_pef
jigsaw_pef:
    .incbin "build/lib/Jigsaw.pef"
    .globl jigsaw_pef_end
jigsaw_pef_end:
    .section .note.GNU-stack,"",@progbits
