/*
 * bootrv64.c - LazarusOS EFI loader for riscv64 (stage 1)
 *
 * The riscv64 sibling of bootaa64.c: loads kernel_rv64.elf from the FAT EFI System Partition (bootelf.c), leaves boot services, and
 * enters the kernel the way OpenSBI does: S-mode, a0 = the boot hart id, a1 = the device tree. The firmware runs with paging
 * off, so nothing needs switching off; only the instruction stream has to be synchronised with the freshly written image.
 */

#include "../bootelf.h"

#define EM_RISCV 243

static const EFI_GUID GUID_RISCV_BOOT = {0xccd15fec, 0x6f73, 0x4eec, {0x83,0x95,0x3e,0x69,0xe4,0xb9,0x40,0xbf}};

typedef struct RISCV_EFI_BOOT_PROTOCOL {
    uint64_t Revision;
    EFI_STATUS (EFIAPI *GetBootHartId)(struct RISCV_EFI_BOOT_PROTOCOL *, UINTN *);
} RISCV_EFI_BOOT_PROTOCOL;

__attribute__((noreturn)) static void enter_kernel(uint64_t entry, uint64_t hartid, uint64_t dtb) {
    register uint64_t a0 __asm__("a0") = hartid;
    register uint64_t a1 __asm__("a1") = dtb;
    __asm__ volatile("fence.i\n jr %2" :: "r"(a0), "r"(a1), "r"(entry) : "memory");
    __builtin_unreachable();
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st);
EFI_STATUS EFIAPI efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st)
{
    static const CHAR16 kernel[] = { 'k','e','r','n','e','l','_','r','v','6','4','.','e','l','f', 0 };
    LzBoot b;
    EFI_STATUS s;
    lz_init(st);
    lz_say("LazarusOS EFI loader (bootrv64)\n");
    if ((s = lz_load_kernel(image, st, kernel, EM_RISCV, &b))) return s;

    RISCV_EFI_BOOT_PROTOCOL *rb = 0;
    UINTN hart = 0;
    if ((s = st->BootServices->LocateProtocol(&GUID_RISCV_BOOT, 0, (void **)&rb)) || !rb) return lz_die("no RISC-V boot protocol", s);
    if ((s = rb->GetBootHartId(rb, &hart))) return lz_die("cannot get the boot hart id", s);
    lz_say("boot hart "); lz_say_hex(hart); lz_say("\n");

    if ((s = lz_exit_boot_services(&b))) return s;
    enter_kernel(b.entry, hart, b.dtb);
}
