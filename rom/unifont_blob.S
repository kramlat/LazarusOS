/* The packed Unifont glyph table (build/unifont.bin, from scripts/gen_unifont.pl). */
	.section .rodata
	.globl unifont_data
	.balign 16
unifont_data:
	.incbin "build/unifont.bin"
