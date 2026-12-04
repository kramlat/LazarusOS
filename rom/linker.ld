/* Toolbox ROM: flat image linked at TOOLBOX_ROM_BASE (see include/ToolboxROM.h).
 * objcopy -O binary produces build/toolbox.rom from this; the bss is not stored. */
ENTRY(rom_image_header)
SECTIONS
{
    /* Linked in the higher half (virtual = physical + 0xFFFFFFFF80000000) and loaded at the physical address. */
    . = 0xFFFFFFFF83000000;
    __rom_base = 0x3000000;                     /* physical: the image header says where the loader puts it */
    .rom_header : { KEEP(*(.rom_header)) }
    .text   ALIGN(16) : { *(.text) *(.text.*) }
    .rodata ALIGN(16) : { *(.rodata) *(.rodata.*) }
    .data   ALIGN(16) : { *(.data) *(.data.*) }
    __rom_file_end = . - 0xFFFFFFFF80000000;    /* physical */
    .bss    ALIGN(4096) (NOLOAD) : { *(COMMON) *(.bss) *(.bss.*) }
    __rom_mem_end = ALIGN(4096) - 0xFFFFFFFF80000000;
    /DISCARD/ : { *(.note.*) *(.eh_frame) *(.comment) }
}
