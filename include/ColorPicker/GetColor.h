/* Declarations for functions defined in src/ColorPicker/GetColor.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_COLORPICKER_GETCOLOR_H
#define INCLUDE_COLORPICKER_GETCOLOR_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

Boolean GetColor(Point where, ConstStr255Param prompt, const RGBColor* inColor, RGBColor* outColor);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_COLORPICKER_GETCOLOR_H */
