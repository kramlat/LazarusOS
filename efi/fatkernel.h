/*
 * fatkernel.h - the fat kernel container, as the loaders read it (scripts/mkfat.pl writes it).
 *
 * The data fork of the "System" file in the System Folder ("Lazarus Kernel") is one file holding the kernel of every CPU, each slice at its own offset. A
 * slice is a complete kernel image in that CPU's boot format (today: a plain ELF64). Like everything on disk it is big-endian:
 *
 *     u32 magic 'LZFT'   u32 count   count x { u32 machine (the ELF e_machine), u32 offset, u32 size }
 *
 * The table fits in the first 4096 bytes and the slices are 4096-aligned.
 */
#ifndef LZ_FATKERNEL_H
#define LZ_FATKERNEL_H

#include <stdint.h>

#define LZ_FAT_MAGIC        0x4C5A4654u      /* 'LZFT' */
#define LZ_FAT_HEADER_SIZE  4096u

/* Finds the slice for an ELF machine in the first LZ_FAT_HEADER_SIZE bytes of the file; 1 and its place, or 0. */
static int lz_fat_find(const uint8_t *h, uint32_t machine, uint64_t *offset, uint64_t *size) {
    #define LZ_BE32(p) ((uint32_t)(p)[0] << 24 | (uint32_t)(p)[1] << 16 | (uint32_t)(p)[2] << 8 | (p)[3])
    if (LZ_BE32(h) != LZ_FAT_MAGIC) return 0;
    uint32_t n = LZ_BE32(h + 4);
    if (n > (LZ_FAT_HEADER_SIZE - 8) / 12) return 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = h + 8 + 12 * i;
        if (LZ_BE32(e) != machine) continue;
        *offset = LZ_BE32(e + 4); *size = LZ_BE32(e + 8);
        return 1;
    }
    return 0;
    #undef LZ_BE32
}

#endif /* LZ_FATKERNEL_H */
