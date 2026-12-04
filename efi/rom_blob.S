/* rom_blob.S - embeds the flat Toolbox ROM image (build/toolbox.rom) in the loader. */
    .section .rdata,"dr"
    .balign 16
    .globl lz_rom_start
lz_rom_start:
    .incbin ROM_PATH
    .globl lz_rom_end
lz_rom_end:
    .byte 0
