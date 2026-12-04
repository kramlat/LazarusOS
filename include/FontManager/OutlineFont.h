/* OutlineFont.h - TrueType outline fonts (all OFL/free) rendered by stb_truetype.
 *
 * Classic font IDs keep their numbers; each ID now names a free font. ID 0 (System) is
 * the Unifont bitmap font and is not in this table. A character an outline font lacks is
 * drawn from Unifont, so no code point ever disappears. */
#ifndef OUTLINE_FONT_H
#define OUTLINE_FONT_H
#include <stdint.h>

typedef struct {
    short id;               /* classic font family ID */
    const char* name;       /* the free font's real name */
} OutlineFamilyInfo;

short OF_FamilyCount(void);
const OutlineFamilyInfo* OF_FamilyAt(short index);
int OF_IsOutlineFont(short fontID);

/* Bit n set when the family has a real file for style n (0 regular, 1 bold, 2 italic, 3 bold italic). */
unsigned OF_StyleMask(short fontID);

/* Selects font/size/face for the calls below. Returns 0 if fontID is not an outline font. */
int OF_Select(short fontID, short size, short face);

/* Metrics of the selection, in pixels. */
void OF_Metrics(short* ascent, short* descent, short* leading, short* widMax);

/* Advance of a code point in the selection (includes synthesized bold). 0 if the font has
 * no glyph (the caller then uses Unifont). */
short OF_Advance(uint32_t cp);

/* Rasterizes cp for the selection. Returns 0 if the font has no glyph. On success the
 * glyph is w x h coverage bytes (0..255, row stride w) whose top-left is (*dx, *dy) from the
 * pen origin on the baseline (dy is negative above it). The buffer is valid until the next
 * OF_Render call. synthesized italic is already applied. */
int OF_Render(uint32_t cp, const uint8_t** cov, int* w, int* h, int* dx, int* dy);

/* 1 when the current selection needs bold synthesized (draw the mask twice, 1 px apart). */
int OF_SynthBold(void);
#endif
