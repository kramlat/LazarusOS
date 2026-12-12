/*
 * crt0.S - the PE/COFF header and entry stub of the aarch64 UEFI loader.
 *
 * The riscv64-elf binutils cannot link a PE image, so the loader is linked as an ELF at base 0 (link.ld) and flattened with
 * objcopy -O binary: file offset == RVA, and this header, written by hand, sits at offset 0. The firmware loads the image
 * anywhere it likes and applies no relocations (the base-relocation table is deliberately empty). That works because the loader
 * is compiled -fpie -mno-relax: every reference is PC-relative. The one rule is that no initialised data may hold an address (a table of
 * pointers would need a relocation), which is why the loader keeps such state in locals and in the firmware's own tables.
 *
 * Symbols text_size, data_size, image_size and reloc_size are absolute values defined by link.ld.
 */
    .section .text.head, "ax"
    .globl ImageBase
ImageBase:
    .ascii "MZ"
    .skip 58
    .long pe_header - ImageBase            /* e_lfanew */
pe_header:
    .ascii "PE\0\0"
    .short 0x5064                          /* IMAGE_FILE_MACHINE_RISCV64 */
    .short 3                               /* .text .data .reloc */
    .long 0, 0, 0                          /* time stamp, symbol table, symbol count */
    .short section_table - optional_header /* SizeOfOptionalHeader */
    .short 0x0226                          /* executable, no line numbers, large-address aware, no debug info */
optional_header:
    .short 0x020B                          /* PE32+ */
    .byte 0, 0
    .long text_size
    .long data_size
    .long 0
    .long _start - ImageBase
    .long 0x1000                           /* BaseOfCode */
    .quad 0                                /* preferred ImageBase: the entry stub relocates */
    .long 0x1000, 0x1000                   /* section and file alignment */
    .short 0, 0, 0, 0, 0, 0                /* OS, image and subsystem versions */
    .long 0
    .long image_size
    .long 0x1000                           /* SizeOfHeaders */
    .long 0                                /* checksum */
    .short 10                              /* EFI application */
    .short 0
    .quad 0x100000, 0x1000, 0x100000, 0x1000
    .long 0
    .long 16                               /* data directories */
    .quad 0, 0, 0, 0, 0                    /* export, import, resource, exception, certificate */
    .long reloc_rva, 8                     /* base relocation directory: one empty block */
    .quad 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
section_table:
    .ascii ".text\0\0\0"
    .long text_size, 0x1000, text_size, 0x1000
    .long 0, 0
    .short 0, 0
    .long 0x60000020                       /* code, execute, read */
    .ascii ".data\0\0\0"
    .long data_size, data_rva, data_size, data_rva
    .long 0, 0
    .short 0, 0
    .long 0xC0000040                       /* initialized data, read, write */
    .ascii ".reloc\0\0"
    .long 0x1000, reloc_rva, 0x1000, reloc_rva
    .long 0, 0
    .short 0, 0
    .long 0x42000040                       /* initialized data, discardable, read */

    .section .reloc, "a"
    .long 0, 8                             /* an empty block: page 0, no entries */

/* EFI_STATUS _start(EFI_HANDLE image, EFI_SYSTEM_TABLE *st): the firmware calls this with x0/x1 already in place. */
    .text
    .globl _start
    .type _start, %function
_start:
    tail efi_main
