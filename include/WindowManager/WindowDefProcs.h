/*
 * WindowDefProcs.h - LazarusOS's own window definitions: WDEF 0 (document windows) and WDEF 1 (dialog boxes)
 *
 * A window definition draws a window's frame. As with the menu definitions (MenuDefProcs.h) there is one merged set,
 * in the System file under the System's own IDs, in the manner of Mac OS 8.5 (no separate Appearance extension).
 * These are original and native, drawn from the supplied "zinc" art (resources/artwork/zinc_window.png); none of
 * Apple's code is used. A definition is a table - its palette and its painter - and the Window Manager draws through
 * it, so another look is another table.
 *
 *   WDEF 0  document windows and the like: the zinc frame (title bar with stripes, close/shade/zoom boxes, resize box)
 *   WDEF 1  dialog boxes: a plain box with a shadow, and (for dialogs with a title bar) the accent-coloured bar
 */
#ifndef WINDOW_DEF_PROCS_H
#define WINDOW_DEF_PROCS_H

#include "SystemTypes.h"

typedef struct WDEFProc {
    SInt16 id;                          /* WDEF resource ID this stands for */
    UInt32 outline;                     /* frame outline, box borders, grow lines (0xAARRGGBB) */
    UInt32 body;                        /* title bar body, box faces */
    UInt32 edge;                        /* inner bevel line / a dialog's shadow */
    UInt32 accent;                      /* the accent colour (purple): a front dialog's title bar */
    UInt32 accentLight, accentDark, accentEdge;
    UInt32 slate;                       /* the strip between a dialog's bar and its content */
    /* Draw the frame of `window` inside `frame` (global coordinates, or image coordinates when the Window Manager is
     * composing off-screen). gapL/gapR are frame-relative columns left clear of stripes for the title (0 = none).
     * For a dialog box the gaps are unused. */
    void (*drawFrame)(WindowPtr window, const Rect* frame, int gapL, int gapR);
} WDEFProc;

/* The definition for a resource ID (unknown IDs get WDEF 0), and the one that draws a given window. */
const WDEFProc* WDEF_Get(SInt16 id);
const WDEFProc* WDEF_ForWindow(WindowPtr window);

/* The colour (0xAARRGGBB) of one pixel of WDEF 0's resize box, x and y counted from the corner art's top left. */
uint32_t WDEF0_ResizeBoxPixel(Boolean active, int x, int y);

/* Read WDEF 0 and WDEF 1 from the System file (needs the Resource Manager). A missing or malformed record leaves the
 * built-in palette. Returns how many of the two came from the file (0-2). */
int WindowDef_LoadFromSystem(void);

#endif /* WINDOW_DEF_PROCS_H */
