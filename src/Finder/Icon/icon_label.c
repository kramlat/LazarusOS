/* Shared Label Renderer
 * Reuses perfected text rendering from HD icon
 */

#include "Finder/Icon/icon_label.h"
#include "Finder/Icon/icon_types.h"
#include <string.h>
#include <stdint.h>
#include "System71StdLib.h"
#include "QuickDraw/QuickDraw.h"
#include "Finder/Icon/icon_port.h"

/* CRITICAL FIX: Disable logging on ARM64 - serial_logf uses va_list which hangs */
#if defined(__aarch64__) || defined(__arm64__)
#define FINDER_ICON_LOG_DEBUG(fmt, ...) ((void)0)
#else
#define FINDER_ICON_LOG_DEBUG(fmt, ...) serial_logf(kLogModuleFinder, kLogLevelDebug, fmt, ##__VA_ARGS__)
#endif

#include "FontManager/UnicodeFont.h"

/* Labels are UTF-8: each name is decoded into code points and drawn with Unifont. */

/* The background behind an unselected label. White in folder windows; the desktop
 * sets its own (pastel purple) while it draws its icons. */
static uint32_t gLabelBackground = 0xFFFFFFFFu;
void IconLabel_SetBackground(uint32_t argb) { gLabelBackground = argb; }

/* Draw rectangle */
static void FillRectLocal(int left, int top, int right, int bottom, uint32_t color) {
    for (int y = top; y < bottom; y++) {
        for (int x = left; x < right; x++) {
            IconPort_WritePixel(x, y, color);
        }
    }
}

/* Draw character using direct bitmap rendering (perfected from HD icon) */
/*
 * Italic labels.
 *
 * The Finder draws an alias's name in italics, and this label renderer draws
 * Chicago from a bitmap strike rather than through QuickDraw, so TextFace has
 * nothing to act on. Italic is a shear: each row is pushed right in
 * proportion to its height above the baseline, which is what QuickDraw does
 * to synthesise an italic from an upright face.
 *
 * gItalicLabel is set for the duration of one label. Drawing and measuring
 * both read it, so the background and centring account for the lean instead
 * of being computed for an upright name and drawn slanted.
 */
static bool gItalicLabel = false;

#define kIconLabelItalicLean 3   /* pixels of lean over the glyph's height */

static int IconLabel_Shear(int row) {
    if (!gItalicLabel) return 0;
    return ((14 - row) * kIconLabelItalicLean) / 14;
}

void IconLabel_SetItalic(bool slanted) {
    gItalicLabel = slanted;
}

static void DrawGlyphBitmap(uint32_t cp, int x, int y, uint32_t color) {
    int isWide = 0;
    const uint8_t* g = UF_GlyphOrReplacement(cp, &isWide);
    if (!g) return;
    for (int row = 0; row < UF_HEIGHT; row++) {
        uint32_t bits = isWide ? ((uint32_t)g[row * 2] << 8 | g[row * 2 + 1]) << 16 : (uint32_t)g[row] << 24;
        for (int col = 0; col < (isWide ? 16 : 8); col++) {
            if (bits & (0x80000000u >> col)) {
                IconPort_WritePixel(x + col + IconLabel_Shear(row), y + row, color);
            }
        }
    }
}

/* Width of the first `len` bytes of UTF-8 text. */
static int MeasureRun(const char* s, int len) {
    int width = 0;
    for (int i = 0; i < len;) {
        uint32_t cp;
        i += UF_DecodeUTF8(s + i, len - i, &cp);
        width += UF_Advance(cp);
    }
    return width;
}

/* Byte length of the UTF-8 sequence starting at s[i] (never past len). */
static int Utf8Step(const char* s, int i, int len) {
    uint32_t cp;
    return UF_DecodeUTF8(s + i, len - i, &cp);
}

void IconLabel_Measure(const char* name, int* outWidth, int* outHeight) {
    int width = MeasureRun(name, (int)strlen(name));
    if (gItalicLabel) width += kIconLabelItalicLean;
    *outWidth = width;
    *outHeight = UF_HEIGHT;
}

/*
 * The widest a label may be before it wraps.
 *
 * The folder icon grid uses an 80px cell with a 10px gutter (IW/SH in
 * folder_window.c), so a label wider than the cell runs into its neighbour -
 * "Apple Menu Items" and "PrintMonitor Documents" in the System Folder ran
 * straight through the names either side of them. System 7 wraps an icon name
 * onto a second line rather than letting it collide.
 */
#define kIconLabelMaxWidth 88
#define kIconLabelLineStep 17

/* Draw one line of label text, centred on cx and clamped inside the port. */
static void DrawLabelLine(const char* s, int len, int cx, int topY, bool selected) {
    int textWidth = MeasureRun(s, len);
    int textHeight = UF_HEIGHT;
    int textX = cx - (textWidth / 2);
    int padding = 2;

    /* Keep the label inside the port.
     *
     * Centring on the icon alone lets a wide name start at a negative x. In a
     * folder window the first column's icon centre sits at about x=36 while a
     * name like "System Folder" is nearly 90px wide, so the label began off the
     * left edge and rendered as "ystem Folder" with the leading character cut
     * off by the window frame. The same applies at the right edge and to
     * desktop icons near a screen border.
     *
     * Nudging the label back inside is the lesser evil: slightly off-centre
     * beats truncated and unreadable. */
    {
        extern QDGlobals qd;
        GrafPtr port = qd.thePort;
        if (port) {
            int minX = port->portRect.left + padding;
            int maxX = port->portRect.right - padding;
            if (textX + textWidth > maxX) {
                textX = maxX - textWidth;
            }
            if (textX < minX) {
                textX = minX;  /* label wider than the port: favour the start */
            }
        }
    }

    /* Draw background rectangle behind text */
    extern Boolean Appearance_IsMonochrome(void);
    extern uint32_t Appearance_GetHighlightColor(void);
    uint32_t bgColor = selected ? (Appearance_IsMonochrome() ? 0xFF000000u : Appearance_GetHighlightColor())
                     : (Appearance_IsMonochrome() ? 0xFFFFFFFFu : gLabelBackground);
    uint32_t fgColor = selected ? 0xFFFFFFFF : 0xFF000000;  /* White text if selected, black otherwise */

    /* Adjusted background rectangle (perfected from HD icon) */
    FillRectLocal(textX - padding, topY - textHeight + 5,
                  textX + textWidth + 1, topY + 6, bgColor);

    /* Draw text using direct bitmap rendering */
    int currentX = textX;
    for (int i = 0; i < len;) {
        uint32_t cp;
        i += UF_DecodeUTF8(s + i, len - i, &cp);
        DrawGlyphBitmap(cp, currentX, topY - textHeight + 6, fgColor);
        currentX += UF_Advance(cp);
    }
}

/*
 * Draw an icon label, wrapping onto a second line when it is too wide.
 *
 * System 7 breaks a long icon name at a space and centres both halves under the
 * icon. If there is no space to break at - or a half is still too wide - the
 * line is cut and given a trailing ellipsis, which is what the Finder does for
 * a single long word.
 */
void IconLabel_Draw(const char* name, int cx, int topY, bool selected) {
    if (!name) {
        return;
    }

    int len = strlen(name);
    if (MeasureRun(name, len) <= kIconLabelMaxWidth) {
        DrawLabelLine(name, len, cx, topY, selected);
        return;
    }

    /* Break at the last space that still fits on the first line - ordinary
     * greedy wrapping, so "Apple Menu Items" becomes "Apple Menu" / "Items"
     * rather than being balanced across the two lines. */
    int best = -1;
    for (int i = 1; i < len; i++) {
        if (name[i] != ' ') continue;
        if (MeasureRun(name, i) > kIconLabelMaxWidth) break;
        best = i;
    }

    if (best < 0) {
        /* One long word: cut it and mark the cut with an ellipsis. */
        char cut[64];
        int n = 0;
        while (n < len && n < (int)sizeof(cut) - 4) {
            int step = Utf8Step(name, n, len);
            if (n + step > (int)sizeof(cut) - 4 || MeasureRun(name, n + step) > kIconLabelMaxWidth - 12) break;
            for (int k = 0; k < step; k++) cut[n + k] = name[n + k];
            n += step;
        }
        cut[n++] = '.'; cut[n++] = '.'; cut[n++] = '.';
        DrawLabelLine(cut, n, cx, topY, selected);
        return;
    }

    /* Second line may still be too long for one line; cut it the same way. */
    const char* second = name + best + 1;
    int secondLen = len - best - 1;
    if (MeasureRun(second, secondLen) > kIconLabelMaxWidth) {
        char cut[64];
        int n = 0;
        while (n < secondLen && n < (int)sizeof(cut) - 4) {
            int step = Utf8Step(second, n, secondLen);
            if (n + step > (int)sizeof(cut) - 4 || MeasureRun(second, n + step) > kIconLabelMaxWidth - 12) break;
            for (int k = 0; k < step; k++) cut[n + k] = second[n + k];
            n += step;
        }
        cut[n++] = '.'; cut[n++] = '.'; cut[n++] = '.';
        DrawLabelLine(name, best, cx, topY, selected);
        DrawLabelLine(cut, n, cx, topY + kIconLabelLineStep, selected);
        return;
    }

    DrawLabelLine(name, best, cx, topY, selected);
    DrawLabelLine(second, secondLen, cx, topY + kIconLabelLineStep, selected);
}

/* Draw icon with label - main entry point for icon+label rendering */
IconRect Icon_DrawWithLabel(const IconHandle* h, const char* name,
                            int centerX, int iconTopY, bool selected) {
    FINDER_ICON_LOG_DEBUG("Icon_DrawWithLabel: centerX=%d iconTopY=%d name='%s'\n", centerX, iconTopY, name ? name : "NULL");

    /* Draw icon centered at centerX */
    int iconLeft = centerX - 16;  /* 32x32 icon */
    FINDER_ICON_LOG_DEBUG("Icon_DrawWithLabel: calling Icon_Draw32 at X=%d Y=%d selected=%d\n", iconLeft, iconTopY, selected);
    Icon_Draw32(h, iconLeft, iconTopY, selected);

    /* Draw label below icon with proper spacing
     * Icon visibly extends to row 27 (28px tall), label background extends 12px above baseline
     * So baseline needs to be at iconTopY + 28 (icon bottom) + 12 (background height above) = 40 */
    int labelTop = iconTopY + 40;
    IconLabel_SetItalic(h && h->italicLabel);
    IconLabel_Draw(name, centerX, labelTop, selected);
    IconLabel_SetItalic(false);

    /* Return combined bounds for hit testing */
    int textWidth, textHeight;
    IconLabel_Measure(name, &textWidth, &textHeight);

    IconRect bounds;
    bounds.left = iconLeft;
    bounds.top = iconTopY;
    bounds.right = iconLeft + 32;
    bounds.bottom = labelTop + 5;  /* Include label area with adjusted position */

    /* Expand to include label width */
    int labelLeft = centerX - (textWidth / 2) - 2;
    int labelRight = centerX + (textWidth / 2) + 2;
    if (labelLeft < bounds.left) bounds.left = labelLeft;
    if (labelRight > bounds.right) bounds.right = labelRight;

    return bounds;
}

/* Draw icon with label at custom offset - for special icons like Trash */
IconRect Icon_DrawWithLabelOffset(const IconHandle* h, const char* name,
                                  int centerX, int iconTopY, int labelOffset, bool selected) {
    /* Draw icon centered at centerX */
    int iconLeft = centerX - 16;  /* 32x32 icon */
    Icon_Draw32(h, iconLeft, iconTopY, selected);

    /* Draw label with custom offset */
    int labelTop = iconTopY + labelOffset;
    IconLabel_Draw(name, centerX, labelTop, selected);

    /* Return combined bounds for hit testing */
    int textWidth, textHeight;
    IconLabel_Measure(name, &textWidth, &textHeight);

    IconRect bounds;
    bounds.left = iconLeft;
    bounds.top = iconTopY;
    bounds.right = iconLeft + 32;
    bounds.bottom = labelTop + 5;  /* Include label area with adjusted position */

    /* Expand to include label width */
    int labelLeft = centerX - (textWidth / 2) - 2;
    int labelRight = centerX + (textWidth / 2) + 2;
    if (labelLeft < bounds.left) bounds.left = labelLeft;
    if (labelRight > bounds.right) bounds.right = labelRight;

    return bounds;
}
