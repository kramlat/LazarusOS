/*
 * CursorManager.c - QuickDraw Cursor Management with System 7 Resources
 *
 * Manages standard System 7 cursors using embedded resource data.
 *
 * Copyright (c) 2024 System7.1-Portable Project
 * MIT License
 */

#include <limits.h>
#include <string.h>

#include "QuickDraw/QuickDrawInternal.h"
#include "SystemTypes.h"
#include "System71StdLib.h"

#include "EventManager/EventManager.h"
#include "MemoryMgr/MemoryManager.h"
#include "QuickDraw/QuickDraw.h"
#include "SystemInternal.h"

/* Standard cursor definitions */
static const Cursor* gArrowCursor = NULL;
static const Cursor* gIBeamCursor = NULL;
static const Cursor* gCrosshairCursor = NULL;
static const Cursor* gWatchCursor = NULL;

#define CURSOR_DIM 16
#include "watch_cursors.h"          /* the watch's spin frames: WATCH_FRAME_COUNT, kWatchFrameData */
#include "watch_crsr.h"             /* the same frames as colour crsr resources */
#define WATCH_SPIN_STEPS WATCH_FRAME_COUNT

static const Cursor kArrowCursorResource = {
    .data = {
        /* The classic QuickDraw arrow (qd.arrow): black body, white outline. */
        0x0000, 0x4000, 0x6000, 0x7000,
        0x7800, 0x7C00, 0x7E00, 0x7F00,
        0x7F80, 0x7C00, 0x6C00, 0x4600,
        0x0600, 0x0300, 0x0300, 0x0000
    },
    .mask = {
        0xC000, 0xE000, 0xF000, 0xF800,
        0xFC00, 0xFE00, 0xFF00, 0xFF80,
        0xFFC0, 0xFFC0, 0xFE00, 0xEF00,
        0xCF00, 0x0780, 0x0780, 0x0300
    },
    .hotSpot = {1, 1}
};

static const Cursor kIBeamCursorResource = {
    .data = {
        0x0C60, 0x0280, 0x0100, 0x0100,
        0x0100, 0x0100, 0x0100, 0x0100,
        0x0100, 0x0100, 0x0100, 0x0100,
        0x0100, 0x0100, 0x0280, 0x0C60
    },
    .mask = {
        0x0000, 0x0000, 0x0000, 0x0000,
        0x0000, 0x0000, 0x0000, 0x0000,
        0x0000, 0x0000, 0x0000, 0x0000,
        0x0000, 0x0000, 0x0000, 0x0000
    },
    .hotSpot = {4, 7}
};

static const Cursor kCrosshairCursorResource = {
    .data = {
        0x0400, 0x0400, 0x0400, 0x0400,
        0x0400, 0xFFE0, 0x0400, 0x0400,
        0x0400, 0x0400, 0x0400, 0x0400,
        0x0000, 0x0000, 0x0000, 0x0000
    },
    .mask = {
        0x0000, 0x0000, 0x0000, 0x0000,
        0x0000, 0x0000, 0x0000, 0x0000,
        0x0000, 0x0000, 0x0000, 0x0000,
        0x0000, 0x0000, 0x0000, 0x0000
    },
    .hotSpot = {5, 5}
};

/* The watch cursor is the first spin frame; the rest come from the same table. */
static void CursorManager_LoadWatchFrame(int frame, Cursor* dest) {
    memset(dest, 0, sizeof(Cursor));
    for (int row = 0; row < CURSOR_DIM; ++row) {
        dest->data[row] = kWatchFrameData[frame].data[row];
        dest->mask[row] = kWatchFrameData[frame].mask[row];
    }
    dest->hotSpot.v = kWatchFrameData[frame].hotV;
    dest->hotSpot.h = kWatchFrameData[frame].hotH;
}

static Cursor kWatchCursorResource;   /* filled from frame 0 by InitStandardCursors */

typedef struct {
    Cursor currentImage;
    Boolean hasCursor;
    Point hotSpot;
    SInt16 hideLevel;
    Boolean obscured;
    Boolean revealOnMove;
    Boolean watchActive;
    short watchPhase;
    Boolean watchFramesReady;
    Cursor watchFrames[WATCH_SPIN_STEPS];
    /* Colour version of the current cursor (a crsr), if it has one. The 1-bit
     * Cursor in currentImage is always valid and is what draws when it does not. */
    Boolean hasColor;
    uint32_t colorImage[CURSOR_DIM * CURSOR_DIM];
    Point lastMouse;
    Boolean lastMouseValid;
    Point obscurePoint;
} CursorState;

static CursorState gCursorState = {
    .hasCursor = false,
    .hotSpot = {0, 0},
    .hideLevel = 0,
    .obscured = false,
    .revealOnMove = false,
    .watchActive = false,
    .watchPhase = 0,
    .watchFramesReady = false,
    .lastMouse = {0, 0},
    .lastMouseValid = false,
    .obscurePoint = {0, 0}
};

extern void InvalidateCursor(void);

/* Check if menu tracking is active - don't switch cursor during menu operations */
extern Boolean IsMenuTrackingNew(void);

static inline UInt16 cursor_get_bit(UInt16 row, int col) {
    return (UInt16)((row >> (15 - col)) & 0x1);
}

static inline void cursor_set_bit(UInt16* row, int col, UInt16 value) {
    UInt16 mask = (UInt16)(0x8000 >> col);
    if (value) {
        *row |= mask;
    } else {
        *row &= (UInt16)~mask;
    }
}

static inline Boolean CursorManager_ShouldBeVisible(void) {
    return gCursorState.hasCursor &&
           (gCursorState.hideLevel == 0) &&
           !gCursorState.obscured;
}

static void CursorManager_CopyCursor(const Cursor* src, Cursor* dst) {
    memcpy(dst, src, sizeof(Cursor));
}

static void CursorManager_SetCursorInternal(const Cursor* crsr, Boolean watchActive) {
    if (!crsr) {
        return;
    }

    /* Don't allow cursor changes while menu is being tracked */
    if (IsMenuTrackingNew()) {
        return;
    }

    CursorManager_CopyCursor(crsr, &gCursorState.currentImage);
    gCursorState.hasCursor = true;
    /* Explicit field copy to avoid ARM64 struct assignment hang */
    gCursorState.hotSpot.h = crsr->hotSpot.h;
    gCursorState.hotSpot.v = crsr->hotSpot.v;
    gCursorState.watchActive = watchActive;
    gCursorState.hasColor = false;
    if (!watchActive) {
        gCursorState.watchPhase = 0;
    }

    InvalidateCursor();
}

const uint32_t* CursorManager_GetCurrentColorImage(void);

/* ---- 'crsr' (colour cursor) resources ----------------------------------
 * A crsr is a big-endian CCrsr (96 bytes: type, offsets to the PixMap and the
 * pixels, a 1-bit fallback bitmap and mask, hot spot) followed by a PixMap, its
 * pixel data and a ColorTable, all addressed by byte offsets from the start of
 * the resource. Parsed here without trusting any offset. */
static uint16_t crsr_be16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t crsr_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

/* Returns false if this is not a usable 16x16 colour cursor, and then the caller
 * keeps using the 1-bit CURS. On success argb[] holds the 16x16 colour image. */
static Boolean CursorManager_ParseCrsr(const uint8_t* r, uint32_t len, uint32_t argb[CURSOR_DIM * CURSOR_DIM]) {
    if (len < 96 || crsr_be16(r) != 0x8001) return false;
    uint32_t mapOff = crsr_be32(r + 2), dataOff = crsr_be32(r + 6);
    if (mapOff > len || len - mapOff < 50) return false;

    const uint8_t* pm = r + mapOff;
    uint16_t rowBytes = crsr_be16(pm + 4);
    if (!(rowBytes & 0x8000)) return false;                  /* a PixMap, not a BitMap */
    rowBytes &= 0x3FFF;
    if (crsr_be16(pm + 10) - crsr_be16(pm + 6) != CURSOR_DIM ||
        crsr_be16(pm + 12) - crsr_be16(pm + 8) != CURSOR_DIM) return false;
    uint16_t depth = crsr_be16(pm + 0x20);
    if (depth != 1 && depth != 2 && depth != 4 && depth != 8) return false;
    if (rowBytes < (CURSOR_DIM * depth + 7) / 8) return false;

    uint32_t clutOff = crsr_be32(pm + 0x2A);
    if (dataOff > len || len - dataOff < (uint32_t)rowBytes * CURSOR_DIM) return false;
    if (clutOff > len || len - clutOff < 8) return false;
    uint32_t entries = (uint32_t)crsr_be16(r + clutOff + 6) + 1;   /* ctSize is count - 1 */
    if (len - clutOff - 8 < entries * 8) return false;
    const uint8_t* table = r + clutOff + 8;

    for (int y = 0; y < CURSOR_DIM; ++y) {
        const uint8_t* row = r + dataOff + (uint32_t)y * rowBytes;
        for (int x = 0; x < CURSOR_DIM; ++x) {
            int bit = x * depth;
            unsigned idx = (row[bit / 8] >> (8 - depth - (bit % 8))) & ((1u << depth) - 1);
            const uint8_t* e = NULL;                          /* by value, else by position */
            for (uint32_t k = 0; k < entries && !e; ++k) {
                if (crsr_be16(table + k * 8) == idx) e = table + k * 8;
            }
            if (!e && idx < entries) e = table + idx * 8;
            if (!e) return false;
            argb[y * CURSOR_DIM + x] = 0xFF000000u | ((uint32_t)e[2] << 16) | ((uint32_t)e[4] << 8) | e[6];
        }
    }
    return true;
}

/* Use watch frame `frame`'s crsr as the colour image of the current cursor.
 * Anything wrong with it leaves the 1-bit CURS to draw. */
static void CursorManager_UseWatchColor(int frame) {
    if (frame < 0 || frame >= WATCH_CRSR_FRAMES) {
        return;
    }
    gCursorState.hasColor =
        CursorManager_ParseCrsr(kWatchCrsr[frame], kWatchCrsrSize[frame], gCursorState.colorImage);
}

/* The colour image of the current cursor, or NULL to draw the 1-bit cursor. */
const uint32_t* CursorManager_GetCurrentColorImage(void) {
    extern Boolean Appearance_IsMonochrome(void);   /* kernel service: monochrome draws the CURS */
    return (gCursorState.hasColor && !Appearance_IsMonochrome()) ? gCursorState.colorImage : NULL;
}

/* The spin animation is the authentic watch frames, in order. */
static void CursorManager_BuildWatchFrames(void) {
    for (int frame = 0; frame < WATCH_SPIN_STEPS; ++frame) {
        CursorManager_LoadWatchFrame(frame, &gCursorState.watchFrames[frame]);
    }
    gCursorState.watchFramesReady = true;
}

/* Initialize standard cursors from resources */
static OSErr InitStandardCursors(void) {
    gArrowCursor = &kArrowCursorResource;
    gIBeamCursor = &kIBeamCursorResource;
    gCrosshairCursor = &kCrosshairCursorResource;
    CursorManager_LoadWatchFrame(0, &kWatchCursorResource);
    gWatchCursor = &kWatchCursorResource;

    /* Explicit field copy to avoid ARM64 struct assignment hang */
    gCursorState.hotSpot.h = kArrowCursorResource.hotSpot.h;
    gCursorState.hotSpot.v = kArrowCursorResource.hotSpot.v;
    gCursorState.watchFramesReady = false;
    gCursorState.watchPhase = 0;

    return noErr;
}

/* Set cursor to arrow */
void InitCursor(void) {
    /* Don't switch cursor while a menu is being tracked */
    if (IsMenuTrackingNew()) {
        return;
    }

    if (!gArrowCursor) {
        if (InitStandardCursors() != noErr) {
            return;
        }
    }

    if (gArrowCursor) {
        CursorManager_SetCursorInternal(gArrowCursor, false);
    }
}

/* Set cursor from resource ID */
void SetCursor(const Cursor* crsr) {
    /* Don't switch cursor while a menu is being tracked */
    if (IsMenuTrackingNew()) {
        return;
    }

    CursorManager_SetCursorInternal(crsr, false);
}

/* Forward declarations for functions used externally */
void SetWatchCursor(void);
const Cursor* CursorManager_GetIBeamCursor(void);

/*
 * SetWatchCursor - Show the animated watch (busy) cursor.
 * Call SpinCursor() periodically during long operations to animate it.
 * Call InitCursor() when the operation finishes to restore the arrow.
 */
void SetWatchCursor(void) {
    if (gWatchCursor) {
        CursorManager_SetCursorInternal(gWatchCursor, true);
        CursorManager_UseWatchColor(0);
    }
}

/* Get cursor from resource */
CursHandle GetCursor(short cursorID) {
    /* Load CURS resource from Resource Manager */
    extern Handle GetResource(ResType theType, ResID theID);

    /* CURS resource type is 'CURS' = 0x43555253 */
    return (CursHandle)GetResource(0x43555253, cursorID);
}

const Cursor* CursorManager_GetIBeamCursor(void) {
    return gIBeamCursor;
}

const Cursor* CursorManager_GetCurrentCursorImage(void) {
    return gCursorState.hasCursor ? &gCursorState.currentImage : NULL;
}

Point CursorManager_GetCursorHotspot(void) {
    return gCursorState.hotSpot;
}

/* Show/hide cursor */
void ShowCursor(void) {
    /* The hide level must always balance, even while a menu is tracked: TrackMenu lifts the pointer itself
     * (CursorLift), so it stays hidden for the whole track, and an early return here leaked one level per
     * menu draw and left the pointer gone for every dialog afterwards. */
    Boolean wasVisible = CursorManager_ShouldBeVisible();
    if (gCursorState.hideLevel > 0) {
        gCursorState.hideLevel--;
    }
    Boolean isVisible = CursorManager_ShouldBeVisible();

    if (!wasVisible && isVisible) {
        InvalidateCursor();
    }
}

/* A modal loop always owns a visible pointer: whatever hid it (menu, drag, animation) must not carry into the dialog. */
void CursorManager_ForceVisible(void) {
    gCursorState.hideLevel = 0;
    gCursorState.obscured = false;
    InvalidateCursor();
}

void HideCursor(void) {
    if (gCursorState.hideLevel < SHRT_MAX) {
        gCursorState.hideLevel++;
    }

    /* Deliberately no InvalidateCursor() here.
     *
     * InvalidateCursor discards the saved background without putting it back,
     * so calling it on the way to hidden threw away the only record of what
     * was underneath the arrow. UpdateCursorDisplay's hidden path then found
     * nothing to restore and returned, leaving the cursor painted on the
     * screen for as long as it stayed hidden - every caller that hid the
     * cursor to draw underneath it stamped an arrow into whatever it drew.
     * Leaving the saved pixels in place lets that path erase properly.
     *
     * ShowCursor still invalidates on the way back, which is the correct place
     * for it: the pointer has usually moved while hidden, so the background is
     * stale and must not be written back over the new location. */
}

/* Obscure cursor until mouse moves */
void ObscureCursor(void) {
    if (gCursorState.hideLevel != 0 || gCursorState.obscured) {
        return;
    }

    Point mousePoint;
    if (gCursorState.lastMouseValid) {
        mousePoint = gCursorState.lastMouse;
    } else {
        GetMouse(&mousePoint);
        gCursorState.lastMouse = mousePoint;
        gCursorState.lastMouseValid = true;
    }

    gCursorState.obscured = true;
    gCursorState.revealOnMove = true;
    gCursorState.obscurePoint = mousePoint;

    InvalidateCursor();
}

void CursorManager_HandleMouseMotion(Point newPos) {
    Boolean moved = !gCursorState.lastMouseValid ||
                    newPos.h != gCursorState.lastMouse.h ||
                    newPos.v != gCursorState.lastMouse.v;

    gCursorState.lastMouse = newPos;
    gCursorState.lastMouseValid = true;

    if (!moved) {
        return;
    }

    if (gCursorState.obscured && gCursorState.revealOnMove) {
        gCursorState.obscured = false;
        gCursorState.revealOnMove = false;
        if (gCursorState.hideLevel == 0) {
            InvalidateCursor();
        }
    }
}

int IsCursorVisible(void) {
    return CursorManager_ShouldBeVisible();
}

/* Spin the watch cursor (animated wait) */
void SpinCursor(short increment) {
    /* Don't spin cursor while menu is being tracked */
    if (IsMenuTrackingNew()) {
        return;
    }

    if (!gCursorState.watchActive || !gWatchCursor) {
        return;
    }

    if (increment <= 0) {
        increment = 1;
    }

    if (!gCursorState.watchFramesReady) {
        CursorManager_BuildWatchFrames();
    }

    gCursorState.watchPhase =
        (short)((gCursorState.watchPhase + increment) % WATCH_SPIN_STEPS);
    CursorManager_SetCursorInternal(
        &gCursorState.watchFrames[gCursorState.watchPhase], true);
    CursorManager_UseWatchColor(gCursorState.watchPhase);
}
