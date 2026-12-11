/* Declarations shared between WindowManagerCore and its users. */
#ifndef LAZARUS_WINDOWMANAGERCORE_H
#define LAZARUS_WINDOWMANAGERCORE_H

#include "SystemTypes.h"

extern void DisposeWindow(WindowPtr window);
extern WindowPtr NewWindow(void* wStorage, const Rect* boundsRect,
                          const unsigned char* title, Boolean visible,
                          short procID, WindowPtr behind, Boolean goAwayFlag,
                          long refCon);

#endif /* LAZARUS_WINDOWMANAGERCORE_H */
