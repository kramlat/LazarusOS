/* x86_64 kernel, loaded by the LazarusOS EFI loader at 32 MiB (physical) and run in the higher half.
 *
 * The loader jumps to _start at the physical address; _start (in .boot, linked where it is loaded) builds
 * the page tables - an identity map of the low 4 GiB as before, plus the kernel's higher-half alias
 * 0xFFFFFFFF80000000 -> physical 0 - and jumps to the rest of the kernel at its virtual address.
 * Everything but .boot is linked at KERNEL_BASE + its physical address and loaded (AT) at the physical one.
 * Not 1 MiB: UEFI firmware owns scattered ranges below ~24 MiB, so only a higher base is reliably one
 * free contiguous block. */
KERNEL_BASE = 0xFFFFFFFF80000000;
ENTRY(_start)
SECTIONS
{
    . = 0x2000000;
    .boot ALIGN(4K) : { *(.boot.text) . = ALIGN(4K); *(.boot.data) }
    boot_end = .;

    . = KERNEL_BASE + boot_end;
    .text   ALIGN(4K) : AT(ADDR(.text) - KERNEL_BASE)   { *(.text) *(.text.*) }
    .rodata ALIGN(4K) : AT(ADDR(.rodata) - KERNEL_BASE) { *(.rodata) *(.rodata.*) }
    .data   ALIGN(4K) : AT(ADDR(.data) - KERNEL_BASE)   { *(.data) *(.data.*) }
    .bss    ALIGN(4K) : AT(ADDR(.bss) - KERNEL_BASE)    { *(COMMON) *(.bss) *(.bss.*) }
    kernel_end = .;
    kernel_phys_end = . - KERNEL_BASE;
    /DISCARD/ : { *(.note.gnu.property) *(.eh_frame) }
}
