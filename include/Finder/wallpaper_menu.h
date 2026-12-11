/* Declarations for functions defined in src/Finder/wallpaper_menu.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_FINDER_WALLPAPER_MENU_H
#define INCLUDE_FINDER_WALLPAPER_MENU_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"
#include "FS/vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

void Wallpaper_Choose(short item);
Boolean Wallpaper_FillRect(const Rect* r, VRefNum v, DirID dir);
Boolean Wallpaper_AdjustMenu(void);
MenuHandle Wallpaper_BuildMenu(void);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_FINDER_WALLPAPER_MENU_H */
