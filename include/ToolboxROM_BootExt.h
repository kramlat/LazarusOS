/* ToolboxROM_BootExt.h - the loader's hand-over of shared-library files (Multiboot2 tag MB2_TAG_EXTENSIONS,
 * 0x4C5A5204): u32 count, u32 pad, then count BootExtension records. Each file's data and resource forks sit
 * in memory the loader allocated; the kernel copies them into its file system. Shared by the loader and the kernel. */
#ifndef TOOLBOXROM_BOOTEXT_H
#define TOOLBOXROM_BOOTEXT_H
#include <stdint.h>
#define BOOT_EXT_MAX 64
#define BOOT_FOLDER_EXTENSIONS 0      /* System Folder:Extensions */
#define BOOT_FOLDER_PICTURES   1      /* System Folder:Appearance:Desktop Pictures: the wallpaper candidates (data fork only, kept where the loader put it) */
#define BOOT_FOLDER_ARENA      2      /* not a file: memory the loader reserved for pictures (data_addr, data_size) */
/* Until the kernel mounts the HFS+ volume itself, its RAM volume is filled from these (both forks, as in Extensions): */
#define BOOT_FOLDER_APPLICATIONS 3    /* Applications */
#define BOOT_FOLDER_APPLEMENU    4    /* System Folder:Apple Menu Items */
#define BOOT_FOLDER_SYSTEM       5    /* System Folder itself: the Scrapbook File */
typedef struct {
    char     name[32];
    uint32_t type, creator;
    uint32_t folder, pad;          /* BOOT_FOLDER_* */
    uint64_t data_addr, data_size, rsrc_addr, rsrc_size;
} BootExtension;
#endif
