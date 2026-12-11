/*
 * AboutThisMac.c - System 7-style "About This Macintosh" Window
 *
 * Implements a faithful modeless About window with memory statistics
 * and bar graph, matching classic Mac OS System 7.1 behavior.
 */

#include "Appearance/Appearance.h"
#include "Finder/AboutThisMac.h"
#include "Finder/Icon/icon_types.h"
#include "Finder/Icon/icon_system.h"
#include "ControlManager/ControlManager.h"
#include "Finder/Icon/icon_port.h"
#include "Finder/app_list.h"
#include "SystemTypes.h"
#include <string.h>
#include "System71StdLib.h"
#include "Finder/FinderLogging.h"
#include "Finder/finder.h"
#include "QuickDraw/QuickDraw.h"
#include "Platform/platform_info.h"
#include "Gestalt/Gestalt.h"
#include "Platform/include/boot.h"
#include "LocaleManager/LocaleManager.h"
#include "LocaleManager/StringIDs.h"

/* For debug logging */
extern void serial_printf(const char* fmt, ...);

extern void DisposeGWorld(GWorldPtr offscreenGWorld);
extern void* framebuffer;
extern uint32_t fb_pitch;
extern uint32_t fb_width;
extern uint32_t fb_height;

/* External QuickDraw & Window Manager APIs */
extern void GetPort(GrafPtr* port);
extern void SetPort(GrafPtr port);
extern void BeginUpdate(WindowPtr window);
extern void EndUpdate(WindowPtr window);
extern void EraseRect(const Rect* r);
extern void FrameRect(const Rect* r);
extern void PaintRect(const Rect* r);
extern void InsetRect(Rect* r, short dh, short dv);
extern void MoveTo(short h, short v);
extern void LineTo(short h, short v);
extern void TextFont(short font);
extern void TextSize(short size);
extern void TextFace(short face);
extern void PenPat(const Pattern* pat);
extern void FillRect(const Rect* r, const Pattern* pat);
extern short StringWidth(ConstStr255Param s);

extern WindowPtr NewWindow(void* wStorage, const Rect* boundsRect,
                          const unsigned char* title, Boolean visible,
                          short procID, WindowPtr behind, Boolean goAwayFlag,
                          long refCon);
extern void ShowWindow(WindowPtr window);
extern void SelectWindow(WindowPtr window);
extern void BringToFront(WindowPtr window);
extern void DisposeWindow(WindowPtr window);
extern WindowPtr FrontWindow(void);
extern void DragWindow(WindowPtr window, Point startPt, const Rect* boundsRect);
extern Boolean TrackGoAway(WindowPtr window, Point pt);

/* External Event Manager */
#include "EventManager/EventManager.h"

/* External memory introspection - try to use real APIs if available */
extern Size FreeMem(void);
extern Size MaxMem(void);      /* the real one takes no argument */
extern Size HeapUsed(void);
extern UInt32 TotalRam(void);  /* Platform may provide this */
extern uint32_t g_total_memory_kb;  /* Actual detected RAM from multiboot2 */

/* Serial logging */
/* QuickDraw globals access */
extern QDGlobals qd;

/* Window definition constants */
#define documentProc 0
#define dBoxProc 1
#define plainDBox 2
#define altDBoxProc 3
#define noGrowDocProc 4
#define movableDBoxProc 5

/* Window part codes */
#define inDesk 0
#define inMenuBar 1
#define inSysWindow 2
#define inContent 3
#define inDrag 4
#define inGrow 5
#define inGoAway 6
#define inZoomIn 7
#define inZoomOut 8

/* Event types */
#define updateEvt 6

/* About window identification */
#define kAboutRefCon 0x41424F55L  /* 'ABOU' */

/* Static state - single instance only */
static Boolean About_StdState(WindowPtr w, const Rect* work, Rect* wanted) {   /* zoom grows the window taller, never wider */
    (void)w; wanted->bottom = work->bottom; return true;
}
static WindowPtr sAboutWin = NULL;
static UInt32 sLastUpdateTicks = 0;
static Boolean sPendingShowOrToggle = 0;  /* Deferred window creation to avoid event re-entry deadlock */

/* Redraw throttle - only update stats every N ticks (avoid thrashing) */
#define kAboutUpdateThrottle 30  /* ~0.5 seconds at 60 ticks/sec */

/* Memory statistics snapshot */
typedef struct {
    UInt32 totalRAM;
    UInt32 systemUsed;
    UInt32 appUsed;
    UInt32 diskCache;
    UInt32 largestFree;
    UInt32 unused;
} MemSnapshot;

/* --- String helpers (use QuickDraw widths, not char counts) --- */
static void RightAlignPStringAt(const Str255 s, short rightEdge, short baseline) {
    short w = StringWidth((ConstStr255Param)s);
    MoveTo(rightEdge - w, baseline);
    DrawString((ConstStr255Param)s);
}

/* Safe maker of P-strings from C strings */
static void ToPStr(const char* c, Str255 dst) {
    size_t n = 0;
    while (c[n] && n < 255) n++;
    dst[0] = (unsigned char)n;
    for (size_t i = 0; i < n; i++) {
        dst[1 + i] = (unsigned char)c[i];
    }
}

/*
 * Clean KB formatter (no stdio, no junk).
 *
 * Groups digits in threes, for any magnitude. The previous version handled
 * exactly one comma - it split into thousands and a remainder and emitted the
 * thousands part with at most three digits - so anything past 999,999K wrapped:
 * on a 1 GB machine 1,048,063K printed as "048,063K", dropping the leading
 * "1,". A UInt32 of bytes reaches 4,194,303K, so two groups are always needed.
 */
static void FormatKB_PStr(UInt32 bytes, Str255 outP) {
    UInt32 kb = bytes >> 10;
    char digits[12];
    char tmp[20];
    int nd = 0;
    int n = 0;

    if (kb == 0) {
        digits[nd++] = '0';
    } else {
        while (kb > 0 && nd < (int)sizeof(digits)) {
            digits[nd++] = (char)('0' + (kb % 10));
            kb /= 10;
        }
    }

    /* Most significant first, comma after every third digit from the right */
    for (int i = nd - 1; i >= 0; i--) {
        tmp[n++] = digits[i];
        if (i > 0 && (i % 3) == 0) {
            tmp[n++] = ',';
        }
    }
    tmp[n++] = 'K';

    outP[0] = (unsigned char)n;
    for (int i = 0; i < n; i++) {
        outP[1 + i] = (unsigned char)tmp[i];
    }
}

/* Forward declarations */
static void AboutWindow_CreateIfNeeded(void);
static void GetMemorySnapshot(MemSnapshot* m);

/*
 * GetMemorySnapshot - Gather memory statistics
 *
 * Wired to real Memory Manager statistics when available.
 * Falls back to best-effort introspection if Memory Manager APIs unavailable.
 */
static void GetMemorySnapshot(MemSnapshot* m)
{
    UInt32 freeBytes = 0;
    (void)freeBytes;  /* Reserved for future use */
    UInt32 totalBytes = 0;

    if (!m) return;

    memset(m, 0, sizeof(MemSnapshot));

    /* Get total RAM from multiboot2 detection (g_total_memory_kb is in KB) */
    totalBytes = (UInt32)g_total_memory_kb * 1024;  /* Convert KB to bytes */
    if (totalBytes == 0) {
        totalBytes = 0x01000000;  /* Fallback: 16 MB if detection failed */
    }

    /*
     * Report the heap's figures for the heap, and physical RAM for physical
     * RAM. These used to be mixed: largestFree came from MaxMem, which is the
     * biggest free block in the Memory Manager's zone, and the code then did
     * "physical RAM minus that" and called the remainder Applications. The two
     * are not measurements of the same thing, so the answer was nonsense - a
     * gigabyte machine reported 942,717K in use by applications while the
     * largest free block was 539K.
     */
    m->totalRAM = totalBytes;

    freeBytes = (UInt32)FreeMem();
    m->largestFree = (UInt32)MaxMem();
    m->appUsed = (UInt32)HeapUsed();

    /*
     * The System line is what the machine holds outside the application heap:
     * the kernel, its drivers and the framebuffer. Nothing accounts for those
     * individually yet, so it is whatever physical RAM is not the heap.
     */
    {
        UInt32 heapTotal = m->appUsed + freeBytes;
        m->systemUsed = (totalBytes > heapTotal) ? (totalBytes - heapTotal) : 0;
    }

    /* Disk cache - wired to actual cache manager when implemented */
    /* For now, cache is included in application memory */
    m->diskCache = 0;

    /* Compute unused (remaining free memory) */
    if (m->systemUsed + m->appUsed + m->diskCache < m->totalRAM) {
        m->unused = m->totalRAM - m->systemUsed - m->appUsed - m->diskCache;
    } else {
        m->unused = 0;
    }

    FINDER_LOG_DEBUG("AboutThisMac: Memory snapshot - Total:%u System:%u App:%u Cache:%u Free:%u Unused:%u\n",
                     (unsigned int)m->totalRAM,
                     (unsigned int)m->systemUsed,
                     (unsigned int)m->appUsed,
                     (unsigned int)m->diskCache,
                     (unsigned int)m->largestFree,
                     (unsigned int)m->unused);
}

/*
 * DrawLabeledValue - Draw "Label: XXX,XXXK" line
 *
 * Calculates colon position for proper alignment and separation of
 * label and value. Label width determines where colon is drawn.
 */

/*
 * AboutWindow_CreateIfNeeded - Create About window if not already open
 */
static void AboutWindow_CreateIfNeeded(void)
{
    Rect bounds;
    unsigned char title[32];

    serial_puts("[ABOUT] CreateIfNeeded: ENTRY\n");

    if (sAboutWin) {
        serial_puts("[ABOUT] CreateIfNeeded: Window already exists, returning\n");
        FINDER_LOG_DEBUG("AboutThisMac: Window already exists at 0x%08x\n", (unsigned int)P2UL(sAboutWin));
        return;
    }

    /* Position window centered-ish on screen (classic About box position) */
    bounds.top = 70;
    bounds.left = 80;
    bounds.bottom = bounds.top + 353;  /* banner, version block, application list */
    bounds.right = bounds.left + 512;   /* wide enough for the 460-px banner inside its image well */

    /* Create window with movable dialog box proc, close box enabled */
    GetLocalizedString(title, kSTRListFinderAbout, kStrAboutTitle);

    serial_puts("[ABOUT] CreateIfNeeded: About to call NewWindow\n");

    sAboutWin = NewWindow(NULL, &bounds, title,
                         1,  /* visible */
                         documentProc,     /* a document window: shade, zoom and resize boxes, as in the zinc art */
                         (WindowPtr)-1,  /* Behind all windows initially */
                         1,  /* Has close box */
                         kAboutRefCon);

    serial_puts("[ABOUT] CreateIfNeeded: NewWindow returned\n");

    if (sAboutWin) {
        extern void WM_SetWindowStdStateProc(WindowPtr, Boolean (*)(WindowPtr, const Rect*, Rect*));
        WM_SetWindowStdStateProc(sAboutWin, About_StdState);
    }

    if (!sAboutWin) {
        serial_puts("[ABOUT] CreateIfNeeded: FAILED - window is NULL\n");
        FINDER_LOG_DEBUG("AboutThisMac: FAILED to create window!\n");
        return;
    }

    /* A normal window port: the Window Manager keeps its bounds, clip and visible regions consistent.
     * (The old direct-framebuffer arrangement left the visible region in global coordinates while
     * the port's bounds were local, so drawing was clipped to a shifted rectangle.) */
    if (sAboutWin->offscreenGWorld) {
        DisposeGWorld((GWorldPtr)sAboutWin->offscreenGWorld);
        sAboutWin->offscreenGWorld = NULL;
    }

    serial_puts("[ABOUT] CreateIfNeeded COMPLETE\n");
    FINDER_LOG_DEBUG("AboutThisMac: Created window at 0x%08x, refCon=0x%08X\n",
                     (unsigned int)P2UL(sAboutWin), (unsigned int)kAboutRefCon);
}

/*
 * AboutWindow_ProcessPendingCreation - Actually create the About window
 *
 * Called from main event loop after event dispatch is complete.
 * This deferred approach prevents event re-entry deadlock.
 */
void AboutWindow_ProcessPendingCreation(void)
{
    if (!sPendingShowOrToggle) {
        return;  /* Nothing to do */
    }

    serial_puts("[ABOUT] ProcessPending: Creating deferred window\n");
    sPendingShowOrToggle = 0;

    if (!sAboutWin) {
        serial_puts("[ABOUT] ProcessPending: Calling AboutWindow_CreateIfNeeded\n");
        AboutWindow_CreateIfNeeded();
    }

    if (!sAboutWin) {
        serial_puts("[ABOUT] ProcessPending: FAILED - window is NULL\n");
        return;
    }

    serial_puts("[ABOUT] ProcessPending: Bringing window to front\n");
    /* Bring to front and select */
    BringToFront(sAboutWin);
    SelectWindow(sAboutWin);

    /* Request update */
    PostEvent(updateEvt, (unsigned long)(uintptr_t)sAboutWin);

    serial_puts("[ABOUT] ProcessPending: Window shown successfully\n");
}

/*
 * AboutWindow_ShowOrToggle - Request About window to be shown
 *
 * Public API called from Apple menu handler.
 * DEFERRED: Just sets a flag; actual window creation happens in main loop.
 * This prevents event re-entry deadlock from NewWindow posting events.
 */
void AboutWindow_ShowOrToggle(void)
{
    serial_puts("[ABOUT] ShowOrToggle: CALLED (deferred)\n");
    FINDER_LOG_DEBUG("AboutThisMac: ShowOrToggle called\n");

    if (sAboutWin) {
        /* Window already exists - bring to front immediately */
        serial_puts("[ABOUT] ShowOrToggle: Window exists, bringing to front\n");
        BringToFront(sAboutWin);
        SelectWindow(sAboutWin);
        PostEvent(updateEvt, (unsigned long)(uintptr_t)sAboutWin);
        FINDER_LOG_DEBUG("AboutThisMac: Window already shown\n");
        return;
    }

    /* Request deferred creation (avoids event re-entry) */
    serial_puts("[ABOUT] ShowOrToggle: Requesting deferred window creation\n");
    sPendingShowOrToggle = 1;
    FINDER_LOG_DEBUG("AboutThisMac: Deferred window creation requested\n");
}

/*
 * AboutWindow_CloseIf - Close About window if it matches
 */
Boolean AboutWindow_CloseIf(WindowPtr w)
{
    if (!w || w != sAboutWin) {
        return false;
    }

    FINDER_LOG_DEBUG("AboutThisMac: Closing window\n");
    DisposeWindow(sAboutWin);
    sAboutWin = NULL;
    return true;
}

/* The banner: PICT 128 from the System file, decoded once into 0xAARRGGBB. */
#include "PictLite.h"
extern Handle GetResource(ResType theType, short theID);
extern Size GetHandleSize(Handle h);
static uint32_t gLogo[460 * 100];
static uint8_t  gLogoIdx[460 * 100];
static int      gLogoW, gLogoH, gLogoState;   /* 0 not tried, 1 ready, -1 missing */

static void About_DrawLogo(short cx, short cy) {
    if (gLogoState == 0) {
        gLogoState = -1;
        Handle h = GetResource(0x50494354 /* 'PICT' */, 128);
        if (h) {
            static PictLiteImage img;
            img.idx = gLogoIdx;
            if (PictLite_Decode((const uint8_t*)*h, (uint32_t)GetHandleSize(h), &img, sizeof gLogoIdx)) {
                gLogoW = img.w; gLogoH = img.h;
                for (int i = 0; i < gLogoW * gLogoH; i++) {
                    const uint8_t* c = img.pal[gLogoIdx[i]];
                    gLogo[i] = 0xFF000000u | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
                }
                gLogoState = 1;
            }
        }
    }
    if (gLogoState != 1) {   /* no PICT: the name in text */
        Str255 t; ToPStr("LazarusOS", t);
        TextFont(0); TextSize(12); TextFace(1);
        MoveTo((short)(cx - StringWidth(t) / 2), cy + 4); DrawString(t);
        TextFace(0);
        return;
    }
    short x0 = (short)(cx - gLogoW / 2), y0 = (short)(cy - gLogoH / 2);
    for (int y = 0; y < gLogoH; y++)
        for (int x = 0; x < gLogoW; x++)
            IconPort_WritePixel(x0 + x, y0 + y, gLogo[y * gLogoW + x]);
}

/*
 * AboutWindow_HandleUpdate - Redraw About window contents
 *
 * Called from event dispatcher on updateEvt.
 * Returns true if handled.
 */
Boolean AboutWindow_HandleUpdate(WindowPtr w)
{
    GrafPtr savedPort;
    MemSnapshot mem;
    UInt32 currentTicks;
    extern UInt32 TickCount(void);

    if (!w || w != sAboutWin) {
        return 0;  /* false */
    }

    FINDER_LOG_DEBUG("AboutThisMac: HandleUpdate called\n");

    /* Save current port and set to our window */
    GetPort(&savedPort);
    SetPort((GrafPtr)w);

    serial_puts("[ABOUT] UPDATE: Before BeginUpdate\n");


    BeginUpdate(w);

    serial_puts("[ABOUT] UPDATE: After BeginUpdate\n");

    /* Debug: log port configuration */
    extern void serial_printf(const char* fmt, ...);
    static int update_debug = 0;
    if (update_debug < 1) {
        serial_printf("[ABOUT-DEBUG] portRect=(%d,%d,%d,%d) portBits.bounds=(%d,%d,%d,%d)\n",
                     w->port.portRect.left, w->port.portRect.top,
                     w->port.portRect.right, w->port.portRect.bottom,
                     w->port.portBits.bounds.left, w->port.portBits.bounds.top,
                     w->port.portBits.bounds.right, w->port.portBits.bounds.bottom);
        update_debug++;
    }

    /* Optional throttle: only recompute stats every N ticks to reduce overhead */
    currentTicks = TickCount();
    if (currentTicks - sLastUpdateTicks < kAboutUpdateThrottle) {
        /* Still draw, but use cached stats - for now just note it */
        FINDER_LOG_DEBUG("AboutThisMac: Throttled update (delta=%u ticks)\n",
                         (unsigned int)(currentTicks - sLastUpdateTicks));
    }
    sLastUpdateTicks = currentTicks;

    /* Get window content rect - use local coordinates (0,0) origin
     * Use portRect which has the correct content dimensions */
    Rect contentRect;
    contentRect.top = 0;
    contentRect.left = 0;
    contentRect.right = w->port.portRect.right;
    contentRect.bottom = w->port.portRect.bottom;

    serial_puts("[ABOUT] Drawing content\n");

    /* The zinc face */
    Appearance_PaintRectRGB(&contentRect, 0xFFD9D9D9u);

    const char *model_string = platform_get_model_string();
    (void)model_string;
    GetMemorySnapshot(&mem);
    short W = contentRect.right;

    /* ---- the banner: the LazarusOS PICT (128 in the System file) in a sunken white frame ---- */
    {
        Rect fr; SetRect(&fr, 12, 12, W - 12, 12 + 114);
        DrawThemeGenericWell(&fr, kThemeStateActive, true);          /* the Appearance image well */
        About_DrawLogo((short)((fr.left + fr.right) / 2), (short)((fr.top + fr.bottom) / 2));
    }

    /* ---- the version block ---- */
    TextFont(3); TextSize(10); TextFace(0); ForeColor(33);
    {
        Str255 ps;
        const short lx = 14, vx = 150, rx = 290;
        short y = 145;
        const short dy = 15;
        TextFace(1);
        ToPStr("Version:", ps);            MoveTo(lx, y);           DrawString(ps);
        ToPStr("Built-in Memory:", ps);    MoveTo(lx, y + dy);      DrawString(ps);
        ToPStr("Virtual Memory:", ps);     MoveTo(lx, y + 2 * dy);  DrawString(ps);
        ToPStr("Largest Unused Block:", ps); MoveTo(lx, y + 3 * dy); DrawString(ps);
        TextFace(0);
        ToPStr("LazarusOS 0.1", ps);       MoveTo(vx, y);           DrawString(ps);
        ToPStr("LazarusOS ROM 1.0", ps);   MoveTo(rx, y);           DrawString(ps);
        FormatKB_PStr(mem.totalRAM, ps);   MoveTo(vx, y + dy);      DrawString(ps);
        ToPStr("Off", ps);                 MoveTo(vx, y + 2 * dy);  DrawString(ps);
        FormatKB_PStr(mem.largestFree, ps); MoveTo(vx, y + 3 * dy); DrawString(ps);
        ToPStr("(c) 2026 Mark Toman", ps);
        RightAlignPStringAt(ps, W - 14, y + 3 * dy);
    }

    /* ---- the application list: name, size, and a bar of its share of memory ---- */
    {
        enum { kListRing = 2 };
        /* the list stops short of the resize grip, and takes whatever height the window has */
        short nRows = (short)((contentRect.bottom - 12 - 211 - 2 * kListRing) / 22); if (nRows < 1) nRows = 1; if (nRows > 12) nRows = 12;
        Rect box; SetRect(&box, 12, 211, W - 12 - 16 - 16, 211 + nRows * 22 + 2 * kListRing);
        { extern void CTL_DrawListBox(const Rect*, short, short, const short[], short, short, long);
          CTL_DrawListBox(&box, 0, 0, NULL, -1, 22, 1); }           /* a headerless table: the frame and striped rows */

        /* a vertical scroll bar down the right of the list: the system's zinc scroll bar (the list fits, so it is disabled) */
        Rect sb; SetRect(&sb, box.right, box.top, box.right + 16, box.bottom);
        ZincScrollBar_Draw((GrafPtr)w, &sb, true, 0, 0, 1, 1, 0);

        const char* names[12];
        int n = AppList_Running(names, 12);
        UInt32 totalKB = mem.totalRAM >> 10; if (totalKB == 0) totalKB = 1;
        const short sizeRight = 190, barL = 200, barR = box.right - 8;
        short row = 0;
        for (int i = -1; i < n && row < nRows; i++, row++) {
            short top = (short)(box.top + kListRing + row * 22);
            UInt32 kb;
            Str255 nm;
            if (i < 0) { ToPStr("LazarusOS", nm); kb = mem.systemUsed >> 10; }
            else       { ToPStr(names[i], nm);    kb = (i == 0 ? (mem.appUsed >> 10) : 0); }
            /* the application's own small icon: the sun for the system, the Finder's monitor, else a generic application's */
            {
                IconHandle ih; memset(&ih, 0, sizeof ih);
                if (i < 0) ih.fam = IconSys_SystemFolder();
                else if (strcmp(names[i], "Finder") == 0) ih.fam = IconSys_Finder();
                else { FileKind fk; memset(&fk, 0, sizeof fk); fk.type = FOURCC('A','P','P','L'); IconHandle r; memset(&r, 0, sizeof r);
                       { short av; long af; unsigned long ac; extern Boolean AppList_AppFile(const char*, short*, long*, unsigned long*); if (AppList_AppFile(names[i], &av, &af, &ac)) { fk.vref = av; fk.fileID = (uint32_t)af; fk.creator = (uint32_t)ac; } }
                       if (Icon_ResolveForNode(&fk, &r) && r.fam) ih.fam = r.fam; }
                Icon_Draw16(&ih, 18, top + 3);
            }
            TextFont(3); TextSize(10); TextFace(0); ForeColor(33);
            MoveTo(40, top + 15); DrawString(nm);
            Str255 kp;
            FormatKB_PStr(kb << 10, kp);
            RightAlignPStringAt(kp, sizeRight + 40, top + 15);
            /* the bar: the Appearance progress bar, this application's share of memory */
            Rect tr; SetRect(&tr, barL + 40, top + 5, barR, top + 17);
            ThemeTrackDrawInfo ti; memset(&ti, 0, sizeof ti);
            ti.kind = kThemeProgressBarMedium; ti.bounds = tr; ti.min = 0; ti.max = (SInt32)totalKB; ti.value = (SInt32)kb;
            ti.attributes = kThemeTrackHorizontal; ti.enableState = kThemeTrackActive;
            DrawThemeTrack(&ti, NULL, NULL, 0);
        }
        ForeColor(33);
    }

    { extern void DrawGrowIcon(WindowPtr window); DrawGrowIcon(w); }    /* the face above covers the frame's resize box: draw it again */

    EndUpdate(w);

    /* Restore previous port */
    SetPort(savedPort);

    FINDER_LOG_DEBUG("AboutThisMac: Update complete\n");

    return 1;  /* true - handled */
}

/*
 * AboutWindow_HandleMouseDown - Handle mouse clicks in About window
 *
 * Called from event dispatcher on mouseDown in About window.
 * Returns true if handled.
 */
Boolean AboutWindow_HandleMouseDown(WindowPtr w, short part, Point localPt)
{
    Rect dragBounds;

    if (!w || w != sAboutWin) {
        return 0;  /* false */
    }

    FINDER_LOG_DEBUG("AboutThisMac: HandleMouseDown, part=%d\n", part);

    switch (part) {
        case inDrag:
            FINDER_LOG_DEBUG("AboutThisMac: In inDrag case\n");
            /* Select window before dragging (Mac OS standard behavior) */
            SelectWindow(w);
            /* Allow window to be dragged */
            dragBounds = qd.screenBits.bounds;

            /* Expand horizontal bounds so the window can slide partially off-screen */
            if (w->strucRgn && *w->strucRgn) {
                Rect frame = (*w->strucRgn)->rgnBBox;
                short windowWidth = frame.right - frame.left;
                short windowHeight = frame.bottom - frame.top;

                /* Allow roughly half the window to leave each edge */
                short horizontalSlack = windowWidth / 2;
                short verticalSlack = windowHeight / 2;

                dragBounds.left -= horizontalSlack;
                dragBounds.right += horizontalSlack;
                dragBounds.bottom += verticalSlack;
            }

            /* Never allow the title bar to cross the menu bar */
            if (dragBounds.top < 20) {
                dragBounds.top = 20;
            }

            DragWindow(w, localPt, &dragBounds);
            return 1;  /* true */

        case inGoAway:
            FINDER_LOG_DEBUG("AboutThisMac: In inGoAway case\n");
            /* Handle close box - TrackGoAway hangs, so just close directly */
            FINDER_LOG_DEBUG("AboutThisMac: Close box clicked, closing window\n");
            AboutWindow_CloseIf(w);
            FINDER_LOG_DEBUG("AboutThisMac: After AboutWindow_CloseIf\n");
            return 1;  /* true */

        case inContent:
            /* Just select window if not already front */
            if (FrontWindow() != w) {
                SelectWindow(w);
            }
            return 1;  /* true */

        default:
            break;
    }

    return 0;  /* false - not handled */
}

/*
 * AboutWindow_IsOurs - Check if window is the About window
 *
 * Utility for event dispatcher to identify About window.
 */
Boolean AboutWindow_IsOurs(WindowPtr w)
{
    return (w && w == sAboutWin && w->refCon == kAboutRefCon) ? 1 : 0;
}

/* The About window grows vertically only: its width is fixed by the banner. */
void AboutWindow_SizeLimits(Rect* r) {
    short w = sAboutWin ? (short)(sAboutWin->port.portRect.right - sAboutWin->port.portRect.left) : 512;
    r->left = r->right = w;
    r->top = 300; r->bottom = 2000;
}

void AboutWindow_Repaint(WindowPtr w) {
    extern void PaintOne(WindowPtr, RgnHandle);
    PaintOne(w, NULL);
    AboutWindow_HandleUpdate(w);
}
