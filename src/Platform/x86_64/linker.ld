/* x86_64 kernel, loaded by the LazarusOS EFI loader at 32 MiB (identity mapped).
 * Not 1 MiB: UEFI firmware (OVMF and real boards) owns scattered ranges below
 * ~24 MiB, so only a higher base is reliably one free contiguous block. */
ENTRY(_start)
SECTIONS
{
    . = 0x2000000;
    .text   ALIGN(4K) : { *(.text) *(.text.*) }
    .rodata ALIGN(4K) : { *(.rodata) *(.rodata.*) }
    .data   ALIGN(4K) : { *(.data) *(.data.*) }
    .bss    ALIGN(4K) : { *(COMMON) *(.bss) *(.bss.*) }
    kernel_end = .;
    /DISCARD/ : { *(.note.gnu.property) *(.eh_frame) }
}
