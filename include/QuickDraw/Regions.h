/* Declarations shared between Regions and its users. */
#ifndef LAZARUS_REGIONS_H
#define LAZARUS_REGIONS_H

#include "SystemTypes.h"

SInt16 WM_RegionRectCount(RgnHandle rgn);
void   WM_RegionGetRect(RgnHandle rgn, SInt16 index, Rect *out);


#endif /* LAZARUS_REGIONS_H */
