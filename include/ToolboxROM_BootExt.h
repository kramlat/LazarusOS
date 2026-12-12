/* ToolboxROM_BootExt.h - the loader's hand-over of memory for the picture decoders (Multiboot2 tag
 * MB2_TAG_EXTENSIONS, 0x4C5A5204): u32 count, u32 pad, then count BootExtension records. Shared by the loader and the kernel.
 * The kernel reads every file itself from the HFS+ volume; the only thing handed over is memory the loader set aside. */
#ifndef TOOLBOXROM_BOOTEXT_H
#define TOOLBOXROM_BOOTEXT_H
#include <stdint.h>
#define BOOT_EXT_MAX 4
#define BOOT_FOLDER_ARENA      2      /* not a file: memory the loader reserved for pictures (data_addr, data_size) */
typedef struct {
    char     name[32];
    uint32_t type, creator;
    uint32_t folder, pad;          /* BOOT_FOLDER_* */
    uint64_t data_addr, data_size, rsrc_addr, rsrc_size;
} BootExtension;
#endif
