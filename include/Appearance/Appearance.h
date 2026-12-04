/*
 * Appearance.h - the start of the Appearance Manager
 *
 * For now it holds one setting, monochrome, and the rule for drawing the zinc
 * look in black and white: every zinc colour falls into black, white, or (for
 * the middle greys) a 50% dither. Icons switch to their 1-bit versions. The
 * Appearance Manager proper (colour schemes, highlight colour, shade button)
 * grows out of this.
 */
#ifndef APPEARANCE_H
#define APPEARANCE_H

#include "SystemTypes.h"
#include <stdint.h>

Boolean  Appearance_IsMonochrome(void);
void     Appearance_SetMonochrome(Boolean mono);

/* A zinc colour (0xAARRGGBB) as the monochrome look draws it at (x, y). */
uint32_t Appearance_MonoPixel(uint32_t argb, int x, int y);

/* Paint r (current port, local coordinates) in a zinc colour through QuickDraw,
 * or its black/white/grey-pattern simplification in monochrome. Leaves the
 * port's pen and colours as it found them. */
void     Appearance_PaintRectRGB(const Rect* r, uint32_t argb);

#endif
