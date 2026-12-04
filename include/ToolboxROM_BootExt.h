/* ToolboxROM_BootExt.h - the loader's hand-over of shared-library files (Multiboot2 tag MB2_TAG_EXTENSIONS,
 * 0x4C5A5204): u32 count, u32 pad, then count BootExtension records. Each file's data and resource forks sit
 * in memory the loader allocated; the kernel copies them into its file system. Shared by the loader and the kernel. */
#ifndef TOOLBOXROM_BOOTEXT_H
#define TOOLBOXROM_BOOTEXT_H
#include <stdint.h>
#define BOOT_EXT_MAX 16
typedef struct {
    char     name[32];
    uint32_t type, creator;
    uint64_t data_addr, data_size, rsrc_addr, rsrc_size;
} BootExtension;
#endif
