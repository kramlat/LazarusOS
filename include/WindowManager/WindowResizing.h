/* Declarations shared between WindowResizing and its users. */
#ifndef LAZARUS_WINDOWRESIZING_H
#define LAZARUS_WINDOWRESIZING_H

#include "SystemTypes.h"

extern void* WM_GetWindowStateData(WindowPtr window);
extern void WM_SetWindowStdStateProc(WindowPtr, Boolean (*)(WindowPtr, const Rect*, Rect*));
extern Boolean WindowShade_IsShaded(WindowPtr window);
extern void WindowShade_Toggle(WindowPtr window);

#endif /* LAZARUS_WINDOWRESIZING_H */
