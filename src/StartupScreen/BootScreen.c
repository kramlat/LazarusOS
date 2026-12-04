/*
 * BootScreen.c - the "Welcome to Macintosh." screen
 *
 * Drawn entirely through the Toolbox, not by writing pixels: QuickDraw for the
 * patterns, frames, lines and the Font Manager's Chicago for the text, CopyBits
 * to scale it, and the Memory Manager (which lives in the Toolbox ROM) for the
 * off-screen buffer. This is the first thing the system puts on screen through
 * the toolkit, and the point is to establish that path. Its look is expected to
 * change at later milestones, so it is kept in one place and as plain as it can
 * be.
 *
 * Layout follows the reference screenshot: a 50% grey field at full resolution,
 * and a white box with a double black frame holding the Macintosh-with-apple
 * icon and the greeting. The box is composed at classic Macintosh scale in an
 * off-screen bitmap and doubled onto the screen, which is what gives its text
 * and lines their weight.
 */
#include "SystemTypes.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "FontManager/FontTypes.h"
#include "MemoryMgr/MemoryManager.h"
#include <string.h>
#include "System71StdLib.h"
#include "StartupScreen/StartupScreen.h"

extern QDGlobals qd;
extern OSErr MicrosecondDelay(UInt32 microseconds);
extern void QDPlatform_FlushScreen(void);

#define kBootScreenHoldMicros 1500000   /* long enough to read; the desktop paints over it */

/* The box, at classic scale (it is shown at twice this size). */
#define kBoxW 450
#define kBoxH 127

/* The classic 50% grey: alternating pixels. */
static const Pattern kGreyField = {{0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55}};

/* The small Macintosh with an apple and its mouse, from QuickDraw primitives,
 * in a 36x34 cell whose top-left is (x, y). */
static void BootScreen_DrawMacIcon(short x, short y) {
    Rect r;
    PenNormal();

    /* The Mac: case, screen, floppy slot. */
    SetRect(&r, x + 15, y + 0, x + 29, y + 20);
    FrameRoundRect(&r, 4, 4);
    SetRect(&r, x + 17, y + 3, x + 27, y + 12);
    FrameRect(&r);
    MoveTo(x + 19, y + 16); LineTo(x + 25, y + 16);

    /* Keyboard: a slanted slab in front of it. */
    MoveTo(x + 18, y + 23); LineTo(x + 33, y + 23);
    LineTo(x + 35, y + 27); LineTo(x + 20, y + 27); LineTo(x + 18, y + 23);
    MoveTo(x + 17, y + 20); LineTo(x + 17, y + 23);
    MoveTo(x + 27, y + 20); LineTo(x + 27, y + 23);

    /* The apple. */
    SetRect(&r, x + 1, y + 8, x + 8, y + 15);
    FrameOval(&r);
    MoveTo(x + 4, y + 8); LineTo(x + 5, y + 5);
    SetRect(&r, x + 5, y + 3, x + 8, y + 5);
    FrameOval(&r);

    /* The cable from the apple, wandering down to the mouse. */
    MoveTo(x + 4, y + 15);
    LineTo(x + 8, y + 18); LineTo(x + 2, y + 21);
    LineTo(x + 8, y + 24); LineTo(x + 4, y + 27);
    LineTo(x + 7, y + 29);
    SetRect(&r, x + 6, y + 28, x + 12, y + 34);
    FrameRoundRect(&r, 2, 2);
}

/* Compose the box in an off-screen 32-bit bitmap. Returns the buffer (caller disposes). */
static Ptr BootScreen_ComposeBox(GrafPort* off) {
    const SInt32 rowBytes = kBoxW * 4;
    Ptr pixels = (Ptr)NewPtrClear((u32)(rowBytes * kBoxH));
    if (!pixels) return NULL;

    OpenPort(off);
    off->portBits.baseAddr = pixels;
    off->portBits.rowBytes = (SInt16)rowBytes;
    SetRect(&off->portBits.bounds, 0, 0, kBoxW, kBoxH);
    off->portRect = off->portBits.bounds;
    SetPort(off);
    ClipRect(&off->portRect);

    Rect box;
    SetRect(&box, 0, 0, kBoxW, kBoxH);
    PenNormal();
    FillRect(&box, &qd.white);

    /* Double frame: a heavy outer line, a white gap, a lighter inner line. */
    PenSize(2, 2);
    FrameRect(&box);
    Rect inner = box;
    InsetRect(&inner, 3, 3);
    PenSize(1, 1);
    FrameRect(&inner);
    PenNormal();

    BootScreen_DrawMacIcon(46, 24);

    TextFont(chicagoFont);
    TextSize(12);
    TextFace(normal);
    static Str255 greeting;
    c2pstrcpy(greeting, "Welcome to Macintosh.");
    MoveTo(164, 49);
    DrawString(greeting);

    return pixels;
}

void BootScreen_Show(void) {
    GrafPtr savePort;
    GetPort(&savePort);

    /* The box first, off screen... */
    GrafPort offPort;
    Ptr boxPixels = BootScreen_ComposeBox(&offPort);

    /* ...then the screen: grey field at full resolution, box doubled on top. */
    GrafPort screenPort;
    OpenPort(&screenPort);
    screenPort.portBits = qd.screenBits;
    screenPort.portRect = qd.screenBits.bounds;
    SetPort(&screenPort);
    ClipRect(&qd.screenBits.bounds);

    PenNormal();
    FillRect(&qd.screenBits.bounds, &kGreyField);

    if (boxPixels) {
        /* CopyBits only knows a bitmap is more than 1-bit if it is a PixMap, so
         * describe both ends as 32-bit PixMaps. */
        extern void* framebuffer;
        extern uint32_t fb_pitch;
        PixMap srcPM, dstPM;
        memset(&srcPM, 0, sizeof srcPM);
        srcPM.baseAddr = boxPixels;
        srcPM.rowBytes = (SInt16)(kBoxW * 4) | (SInt16)0x8000;
        SetRect(&srcPM.bounds, 0, 0, kBoxW, kBoxH);
        srcPM.pixelType = 16; srcPM.pixelSize = 32; srcPM.cmpCount = 3; srcPM.cmpSize = 8;
        dstPM = srcPM;
        dstPM.baseAddr = (Ptr)framebuffer;
        dstPM.rowBytes = (SInt16)fb_pitch | (SInt16)0x8000;
        dstPM.bounds = qd.screenBits.bounds;

        const short W = qd.screenBits.bounds.right - qd.screenBits.bounds.left;
        Rect src, dst;
        SetRect(&src, 0, 0, kBoxW, kBoxH);
        short left = (short)((W - kBoxW * 2) / 2);
        SetRect(&dst, left, 130, left + kBoxW * 2, 130 + kBoxH * 2);
        CopyBits((const BitMap*)&srcPM, (const BitMap*)&dstPM, &src, &dst, srcCopy, NULL);
        ClosePort(&offPort);
        DisposePtr(boxPixels);
    }

    QDPlatform_FlushScreen();
    ClosePort(&screenPort);
    SetPort(savePort);

    MicrosecondDelay(kBootScreenHoldMicros);
}
