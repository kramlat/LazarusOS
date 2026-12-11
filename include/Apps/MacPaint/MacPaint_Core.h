/* Declarations shared between MacPaint_Core and its users. */
#ifndef LAZARUS_MACPAINT_CORE_H
#define LAZARUS_MACPAINT_CORE_H

#include "SystemTypes.h"

extern unsigned char gPaintBufferData[];
extern WindowPtr gPaintWindow;
extern int gUndoAvailable;
extern unsigned char gUndoBufferData[];


/* Shared with other source files (formerly extern copies) */
extern Pattern gCurrentPattern;

#endif /* LAZARUS_MACPAINT_CORE_H */
