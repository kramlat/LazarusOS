/*
 * CarbonLib.c - the Carbon API for ring-3 programs, as a shared library (System Folder:Extensions:CarbonLib).
 *
 * Its code is a resource of its resource fork ('rseg' 0, named by its 'cfrg'). A program linked against CarbonLib imports every call
 * from it, the classic ones too; the Code Fragment Manager resolves what CarbonLib does not define itself from InterfaceLib, so this
 * file holds only what Carbon adds or changes. The first slice is the window and port accessors Carbon introduced so that programs
 * stop reaching into the system's structures:
 *
 *   GetWindowPort GetWindowFromPort GetPortBounds InvalWindowRect ValidWindowRect
 *
 * The calls are those of Apple's published Carbon headers (Windows.h, Quickdraw.h); the code is written from their documentation.
 */
#include "UserLib/CarbonLib.h"
#include "Platform/UserAPI.h"

/* A window is its own port for the system, so the conversions between the two are the identity. */
GrafPtr GetWindowPort(WindowPtr window) { return (GrafPtr)window; }
WindowPtr GetWindowFromPort(GrafPtr port) { return (WindowPtr)port; }

Rect* GetPortBounds(GrafPtr port, Rect* rect) {
    if (rect) GetWindowPortBounds((void*)port, rect);
    return rect;
}

void InvalWindowRect(WindowPtr window, const Rect* bounds) {
    SetPort((void*)window);
    InvalRect(bounds);
}
void ValidWindowRect(WindowPtr window, const Rect* bounds) {
    SetPort((void*)window);
    ValidRect(bounds);
}
