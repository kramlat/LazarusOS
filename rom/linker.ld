/* Toolbox ROM: flat image linked at TOOLBOX_ROM_BASE (see include/ToolboxROM.h).
 * objcopy -O binary produces build/toolbox.rom from this; the bss is not stored. */
ENTRY(rom_image_header)
SECTIONS
{
    . = 0x3000000;
    __rom_base = .;
    .rom_header : { KEEP(*(.rom_header)) }
    .text   ALIGN(16) : { *(.text) *(.text.*) }
    .rodata ALIGN(16) : { *(.rodata) *(.rodata.*) }
    .data   ALIGN(16) : { *(.data) *(.data.*) }
    __rom_file_end = .;
    .bss    ALIGN(4096) (NOLOAD) : { *(COMMON) *(.bss) *(.bss.*) }
    __rom_mem_end = ALIGN(4096);
    /DISCARD/ : { *(.note.*) *(.eh_frame) *(.comment) }
}
