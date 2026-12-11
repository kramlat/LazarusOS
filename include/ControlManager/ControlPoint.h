/* ControlPoint.h - a Point travelling through a control definition's 32-bit parameter.
 *
 * Classic control definition procedures receive a click's local point packed into the 32-bit param. Casting the address of a
 * Point to a pointer to a 32-bit integer (or back) breaks the C aliasing rules; copying the bytes does not. */
#ifndef CONTROL_MANAGER_CONTROL_POINT_H
#define CONTROL_MANAGER_CONTROL_POINT_H
#include "SystemTypes.h"

static inline Point ControlParamToPoint(SInt32 param) {
    Point p;
    __builtin_memcpy(&p, &param, sizeof p);
    return p;
}

static inline SInt32 ControlPointToParam(Point p) {
    SInt32 param;
    __builtin_memcpy(&param, &p, sizeof param);
    return param;
}
#endif
