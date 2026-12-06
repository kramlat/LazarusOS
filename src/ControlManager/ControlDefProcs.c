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

extern void RGBForeColor(const RGBColor*);

extern void serial_puts(const char* s);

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

static UInt32 Shade(UInt32 argb, int pressed, int disabled) {
    int r = (argb >> 16) & 0xFF, g = (argb >> 8) & 0xFF, b = argb & 0xFF;
    if (pressed)  { r = r * 82 / 100; g = g * 82 / 100; b = b * 82 / 100; }
    if (disabled) { r = (r * 40 + 0xD9 * 60) / 100; g = (g * 40 + 0xD9 * 60) / 100; b = (b * 40 + 0xD9 * 60) / 100; }
    return 0xFF000000u | ((UInt32)r << 16) | ((UInt32)g << 8) | (UInt32)b;
}

/* paint an n x n baked bitmap with its top left at box->left/top; pixels that are mostly transparent are left alone */
static void PaintBaked(const uint32_t* bits, int n, const Rect* box, Boolean enabled, Boolean pressed) {
    for (short y = 0; y < n; y++) {
        for (short x = 0; x < n; x++) {
            UInt32 p = bits[y * n + x];
            if ((p >> 24) < 128) continue;                              /* outside the rounded corner / circle */
            Rect px; SetRect(&px, (short)(box->left + x), (short)(box->top + y), (short)(box->left + x + 1), (short)(box->top + y + 1));
            Appearance_PaintRectRGB(&px, Shade(p, pressed && enabled, !enabled));
        }
    }
}

void CTL_DrawCheckBox(const Rect* box, short state, Boolean enabled, Boolean pressed) {
    if (!box) return;
    if (state < 0 || state > 2) state = 0;
    PaintBaked(kZincCheckbox[state], ZCB_SIZE, box, enabled, pressed);
}

/* the radio button (CDEF 0, radio variant): the supplied circles, off / on (dot) / mixed */
#include "ControlManager/zinc_radio.h"

void CTL_DrawRadio(const Rect* box, short state, Boolean enabled, Boolean pressed) {
    if (!box) return;
    if (state < 0 || state > 2) state = 0;
    PaintBaked(kZincRadio[state], ZRB_SIZE, box, enabled, pressed);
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
        Appearance_PaintRectRGB(&tab, t->outline);                       /* border ... */
        Rect in = tab; in.left++; in.top++; in.right--;                    /* ... the face inside it */
        in.bottom = sel ? tab.bottom : (short)(tab.bottom - 1);          /* the selected tab is open at the bottom: it joins the pane */
        Appearance_PaintRectRGB(&in, sel ? t->faceSelected : t->face);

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
    Handle h = GetResource('CDEF', id);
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
