/* folder_icon_file.h - the hidden "Icon\r" file of a folder (or volume root), which holds the Finder's own resources for it.
 *
 * Classic Mac OS keeps a folder's custom icon there (resource -16455, with kHasCustomIcon set on the folder). LazarusOS keeps
 * the same file for other per-folder resources too: the Finder Wallpaper is a 'ppat' in it. Because it is the file the
 * classic Finder already used, a folder carries its look with it when it is copied, and custom icons for folders and files
 * can use the same file later. */
#ifndef FOLDER_ICON_FILE_H
#define FOLDER_ICON_FILE_H
#include "SystemTypes.h"
#include "FS/vfs.h"
#include <stdbool.h>
#include <stdint.h>

#define kIconFileName         "Icon\r"
#define kCustomIconResID      (-16455)      /* the icon suite, when custom icons are wired up */
#define kFolderWallpaperResID (-16456)      /* the Finder Wallpaper's 'ppat' */

/* The resource's bytes (a NewPtr block the caller DisposePtr's) and its Pascal name; false if the folder has no such one. */
bool IconFile_GetResource(VRefNum vref, DirID dir, uint32_t type, int16_t id, uint8_t** data, uint32_t* len, unsigned char* pname);
/* Add or replace a resource (creating the file, hidden, if it is not there yet); data == NULL removes it. */
bool IconFile_PutResource(VRefNum vref, DirID dir, uint32_t type, int16_t id, const unsigned char* pname, const uint8_t* data, uint32_t len);
#endif
