/* Linker script of the aarch64 UEFI loader: an image at base 0 whose flattened form is the PE file (see crt0.S). */
OUTPUT_FORMAT("elf64-littleaarch64")
OUTPUT_ARCH(aarch64)
ENTRY(_start)

SECTIONS
{
    . = 0;
    .header : { *(.text.head) }

    . = 0x1000;
    _text = .;
    .text : { *(.text .text.*) . = ALIGN(0x1000); }
    _etext = .;

    /* everything the C code writes lives in .data; read-only data goes here too so the whole image is two page-aligned sections */
    _data = .;
    .data : {
        *(.rodata .rodata.*)
        *(.data .data.*)
        *(.sdata .sdata.*)
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(0x1000);
    }
    _edata = .;

    _reloc = .;
    .reloc : { *(.reloc) . = ALIGN(0x1000); }
    _end = .;

    text_size = ABSOLUTE(_etext - _text);
    data_size = ABSOLUTE(_edata - _data);
    data_rva = ABSOLUTE(_data);
    reloc_rva = ABSOLUTE(_reloc);
    image_size = ABSOLUTE(_end);

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.interp) *(.rela*) *(.plt) *(.iplt) *(.igot*) }
}
