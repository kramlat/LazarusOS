/*
 * ControlDefProcs.c - CDEF 0 and CDEF 1, the standard (zinc) push button and scroll bar
 *
 * The painters stay where they were (CTL_DrawPushButton in StandardControls.c, the Zinc scroll bar in
 * ScrollbarControls.c) but take their colours from these tables, which the System file's records override.
 *
 * Record layout (big-endian; see scripts/mkcdef.pl). Both start with the signature 'LZDF' so the CDEF loader
 * (CDEFLoader.c), which registers CDEF resources as code, knows these are data and leaves them alone:
 *   CDEF 0: 'LZDF', int16 version (1), int16 reserved, five colours: edge, face, gap, pressed, dim
 *   CDEF 1: 'LZDF', int16 version (1), int16 margin, seven colours: frame, face, face pressed, arrow, arrow off,
 *           thumb, thumb pressed
 */
#include "ControlManager/ControlDefProcs.h"
#include "ResourceMgr/ResourceMgr.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "Appearance/Appearance.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "System71StdLib.h"
#include "QuickDraw/QDRegions.h"



#define kRecordVersion 1

static CDEFPushButton kCDEF0 = {
    0,
    0xFF444444u,        /* edge */
    0xFFCCCCCCu,        /* face */
    0xFFA0A0A0u,        /* gap */
    0xFF8E8E8Eu,        /* pressed */
    0xFF888888u         /* dim */
};

static CDEFScrollBar kCDEF1 = {
    1, 2,
    0xFF6D6D6Du,        /* border */
    0xFFFFFFFFu,        /* face */
    0xFFB5B5B5u,        /* face pressed */
    0xFF000000u,        /* arrow */
    0xFFA7A7A7u,        /* arrow off */
    0xFF7E43FFu,        /* thumb */
    0xFF5B2DCCu         /* thumb pressed */
};

/* The tab colours are estimates read off the supplied drawing (three tabs, the middle one selected); they will be
 * replaced with sampled values when the drawing itself is in resources/appearance. */
static CDEFTab kCDEF8 = {
    8, 12,
    0xFF5A5A5Au,        /* outline */
    0xFFB4B4B4u,        /* face */
    0xFFE6E2F6u,        /* face, selected */
    0xFF000000u,        /* text */
    0xFF808080u         /* text, disabled */
};

const CDEFPushButton* CDEF_PushButton(void) { return &kCDEF0; }
const CDEFScrollBar*  CDEF_ScrollBar(void)  { return &kCDEF1; }
const CDEFTab*        CDEF_Tab(void)        { return &kCDEF8; }

/* ---- the checkbox (CDEF 0, checkbox variant) ----------------------------------------------------------------------
 * Drawn from the supplied art (zinc_checkbox.h: three bitmaps baked from resources/appearance/zinc_checkbox.png).
 * A mouse-down darkens the box; a disabled box fades toward the window grey. */
#include "ControlManager/zinc_checkbox.h"

/* every paint in this file goes through the selection colour (Appearance_Accent) */
static void Paint(const Rect* r, UInt32 argb) { Appearance_PaintRectRGB(r, Appearance_Accent(argb)); }

static UInt32 Shade(UInt32 argb, int pressed, int disabled) {
    int r = (argb >> 16) & 0xFF, g = (argb >> 8) & 0xFF, b = argb & 0xFF;
    if (pressed)  { r = r * 82 / 100; g = g * 82 / 100; b = b * 82 / 100; }
    if (disabled) { r = (r * 40 + 0xD9 * 60) / 100; g = (g * 40 + 0xD9 * 60) / 100; b = (b * 40 + 0xD9 * 60) / 100; }
    return 0xFF000000u | ((UInt32)r << 16) | ((UInt32)g << 8) | (UInt32)b;
}

/* paint a baked w x h bitmap with its top left at box->left/top; pixels that are mostly transparent are left alone */
static void PaintBaked(const uint32_t* bits, int w, int h, const Rect* box, Boolean enabled, Boolean pressed) {
    for (short y = 0; y < h; y++) {
        for (short x = 0; x < w; x++) {
            UInt32 p = bits[y * w + x];
            if ((p >> 24) < 128) continue;                              /* outside the rounded corner / circle */
            Rect px; SetRect(&px, (short)(box->left + x), (short)(box->top + y), (short)(box->left + x + 1), (short)(box->top + y + 1));
            Paint(&px, Shade(p, pressed && enabled, !enabled));
        }
    }
}

void CTL_DrawCheckBox(const Rect* box, short state, Boolean enabled, Boolean pressed) {
    if (!box) return;
    if (state < 0 || state > 2) state = 0;
    PaintBaked(kZincCheckbox[state], ZCB_SIZE, ZCB_SIZE, box, enabled, pressed);
}

/* the radio button (CDEF 0, radio variant): the supplied circles, off / on (dot) / mixed */
#include "ControlManager/zinc_radio.h"

void CTL_DrawRadio(const Rect* box, short state, Boolean enabled, Boolean pressed) {
    if (!box) return;
    if (state < 0 || state > 2) state = 0;
    PaintBaked(kZincRadio[state], ZRB_SIZE, ZRB_SIZE, box, enabled, pressed);
}

/* ---- the resizable controls drawn from slices: pop-up button (CDEF 25) and edit text frame (CDEF 17) -------------------
 * The art is cut into nine pieces at the control's real height (scripts/gen_zinc_slice.pl); these paint them at any size. */
#include "ControlManager/zinc_slices.h"

static void FillSolid(short l, short t, short r, short b, UInt32 argb) {
    if (r <= l || b <= t) return;
    Rect q; SetRect(&q, l, t, r, b);
    Paint(&q, argb);
}

static void ZSlice_Draw(const ZSlice* s, const Rect* r, Boolean enabled, Boolean pressed) {
    short W = (short)(r->right - r->left), H = (short)(r->bottom - r->top);
    if (W < s->lw + s->rw || H < s->th + s->bh) return;                 /* smaller than its own corners: nothing sensible */
    #define SH(c) Shade((c), pressed && enabled, !enabled)
    /* corners */
    for (short y = 0; y < s->th; y++) for (short x = 0; x < s->lw; x++) {
        UInt32 p = s->tl[y * s->lw + x]; if ((p >> 24) >= 128) FillSolid((short)(r->left + x), (short)(r->top + y), (short)(r->left + x + 1), (short)(r->top + y + 1), SH(p)); }
    for (short y = 0; y < s->th; y++) for (short x = 0; x < s->rw; x++) {
        UInt32 p = s->tr[y * s->rw + x]; if ((p >> 24) >= 128) FillSolid((short)(r->right - s->rw + x), (short)(r->top + y), (short)(r->right - s->rw + x + 1), (short)(r->top + y + 1), SH(p)); }
    for (short y = 0; y < s->bh; y++) for (short x = 0; x < s->lw; x++) {
        UInt32 p = s->bl[y * s->lw + x]; if ((p >> 24) >= 128) FillSolid((short)(r->left + x), (short)(r->bottom - s->bh + y), (short)(r->left + x + 1), (short)(r->bottom - s->bh + y + 1), SH(p)); }
    for (short y = 0; y < s->bh; y++) for (short x = 0; x < s->rw; x++) {
        UInt32 p = s->br[y * s->rw + x]; if ((p >> 24) >= 128) FillSolid((short)(r->right - s->rw + x), (short)(r->bottom - s->bh + y), (short)(r->right - s->rw + x + 1), (short)(r->bottom - s->bh + y + 1), SH(p)); }
    /* edges: each strip pixel spans the whole edge */
    for (short y = 0; y < s->th; y++) FillSolid((short)(r->left + s->lw), (short)(r->top + y), (short)(r->right - s->rw), (short)(r->top + y + 1), SH(s->t[y]));
    for (short y = 0; y < s->bh; y++) FillSolid((short)(r->left + s->lw), (short)(r->bottom - s->bh + y), (short)(r->right - s->rw), (short)(r->bottom - s->bh + y + 1), SH(s->b[y]));
    for (short x = 0; x < s->lw; x++) FillSolid((short)(r->left + x), (short)(r->top + s->th), (short)(r->left + x + 1), (short)(r->bottom - s->bh), SH(s->l[x]));
    for (short x = 0; x < s->rw; x++) FillSolid((short)(r->right - s->rw + x), (short)(r->top + s->th), (short)(r->right - s->rw + x + 1), (short)(r->bottom - s->bh), SH(s->r[x]));
    /* the middle */
    FillSolid((short)(r->left + s->lw), (short)(r->top + s->th), (short)(r->right - s->rw), (short)(r->bottom - s->bh), SH(s->c[0]));
    #undef SH
}

void CTL_DrawPopupButton(const Rect* r, Boolean enabled, Boolean pressed) { if (r) ZSlice_Draw(&kZS_popup, r, enabled, pressed); }
void CTL_DrawEditFrame(const Rect* r, Boolean enabled)                    { if (r) ZSlice_Draw(&kZS_editframe, r, enabled, false); }

/* ---- little arrows (CDEF 6), the stepper field, disclosure triangles (CDEF 4) and the splitter -------------------------
 * The little arrows are the 21 x 22 cap bitmap; the up half is the top 11 rows, the down half the rest. */
void CTL_DrawLittleArrows(short left, short top, Boolean enabled, short pressedPart) {
    Rect b;
    SetRect(&b, left, top, (short)(left + ZBM_STEPCAP_W), (short)(top + ZBM_STEPCAP_H));
    const short half = ZBM_STEPCAP_H / 2;
    Rect up = b, dn = b;
    up.bottom = (short)(top + half);
    dn.top = (short)(top + half);
    PaintBaked(zbm_stepcap, ZBM_STEPCAP_W, half, &up, enabled, pressedPart == 1);
    PaintBaked(zbm_stepcap + ZBM_STEPCAP_W * half, ZBM_STEPCAP_W, ZBM_STEPCAP_H - half, &dn, enabled, pressedPart == 2);
}

void CTL_DrawStepperField(const Rect* r, Boolean enabled, short pressedPart) {
    if (!r || r->right - r->left < ZBM_STEPCAP_W + 16) return;
    Rect field = *r;
    field.right = (short)(r->right - ZBM_STEPCAP_W);
    ZSlice_Draw(&kZS_stepfield, &field, enabled, false);
    CTL_DrawLittleArrows(field.right, r->top, enabled, pressedPart);
}

void CTL_DrawDisclosure(short left, short top, Boolean open, Boolean enabled, Boolean pressed) {
    Rect b; SetRect(&b, left, top, (short)(left + ZBM_DISCLOSEOPEN_W), (short)(top + ZBM_DISCLOSEOPEN_H));
    PaintBaked(open ? zbm_discloseopen : zbm_discloseclosed, ZBM_DISCLOSEOPEN_W, ZBM_DISCLOSEOPEN_H, &b, enabled, pressed);
}

/* The splitter: two grey 2 px rails, a see-through gap, and four 1 px grip dots down the middle (every other row). */
void CTL_DrawSplitter(const Rect* r, Boolean enabled) {
    if (!r || r->right - r->left < CTL_SPLITTER_W || r->bottom <= r->top) return;
    UInt32 rail = Shade(0xFF727272u, 0, !enabled), dot = Shade(0xFF929292u, 0, !enabled);
    FillSolid(r->left, r->top, (short)(r->left + 2), r->bottom, rail);
    FillSolid((short)(r->left + CTL_SPLITTER_W - 2), r->top, (short)(r->left + CTL_SPLITTER_W), r->bottom, rail);
    short x = (short)(r->left + CTL_SPLITTER_W / 2), y0 = (short)((r->top + r->bottom) / 2 - 3);
    if (y0 < r->top) return;
    for (short i = 0; i < 4; i++) FillSolid(x, (short)(y0 + 2 * i), (short)(x + 1), (short)(y0 + 2 * i + 1), dot);
}

/* ---- the slider (CDEF 3) --------------------------------------------------------------------------------------------
 * A dark 4 px track with a lighter 2 px line inside it, and the supplied purple thumb (zinc_slices.h: 12 x 20). */
#define kTrackDark   0xFF575757u
#define kTrackLight  0xFF6D6D6Du

void CTL_SliderThumbRect(const Rect* r, long value, long minV, long maxV, Rect* thumb) {
    short midY = (short)((r->top + r->bottom) / 2);
    long span = maxV - minV; if (span <= 0) span = 1;
    long v = value < minV ? minV : (value > maxV ? maxV : value);
    short travel = (short)(r->right - r->left - ZBM_SLIDERTHUMB_W);
    short x = (short)(r->left + (short)((v - minV) * travel / span));
    SetRect(thumb, x, (short)(midY - ZBM_SLIDERTHUMB_H / 2), (short)(x + ZBM_SLIDERTHUMB_W), (short)(midY - ZBM_SLIDERTHUMB_H / 2 + ZBM_SLIDERTHUMB_H));
}

long CTL_SliderValueAt(const Rect* r, short thumbLeft, long minV, long maxV) {
    long span = maxV - minV; if (span <= 0) return minV;
    short travel = (short)(r->right - r->left - ZBM_SLIDERTHUMB_W);
    if (travel <= 0) return minV;
    long off = thumbLeft - r->left; if (off < 0) off = 0; if (off > travel) off = travel;
    return minV + (off * span + travel / 2) / travel;
}

void CTL_DrawSlider(const Rect* r, long value, long minV, long maxV, Boolean enabled, Boolean pressed) {
    if (!r || r->right - r->left < ZBM_SLIDERTHUMB_W + 4) return;
    short midY = (short)((r->top + r->bottom) / 2);
    short ty = (short)(midY - 2);                                        /* the track: 4 rows centred on the control */
    UInt32 dark = Shade(kTrackDark, 0, !enabled), light = Shade(kTrackLight, 0, !enabled);
    FillSolid(r->left, ty, r->right, (short)(ty + 4), dark);
    FillSolid((short)(r->left + 2), (short)(ty + 1), (short)(r->right - 2), (short)(ty + 3), light);
    Rect thumb; CTL_SliderThumbRect(r, value, minV, maxV, &thumb);
    PaintBaked(zbm_sliderthumb, ZBM_SLIDERTHUMB_W, ZBM_SLIDERTHUMB_H, &thumb, enabled, pressed);
}

/* ---- the progress bar (CDEF 5) ------------------------------------------------------------------------------------
 * From the supplied drawing: a 1 px black frame on a black track, and a bevelled periwinkle fill (light top two rows,
 * a darker bottom row and right edge). */
void CTL_DrawProgress(const Rect* r, long value, long maxV, Boolean enabled) {
    if (!r || r->right - r->left < 4 || r->bottom - r->top < 6) return;
    FillSolid(r->left, r->top, r->right, r->bottom, 0xFF000000u);
    long span = maxV > 0 ? maxV : 1;
    long v = value < 0 ? 0 : (value > span ? span : value);
    short inner = (short)(r->right - r->left - 2);
    short w = (short)(v * inner / span);
    if (w <= 0) return;
    short l = (short)(r->left + 1), t = (short)(r->top + 1), b = (short)(r->bottom - 1), rr = (short)(l + w);
    FillSolid(l, t, rr, b, Shade(0xFF9694D8u, 0, !enabled));                         /* face */
    FillSolid(l, t, rr, (short)(t + 1), Shade(0xFFBDBAFFu, 0, !enabled));            /* highlight rows */
    FillSolid(l, (short)(t + 1), rr, (short)(t + 2), Shade(0xFFB9B7FFu, 0, !enabled));
    FillSolid(l, (short)(b - 1), rr, b, Shade(0xFF7B79B1u, 0, !enabled));            /* bottom shade */
    if (w > 2) FillSolid((short)(rr - 1), (short)(t + 2), rr, (short)(b - 1), Shade(0xFF8280BBu, 0, !enabled));   /* right edge */
}

/* ---- the table / list box (CDEF 22) ---------------------------------------------------------------------------------
 * From the supplied drawing: a header of cells (the sorted column in purple, the others grey) with 2 px grey gaps, and
 * rows alternating lavender and white, the first row lavender. The outer frame uses the text box's shading (the same
 * border rings, read from the text box's own art) but with square corners (the user's direction). Scroll bars are the
 * caller's. */
/* The striping says which rows are odd and which are even: `row` is the 1-based number of the row in the data (not its
 * place on screen), odd rows are lavender and even rows white - so row 1, the first, is lavender, and a scrolled list keeps
 * each row's colour as it moves. */
UInt32 CTL_ListRowColour(long row) { return (row & 1) ? 0xFFD0CAD4u : 0xFFF7F7F7u; }

void CTL_DrawListBox(const Rect* r, short headerH, short nCols, const short colRight[], short selCol, short rowH, long firstRow) {
    if (!r || r->right - r->left < 6 || r->bottom - r->top < 6) return;
    const UInt32 gridColour = 0xFF808080u;                                /* the gaps inside the header, from the drawing */
    /* the text box's border rings, outermost first: the left strip of its art runs from the edge to its face colour */
    short ring = 0;
    while (ring < kZS_editframe.lw && kZS_editframe.l[ring] != kZS_editframe.c[0]) ring++;
    if (ring == 0) ring = 1;
    if (r->right - r->left < 2 * ring + 4 || r->bottom - r->top < 2 * ring + 4) return;
    for (short i = 0; i < ring; i++)                                      /* square rings: no rounded corners */
        FillSolid((short)(r->left + i), (short)(r->top + i), (short)(r->right - i), (short)(r->bottom - i), Shade(kZS_editframe.l[i], 0, 0));
    short bodyTop = (short)(r->top + ring);
    short inL = (short)(r->left + ring), inR = (short)(r->right - ring), inB = (short)(r->bottom - ring);
    if (headerH > 0 && nCols > 0 && colRight) {
        FillSolid(inL, bodyTop, inR, (short)(bodyTop + headerH + 2), gridColour);   /* header strip and the line under it */
        short x = inL;
        for (short i = 0; i < nCols; i++) {
            short xr = (short)(r->left + colRight[i]); if (xr > inR) xr = inR;
            if (xr > x) FillSolid(x, bodyTop, xr, (short)(bodyTop + headerH), i == selCol ? 0xFFA386B4u : 0xFF9D9D9Du);
            x = (short)(xr + 2);                                          /* a 2 px gap between cells */
        }
        bodyTop = (short)(bodyTop + headerH + 2);
    }
    if (rowH < 4) rowH = 4;
    long row = firstRow;
    for (short y = bodyTop; y < inB; y = (short)(y + rowH), row++) {
        short yb = (short)(y + rowH); if (yb > inB) yb = inB;
        FillSolid(inL, y, inR, yb, CTL_ListRowColour(row));
    }
}

/* The horizontal splitter, for panes stacked top and bottom: the vertical one turned a quarter. */
void CTL_DrawSplitterH(const Rect* r, Boolean enabled) {
    if (!r || r->bottom - r->top < CTL_SPLITTER_W || r->right <= r->left) return;
    UInt32 rail = Shade(0xFF727272u, 0, !enabled), dot = Shade(0xFF929292u, 0, !enabled);
    FillSolid(r->left, r->top, r->right, (short)(r->top + 2), rail);
    FillSolid(r->left, (short)(r->top + CTL_SPLITTER_W - 2), r->right, (short)(r->top + CTL_SPLITTER_W), rail);
    short y = (short)(r->top + CTL_SPLITTER_W / 2), x0 = (short)((r->left + r->right) / 2 - 3);
    if (x0 < r->left) return;
    for (short i = 0; i < 4; i++) FillSolid((short)(x0 + 2 * i), y, (short)(x0 + 2 * i + 1), (short)(y + 1), dot);
}

/* Image well (CDEF 11): derived from the text box frame - the same inset border around the picture. */
void CTL_DrawImageWell(const Rect* r, Boolean enabled) { CTL_DrawEditFrame(r, enabled); }

/* Placard (CDEF 14): a small diamond button, three states from the drawing: 0 normal, 1 pressed, 2 selected (purple). */
void CTL_DrawPlacard(short left, short top, short state, Boolean enabled) {
    static const uint32_t* const bits[3] = { zbm_placard0, zbm_placard1, zbm_placard2 };
    if (state < 0 || state > 2) state = 0;
    Rect b; SetRect(&b, left, top, (short)(left + CTL_PLACARD_SIZE), (short)(top + CTL_PLACARD_SIZE));
    PaintBaked(bits[state], CTL_PLACARD_SIZE, CTL_PLACARD_SIZE, &b, enabled, false);
}

/* Chasing arrows (CDEF 7): one drawing (32 x 32) turned in 30 degree steps; phase 0..11 is a full turn, clockwise. Each
 * 16 x 16 output pixel samples the drawing four times, and is painted when at least two land on ink. */
void CTL_DrawChasingArrows(short left, short top, short phase, Boolean enabled) {
    static const short sinT[12] = { 0, 128, 222, 256, 222, 128, 0, -128, -222, -256, -222, -128 };
    phase = (short)(((phase % 12) + 12) % 12);
    int s = sinT[phase], c = sinT[(phase + 3) % 12];
    for (int y = 0; y < CTL_CHASING_SIZE; y++) {
        for (int x = 0; x < CTL_CHASING_SIZE; x++) {
            int hits = 0; UInt32 ink = 0;
            for (int i = 0; i < 4; i++) {
                int qx = 4 * x + 1 + 2 * (i & 1) - 32, qy = 4 * y + 1 + 2 * (i >> 1) - 32;   /* quarter pixels from the centre */
                int sx = 16 + ((qx * c - qy * s) >> 9), sy = 16 + ((qx * s + qy * c) >> 9);   /* back into the drawing */
                if (sx < 0 || sy < 0 || sx >= ZBM_CHASING_W || sy >= ZBM_CHASING_H) continue;
                UInt32 p = zbm_chasing[sy * ZBM_CHASING_W + sx];
                if ((p >> 24) >= 128) { hits++; ink = p; }
            }
            if (hits >= 2) FillSolid((short)(left + x), (short)(top + y), (short)(left + x + 1), (short)(top + y + 1), Shade(ink, 0, !enabled));
        }
    }
}

/* Busy progress bar: a full bar with a barber pole, light and dark diagonal bands that creep to the right as `phase`
 * (any number, one step per tick) grows. */
void CTL_DrawProgressBusy(const Rect* r, long phase, Boolean enabled) {
    if (!r || r->right - r->left < 4 || r->bottom - r->top < 6) return;
    FillSolid(r->left, r->top, r->right, r->bottom, 0xFF000000u);
    UInt32 dark = Shade(0xFF9694D8u, 0, !enabled), light = Shade(0xFFBDBAFFu, 0, !enabled), shade = Shade(0xFF7B79B1u, 0, !enabled);
    short t = (short)(r->top + 1), b = (short)(r->bottom - 1);
    for (short y = t; y < b; y++) {
        short run = (short)(r->left + 1);
        for (short x = (short)(r->left + 1); x < r->right - 1; x++) {
            long k = (long)(x + y - r->top - r->left - 1) - phase;                 /* the diagonal: x + y is constant along a band */
            UInt32 col = (y == b - 1) ? shade : ((((k % 12) + 12) % 12) < 6 ? light : dark);
            UInt32 next = 0; Boolean last = (x == r->right - 2);
            if (!last) {
                long k2 = (long)(x + 1 + y - r->top - r->left - 1) - phase;
                next = (y == b - 1) ? shade : ((((k2 % 12) + 12) % 12) < 6 ? light : dark);
            }
            if (last || next != col) { FillSolid(run, y, (short)(x + 1), (short)(y + 1), col); run = (short)(x + 1); }
        }
    }
}

/* Window header (CDEF 21): the strip under a title bar (the Finder's "n items / available" line) looks like a table
 * header button: the same grey cell, with the same 2 px line beneath it. */
void CTL_DrawWindowHeader(const Rect* r) {
    if (!r || r->bottom - r->top < 3) return;
    FillSolid(r->left, r->top, r->right, (short)(r->bottom - 2), 0xFF9D9D9Du);
    FillSolid(r->left, (short)(r->bottom - 2), r->right, r->bottom, 0xFF808080u);
}

/* ---- the group box (CDEF 10) ---------------------------------------------------------------------------------------
 * A rounded panel: a purple face in a 2 px muted-purple border, with a bold title centred at the top. The colours are
 * ESTIMATES read off the chat image (the drawing is not on disk yet); they will be sampled once it is. */
#define kGroupBorder 0xFF7B5C85u
#define kGroupFace   0xFFCC7BF9u
#define kGroupTitle  0xFF2B1F35u

/* a rounded filled rectangle with a small corner radius (stepped, no anti-aliasing) */
static void FillRound(short l, short t, short r, short b, short rad, UInt32 argb) {
    static const short inset3[3] = { 2, 1, 0 }, inset5[5] = { 3, 2, 1, 1, 0 };
    const short* in = rad >= 5 ? inset5 : inset3;
    short n = rad >= 5 ? 5 : 3;
    if (r - l < 2 * n || b - t < 2 * n) { FillSolid(l, t, r, b, argb); return; }
    for (short i = 0; i < n; i++) {
        FillSolid((short)(l + in[i]), (short)(t + i), (short)(r - in[i]), (short)(t + i + 1), argb);
        FillSolid((short)(l + in[i]), (short)(b - i - 1), (short)(r - in[i]), (short)(b - i), argb);
    }
    FillSolid(l, (short)(t + n), r, (short)(b - n), argb);
}

void CTL_DrawGroupBox(const Rect* r, const unsigned char* title, Boolean enabled) {
    if (!r || r->right - r->left < 12 || r->bottom - r->top < 12) return;
    FillRound(r->left, r->top, r->right, r->bottom, 5, Shade(kGroupBorder, 0, !enabled));
    FillRound((short)(r->left + 2), (short)(r->top + 2), (short)(r->right - 2), (short)(r->bottom - 2), 3, Shade(kGroupFace, 0, !enabled));
    if (title && title[0] > 0) {
        TextFont(0); TextSize(12); TextFace(1);
        short w = StringWidth(title);
        UInt32 ink = Shade(kGroupTitle, 0, !enabled);
        RGBColor c = { (unsigned short)(((ink >> 16) & 0xFF) * 0x101), (unsigned short)(((ink >> 8) & 0xFF) * 0x101), (unsigned short)((ink & 0xFF) * 0x101) };
        RGBForeColor(&c);
        MoveTo((short)((r->left + r->right - w) / 2), (short)(r->top + 14));
        DrawString(title);
        TextFace(0);
        ForeColor(blackColor);
    }
}

/* One tab's box: the 1 px border and the face; a selected tab is open at the bottom so it joins the pane. */
void CTL_DrawTab(const Rect* tab, Boolean selected) {
    const CDEFTab* t = &kCDEF8;
    Paint(tab, t->outline);
    Rect in = *tab; in.left++; in.top++; in.right--;
    in.bottom = selected ? tab->bottom : (short)(tab->bottom - 1);
    Paint(&in, selected ? t->faceSelected : t->face);
}

/* The pane under a tab bar: the tab outline round the selected tab's face. */
void CTL_DrawTabPane(const Rect* r, Boolean enabled) {
    const CDEFTab* t = &kCDEF8;
    Paint(r, Shade(t->outline, 0, !enabled));
    Rect in = *r; InsetRect(&in, 1, 1);
    Paint(&in, Shade(t->faceSelected, 0, !enabled));
}

short CTL_DrawTabs(const Rect* bounds, const unsigned char* const titles[], short count, short selected, Boolean enabled) {
    if (!bounds || !titles || count <= 0) return bounds ? bounds->left : 0;
    const CDEFTab* t = &kCDEF8;
    short x = bounds->left;

    TextFont(0); TextSize(12); TextFace(0);
    for (short i = 0; i < count; i++) {
        Boolean sel = (i == selected);
        short w = (short)(StringWidth(titles[i]) + 2 * t->padding);
        if (x + w > bounds->right) w = (short)(bounds->right - x);
        if (w < 4) break;

        Rect tab; SetRect(&tab, x, bounds->top, (short)(x + w), bounds->bottom);
        CTL_DrawTab(&tab, sel);

        short textV = (short)(bounds->top + ((bounds->bottom - bounds->top) + 9) / 2 - 1);
        RGBColor ink = { (unsigned short)(((enabled ? t->text : t->textDisabled) >> 16 & 0xFF) * 0x101),
                         (unsigned short)(((enabled ? t->text : t->textDisabled) >> 8 & 0xFF) * 0x101),
                         (unsigned short)(((enabled ? t->text : t->textDisabled) & 0xFF) * 0x101) };
        RGBForeColor(&ink);
        MoveTo((short)(x + t->padding), textV);
        DrawString(titles[i]);
        ForeColor(blackColor);
        x = (short)(x + w - 1);                                          /* neighbouring tabs share a border */
    }
    return x;
}

static UInt16 be16(const unsigned char* p) { return (UInt16)((p[0] << 8) | p[1]); }
static UInt32 be32(const unsigned char* p) {
    return ((UInt32)p[0] << 24) | ((UInt32)p[1] << 16) | ((UInt32)p[2] << 8) | p[3];
}

/* the record's bytes if it is one of ours with at least `need` bytes, else NULL */
static const unsigned char* Record(SInt16 id, long need) {
    Handle h = GetResource(FOURCC('C','D','E','F'), id);
    if (!h || !*h || GetResourceSizeOnDisk(h) < need) return NULL;
    const unsigned char* r = (const unsigned char*)*h;
    if (r[0] != 'L' || r[1] != 'Z' || r[2] != 'D' || r[3] != 'F' || be16(r + 4) != kRecordVersion) return NULL;
    return r;
}

int ControlDef_LoadFromSystem(void) {
    int taken = 0;

    const unsigned char* r = Record(0, 28);
    if (r) {
        kCDEF0.edge = be32(r + 8);   kCDEF0.face = be32(r + 12);   kCDEF0.gap = be32(r + 16);
        kCDEF0.pressed = be32(r + 20);   kCDEF0.dim = be32(r + 24);
        taken++;
    }

    r = Record(1, 36);
    if (r) {
        SInt16 margin = (SInt16)be16(r + 6);
        if (margin >= 1 && margin <= 4) {
            kCDEF1.margin = margin;
            kCDEF1.border = be32(r + 8);   kCDEF1.face = be32(r + 12);   kCDEF1.facePressed = be32(r + 16);
            kCDEF1.arrow = be32(r + 20);  kCDEF1.arrowOff = be32(r + 24);
            kCDEF1.thumb = be32(r + 28);  kCDEF1.thumbPressed = be32(r + 32);
            taken++;
        }
    }

    r = Record(8, 28);
    if (r) {
        SInt16 pad = (SInt16)be16(r + 6);
        if (pad >= 2 && pad <= 32) {
            kCDEF8.padding = pad;
            kCDEF8.outline = be32(r + 8);   kCDEF8.face = be32(r + 12);   kCDEF8.faceSelected = be32(r + 16);
            kCDEF8.text = be32(r + 20);     kCDEF8.textDisabled = be32(r + 24);
            taken++;
        }
    }

    serial_puts(taken == 3 ? "[ControlDef] CDEF 0, 1 and 8 loaded from the System file\n"
                           : "[ControlDef] using built-in control definitions (System file records missing or invalid)\n");
    return taken;
}

/* Which tab (0-based) is under `pt`, or -1: the same widths CTL_DrawTabs lays out. */
short CTL_TabHit(const Rect* bounds, const unsigned char* const titles[], short count, Point pt) {
    if (!bounds || !titles || !PtInRect(pt, bounds)) return -1;
    TextFont(0); TextSize(12); TextFace(0);
    short x = bounds->left;
    for (short i = 0; i < count; i++) {
        short w = (short)(StringWidth(titles[i]) + 2 * kCDEF8.padding);
        if (x + w > bounds->right) w = (short)(bounds->right - x);
        if (w < 4) break;
        if (pt.h >= x && pt.h < x + w) return i;
        x = (short)(x + w - 1);
    }
    return -1;
}
