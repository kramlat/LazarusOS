/* Declarations for functions defined in src/WindowManager/WindowDisplay.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_WINDOWMANAGER_WINDOWDISPLAY_H
#define INCLUDE_WINDOWMANAGER_WINDOWDISPLAY_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

Boolean WM_IsLiveWindow(WindowPtr w);
void WM_ComposeResizeImage(WindowPtr w, const uint32_t* old, int ow, int oh, uint32_t* out, int nw, int nh);

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */
extern void BringToFront(WindowPtr window);
extern WindowPtr FrontWindow(void);
extern void SelectWindow(WindowPtr window);
extern void ShowWindow(WindowPtr window);


/* Shared with other source files (formerly extern copies) */
extern void DrawGrowIcon(WindowPtr window);
extern void PaintOne(WindowPtr, RgnHandle);
extern WindowPtr WM_FindWindowNeedingUpdate(void);
extern void (*g_deskHook)(RgnHandle);

#endif /* INCLUDE_WINDOWMANAGER_WINDOWDISPLAY_H */
