/* Declarations shared between Coordinates and its users. */
#ifndef LAZARUS_COORDINATES_H
#define LAZARUS_COORDINATES_H

#include "SystemTypes.h"

extern void InsetRect(Rect* r, SInt16 dh, SInt16 dv);
extern void GlobalToLocalWindow(WindowPtr window, Point *pt);
extern void LocalToGlobalWindow(WindowPtr window, Point *pt);


/* Shared with other source files (formerly extern copies) */

#endif /* LAZARUS_COORDINATES_H */
