/* Declarations for functions defined in src/StartupScreen/BootScreen.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_STARTUPSCREEN_BOOTSCREEN_H
#define INCLUDE_STARTUPSCREEN_BOOTSCREEN_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

void BootScreen_Show(void);
void BootScreen_Progress(int percent);
void BootScreen_ExtensionsOff(void);
void BootScreen_ShowInitIcon(const uint32_t* argb32, int moveX);
void BootScreen_ShowWallpaper(void);
void BootScreen_Dismiss(void);                   /* the splash is over: bare wallpaper, no more progress drawn */

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_STARTUPSCREEN_BOOTSCREEN_H */
