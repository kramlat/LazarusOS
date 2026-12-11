/* Declarations shared between WindowDragging and its users. */
#ifndef LAZARUS_WINDOWDRAGGING_H
#define LAZARUS_WINDOWDRAGGING_H

#include "SystemTypes.h"

extern void DragWindow(WindowPtr window, Point startPt, const Rect* boundsRect);

#endif /* LAZARUS_WINDOWDRAGGING_H */
