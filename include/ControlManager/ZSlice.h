/*
 * ZSlice.h - a resizable control's art cut into nine pieces (see scripts/gen_zinc_slice.pl)
 *
 * Four corners (lw x th, rw x th, lw x bh, rw x bh), the four edges as one-pixel strips (repeated along the edge) and
 * a one-pixel centre (repeated over the middle). Colours are 0xAARRGGBB; pixels that are mostly transparent are skipped.
 */
#ifndef Z_SLICE_H
#define Z_SLICE_H

#include <stdint.h>

typedef struct ZSlice {
    int lw, rw, th, bh;                     /* the corner sizes: left/right widths, top/bottom heights */
    const uint32_t *tl, *t, *tr;            /* top row:    corner, strip (th pixels tall), corner */
    const uint32_t *l, *c, *r;              /* middle row: strip (lw pixels wide), centre, strip (rw wide) */
    const uint32_t *bl, *b, *br;            /* bottom row: corner, strip (bh tall), corner */
} ZSlice;

#endif /* Z_SLICE_H */
