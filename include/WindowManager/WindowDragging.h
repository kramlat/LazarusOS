/* Declarations shared between WindowDragging and its users. */
#ifndef LAZARUS_WINDOWDRAGGING_H
#define LAZARUS_WINDOWDRAGGING_H

#include "SystemTypes.h"

extern void DragWindow(WindowPtr window, Point startPt, const Rect* boundsRect);


/* Shared with other source files (formerly extern copies) */
extern void MoveWindow(WindowPtr window, short hGlobal, short vGlobal, Boolean front);

#endif /* LAZARUS_WINDOWDRAGGING_H */
