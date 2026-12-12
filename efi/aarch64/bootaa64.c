/*
 * bootaa64.c - LazarusOS EFI loader for aarch64 (stage 1)
 *
 * The aarch64 sibling of bootx86_64.c: loads kernel8.elf from the FAT EFI System Partition (bootelf.c), leaves boot services, and
 * enters the kernel the way the firmware-less boot does: MMU and caches off, x0 = the device tree blob - so arm64_boot_main()
 * works unchanged. The HFS+ System Folder, the Toolbox ROM and the video-mode choice come with the fat kernel.
 */

#include "../bootelf.h"

#define EM_AARCH64 183

/* Cleans the loaded image to the point of coherency, turns the MMU and caches off (the kernel's own boot code expects a bare
 * machine), and jumps with x0 = dtb. Never returns. */
__attribute__((noreturn)) static void enter_kernel(uint64_t entry, uint64_t dtb, uint64_t lo, uint64_t hi) {
    for (uint64_t a = lo & ~63ULL; a < hi; a += 64) __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");
    __asm__ volatile(
        "dsb sy\n"
        "mrs x3, CurrentEL\n"
        "cmp x3, #8\n"
        "b.eq 1f\n"
        "mrs x3, sctlr_el1\n"
        "mov x4, #0x1005\n"                                        /* M, C, I */
        "bic x3, x3, x4\n"
        "msr sctlr_el1, x3\n"
        "b 2f\n"
        "1: mrs x3, sctlr_el2\n"
        "mov x4, #0x1005\n"
        "bic x3, x3, x4\n"
        "msr sctlr_el2, x3\n"
        "2: isb\n"
        "ic iallu\n"
        "dsb nsh\n"
        "isb\n"
        "mov x0, %1\n"
        "mov x1, xzr\n"
        "mov x2, xzr\n"
        "mov x3, xzr\n"
        "br %0\n"
        :: "r"(entry), "r"(dtb) : "x0", "x1", "x2", "x3", "x4", "memory");
    __builtin_unreachable();
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st);
EFI_STATUS EFIAPI efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st)
{
    static const CHAR16 kernel[] = { 'k','e','r','n','e','l','8','.','e','l','f', 0 };
    LzBoot b;
    EFI_STATUS s;
    lz_init(st);
    lz_say("LazarusOS EFI loader (bootaa64)\n");
    if ((s = lz_load_kernel(image, st, kernel, EM_AARCH64, &b))) return s;
    if ((s = lz_exit_boot_services(&b))) return s;
    enter_kernel(b.entry, b.dtb, b.lo, b.hi);
}
