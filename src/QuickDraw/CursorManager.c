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
#define WATCH_SPIN_STEPS WATCH_FRAME_COUNT

static const Cursor kArrowCursorResource = {
    .data = {
        0x0000, 0x07C0, 0x0460, 0x0460,
        0x0460, 0x7C7C, 0x4386, 0x4286,
        0x4386, 0x7C7E, 0x3C7E, 0x0460,
        0x0460, 0x07E0, 0x03E0, 0x0000
    },
    .mask = {
        0x0FC0, 0x0FE0, 0x0FF0, 0x0FF0,
        0xFFFF, 0xFFFE, 0xFC7F, 0xFC7F,
        0xFC7F, 0xFFFF, 0x7FFF, 0x7FFF,
        0x0FF0, 0x0FF0, 0x07F0, 0x03E0
    },
    .hotSpot = {8, 8}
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
    if (!watchActive) {
        gCursorState.watchPhase = 0;
    }

    InvalidateCursor();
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
    /* Don't show cursor while menu is being tracked */
    if (IsMenuTrackingNew()) {
        return;
    }

    Boolean wasVisible = CursorManager_ShouldBeVisible();
    if (gCursorState.hideLevel > 0) {
        gCursorState.hideLevel--;
    }
    Boolean isVisible = CursorManager_ShouldBeVisible();

    if (!wasVisible && isVisible) {
        InvalidateCursor();
    }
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
}
