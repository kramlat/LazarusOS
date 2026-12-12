/*
 * bootelf.h - what the non-x86 UEFI loaders share: console output, finding the HFS+ volume and its blessed System Folder, reading
 * this CPU's slice of the fat kernel, finding the firmware's device tree, and leaving boot services. Each architecture adds
 * only its entry stub (how the kernel is entered).
 */
#ifndef LZ_BOOTELF_H
#define LZ_BOOTELF_H

#include "efi.h"

typedef struct {
    EFI_HANDLE image;
    EFI_SYSTEM_TABLE *st;
    uint64_t entry;          /* kernel entry point */
    uint64_t lo, hi;         /* the physical range the kernel was loaded into */
    uint64_t dtb;            /* the firmware's device tree, 0 if it gave none */
} LzBoot;

/* Must be called first: the console output below goes through the firmware's system table. */
void lz_init(EFI_SYSTEM_TABLE *st);
void lz_say(const char *s);
void lz_say_hex(uint64_t v);
EFI_STATUS lz_die(const char *msg, EFI_STATUS st);

/* Finds the HFS+ volume, checks its System file is a fat LazarusOS System, and loads the slice of the kernel named by the System
 * file's boot resource that is an ELF64 for elf_machine; fills b. */
EFI_STATUS lz_load_kernel(EFI_HANDLE image, EFI_SYSTEM_TABLE *st, uint16_t elf_machine, LzBoot *b);

/* Leaves boot services. Returns only on failure; on success the firmware is gone and the caller enters the kernel. */
EFI_STATUS lz_exit_boot_services(LzBoot *b);

#endif /* LZ_BOOTELF_H */
