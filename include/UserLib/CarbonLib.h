/* CarbonLib.h - the Carbon API for ring-3 programs: the shared library System Folder:Extensions:CarbonLib, whose code is a resource of
 * its resource fork. A program that includes this imports these from "CarbonLib". CarbonLib also stands for the classic calls
 * (NewWindow, InvalRect...): what it does not define itself is resolved from InterfaceLib by the Code Fragment Manager, so a program
 * linked against CarbonLib alone finds them. The calls follow Apple's published Carbon headers; the code is ours. */
#ifndef USERLIB_CARBONLIB_H
#define USERLIB_CARBONLIB_H
#include "SystemTypes.h"

/* Windows and their ports (the window is its own port, as it is for the system) */
GrafPtr   GetWindowPort(WindowPtr window);
WindowPtr GetWindowFromPort(GrafPtr port);
Rect*     GetPortBounds(GrafPtr port, Rect* rect);
void      InvalWindowRect(WindowPtr window, const Rect* bounds);
void      ValidWindowRect(WindowPtr window, const Rect* bounds);

#endif
