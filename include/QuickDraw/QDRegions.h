#ifndef QD_REGIONS_H
#define QD_REGIONS_H

#include "../SystemTypes.h"
#include "QuickDraw/QuickDraw.h"

// Forward declarations
void CopyRect(const Rect* src, Rect* dst);
void InsetRect(Rect* r, short dh, short dv);

// Region operations

// Frame and paint operations

// Inline implementations for simple checks
inline Boolean IsEmptyRgn(RgnHandle region)
{
    if (region == NULL) return true;
    return ((*region)->rgnSize == 10 &&
            (*region)->rgnBBox.left == (*region)->rgnBBox.right);
}

inline Boolean IsRectRgn(RgnHandle region)
{
    if (region == NULL) return false;
    return ((*region)->rgnSize == 10);
}

inline Boolean SimplePtInRgn(Point pt, RgnHandle region)
{
    if (region == NULL) return false;
    if (IsEmptyRgn(region)) return false;
    return PtInRect(pt, &(*region)->rgnBBox);
}

#endif // QD_REGIONS_H
