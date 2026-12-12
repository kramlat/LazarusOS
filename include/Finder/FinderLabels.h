/* FinderLabels.h - the Finder's labels: seven names and colours (label 0 is "None").
 *
 * What the Label menu lists are only the defaults. The Labels control panel changes the name
 * and colour of each label; the Label menu, the icon tint and the list view's Label column all
 * read them from here, and FinderLabel_Set() tells the Finder to refresh them. Names are Mac
 * Roman text, like every classic menu item. */
#ifndef FINDER_LABELS_H
#define FINDER_LABELS_H
#include <stdint.h>
#include <stdbool.h>

#define kFinderLabelCount 8            /* 0 = None, 1..7 */
#define kFinderLabelNameMax 31

/* Default names, from the Finder's string list (called once while the Label menu is built). */
void        FinderLabel_InitDefaults(const char* const names[kFinderLabelCount]);
const char* FinderLabel_Name(int label);                 /* "" for out-of-range */
uint32_t    FinderLabel_Color(int label);                /* 0xAARRGGBB; 0 for None */
const char* FinderLabel_DefaultName(int label);
uint32_t    FinderLabel_DefaultColor(int label);

/* The System file holds them: STR# -16505 (seven names) and clut -16505 (seven colours), in the
 * Label menu's order (Essential first). Load reads them over the defaults; Sync writes the model
 * back into those resources (the Resource Manager writes the System file back a moment after a change). */
#define kFinderLabelsResID (-16505)
void FinderLabel_LoadFromResources(void);
void FinderLabel_SyncToResources(void);

/* On disk the label is the Finder-flags value 8 - n (0x0E = Essential at the top, 0x02 = the last
 * label); in memory a label is its position 1..7 in the menu. */
static inline int FinderLabel_FromFlagsBits(int bits) { return bits == 0 ? 0 : 8 - bits; }
static inline int FinderLabel_ToFlagsBits(int label) { return label == 0 ? 0 : 8 - label; }

/* Changes label 1..7: a NULL name or a zero colour leaves that part alone. Runs the change hook. */
void FinderLabel_Set(int label, const char* name, uint32_t argb);
void FinderLabel_ResetAll(void);
void FinderLabel_SetChangedHook(void (*hook)(void));

/* Tints an icon pixel with a label's colour, as the colour Finder does: the outline stays dark,
 * everything else takes the label hue, lighter where the icon was lighter. */
static inline uint32_t FinderLabel_Tint(uint32_t pixel, int label) {
    uint32_t c = FinderLabel_Color(label);
    if (!c) return pixel;
    uint32_t a = pixel >> 24, r = (pixel >> 16) & 0xFF, g = (pixel >> 8) & 0xFF, b = pixel & 0xFF;
    uint32_t lum = (r * 30 + g * 59 + b * 11) / 100;
    if (lum < 70) return pixel;                         /* outlines and deep shadows stay as drawn */
    uint32_t lr = (c >> 16) & 0xFF, lg = (c >> 8) & 0xFF, lb = c & 0xFF;
    uint32_t f = 90 + (lum * 165) / 255;                 /* 90..255: darker icon parts give a darker tint */
    uint32_t tr = lr * f / 255, tg = lg * f / 255, tb = lb * f / 255;
    uint32_t hi = lum > 235 ? (lum - 235) * 6 : 0;       /* keep a little gloss on the brightest parts */
    tr += (255 - tr) * hi / 255; tg += (255 - tg) * hi / 255; tb += (255 - tb) * hi / 255;
    return (a << 24) | (tr << 16) | (tg << 8) | tb;
}
#endif
