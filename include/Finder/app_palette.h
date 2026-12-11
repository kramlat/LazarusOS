/* Declarations for functions defined in src/Finder/app_palette.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_FINDER_APP_PALETTE_H
#define INCLUDE_FINDER_APP_PALETTE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

void AppPalette_TearOff(Point where);
Boolean AppPalette_IsVisible(void);
Boolean AppPalette_IsVertical(void);
Boolean AppPalette_IsBig(void);
void AppPalette_Show(void);
void AppPalette_Hide(void);
void AppPalette_ToggleOrientation(void);
void AppPalette_ToggleIconSize(void);
void AppPalette_Tick(void);
Boolean AppPalette_HandleEvent(EventRecord* ev);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_FINDER_APP_PALETTE_H */
