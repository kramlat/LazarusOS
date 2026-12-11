/* Control Manager Internal Functions */
#ifndef CONTROL_INTERNAL_H
#define CONTROL_INTERNAL_H

#include "SystemTypes.h"

/* Control tracking */
ControlHandle GetTrackingControl(void);
SInt16 GetTrackingPart(void);
Boolean IsControlTracking(ControlHandle control);

/* Standard controls */
void SetCheckboxMixed(ControlHandle ctrl, Boolean mixed);
Boolean GetCheckboxMixed(ControlHandle ctrl);
void SetRadioGroup(ControlHandle ctrl, SInt16 groupID);
SInt16 GetRadioGroup(ControlHandle ctrl);

/* Control list helpers (WM interop) */

/* Basic window bounds helper used during control drag */
void GetWindowBounds(WindowPtr window, Rect* bounds);

/* Attach control to window list head */
void _AttachControlToWindow(ControlHandle ctrl, WindowPtr window);

/* Resource-based control loader (from ControlResources.c) */
ControlHandle LoadControlFromResource(Handle cntlResource, WindowPtr owner);

#endif /* CONTROL_INTERNAL_H */
