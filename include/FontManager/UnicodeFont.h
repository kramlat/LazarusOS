/* UnicodeFont.h - the system font engine: GNU Unifont (BMP) glyphs keyed by Unicode.
 *
 * Classic Toolbox text is Mac Roman bytes; UF_MacRomanToUnicode maps those, so old
 * Pascal strings keep working. New code should use the UTF-8 calls (DrawTextUTF8,
 * TextWidthUTF8), which reach every glyph in the Basic Multilingual Plane. */
#ifndef UNICODE_FONT_H
#define UNICODE_FONT_H
#include <stdint.h>

#define UF_HEIGHT   16   /* rows per glyph */
#define UF_ASCENT   14   /* rows above the baseline */
#define UF_DESCENT   2
#define UF_REPLACEMENT 0xFFFD

/* Finds the 16-row bitmap for a code point (8 or 16 pixels wide, MSB = leftmost).
 * Returns NULL when the font has no glyph. *wide is set to 1 for 16-pixel glyphs. */
const uint8_t* UF_FindGlyph(uint32_t cp, int* wide);

/* Like UF_FindGlyph but falls back to U+FFFD, so there is always something to draw. */
const uint8_t* UF_GlyphOrReplacement(uint32_t cp, int* wide);

/* Horizontal advance in pixels: proportional for narrow glyphs (ink + 1 gap), 16 for wide. */
short UF_Advance(uint32_t cp);

uint32_t UF_MacRomanToUnicode(uint8_t ch);

/* Decodes one UTF-8 sequence. Returns bytes consumed (>=1); malformed input yields
 * U+FFFD and consumes one byte. len must be > 0. */
int UF_DecodeUTF8(const char* s, int len, uint32_t* cp);

/* Draws one code point with its top-left at pixel (x, y) in the current port (the
 * same coordinates FM_DrawChicagoCharInternal takes). */
void FM_DrawUnicodeChar(short x, short y, uint32_t cp, uint32_t color);

/* Toolbox additions */
void  DrawTextUTF8(const char* utf8, short byteCount);
short TextWidthUTF8(const char* utf8, short byteCount);

/* Shared with other source files (formerly extern copies) */
extern const uint8_t unifont_data[];

#endif
