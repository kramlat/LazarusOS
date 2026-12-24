/*
 * WindowManagerInternal.h - Internal Window Manager Definitions
 *
 * This header contains internal definitions, structures, and function
 * declarations used by the Window Manager implementation. These are
 * not part of the public API but are shared between Window Manager
 * source files.
 *
 * Copyright (c) 2025 - System 7.1 Portable Project
 */

#ifndef __WINDOW_MANAGER_INTERNAL_H__
#define __WINDOW_MANAGER_INTERNAL_H__

#include "SystemTypes.h"
#include "StartupScreen/BootKeys.h"

#include "../../include/WindowManager/WindowManager.h"
#include "WindowManager/WMLogging.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Debug Configuration
 * ============================================================================ */

/* Uncomment to enable debug output */
/* #define DEBUG_WINDOW_MANAGER */

/* ============================================================================
 * Internal Constants
 * ============================================================================ */

/* Standard window frame dimensions */
#define WINDOW_TITLE_BAR_HEIGHT    20

#include "SystemTypes.h"
#define WINDOW_FRAME_WIDTH         1
#define WINDOW_CLOSE_BOX_SIZE      12
#define WINDOW_ZOOM_BOX_SIZE       12
#define WINDOW_GROW_BOX_SIZE       15

/* Window drag constraints */
#define MIN_WINDOW_WIDTH           80
#define MIN_WINDOW_HEIGHT          60

#include "SystemTypes.h"
#define MAX_WINDOW_WIDTH           2048
#define MAX_WINDOW_HEIGHT          2048

#include "SystemTypes.h"

/* Update timing */
#define UPDATE_THROTTLE_MS         16  /* ~60 FPS */

/* ============================================================================
 * Internal Enumerations
 * ============================================================================ */

/* Window part visual states (used by WindowParts.c) */
typedef enum {
    kPartStateNormal = 0,
    kPartStatePressed = 1,
    kPartStateHighlighted = 2,
    kPartStateDisabled = 3
} WindowPartState;

/* Window state flags for internal tracking */

/* Window update flags */

/* ============================================================================
 * Platform Abstraction Functions
 * ============================================================================ */

/*
 * Platform initialization and cleanup
 */
void Platform_InitWindowing(void);
void Platform_ShutdownWindowing(void);
Boolean Platform_HasColorQuickDraw(void);

/*
 * Mouse and input
 */
Boolean Platform_IsMouseDown(void);
void Platform_GetMousePosition(Point* pt);
void Platform_WaitTicks(short ticks);
Point Platform_LocalToGlobalPoint(WindowPtr window, Point localPt);
Point Platform_GlobalToLocalPoint(WindowPtr window, Point globalPt);

/*
 * Port and region management
 */
Boolean Platform_InitializePort(GrafPtr port);
Boolean Platform_InitializeColorPort(CGrafPtr port);
Boolean Platform_InitializeWindowPort(WindowPtr window);
Boolean Platform_InitializeColorWindowPort(WindowPtr window);
void Platform_CleanupWindowPort(WindowPtr window);
GrafPtr Platform_GetCurrentPort(void);
void Platform_SetCurrentPort(GrafPtr port);
GrafPtr Platform_GetUpdatePort(WindowPtr window);
void Platform_SetUpdatePort(GrafPtr port);

RgnHandle Platform_NewRgn(void);
void Platform_DisposeRgn(RgnHandle rgn);
void Platform_SetRectRgn(RgnHandle rgn, const Rect* rect);
void Platform_UnionRgn(RgnHandle srcA, RgnHandle srcB, RgnHandle dst);
void Platform_IntersectRgn(RgnHandle srcA, RgnHandle srcB, RgnHandle dst);
void Platform_DiffRgn(RgnHandle srcA, RgnHandle srcB, RgnHandle dst);
Boolean Platform_PtInRgn(Point pt, RgnHandle rgn);
void Platform_GetRegionBounds(RgnHandle rgn, Rect* bounds);
Boolean Platform_EmptyRgn(RgnHandle rgn);
void Platform_CopyRgn(RgnHandle src, RgnHandle dst);
void Platform_SetEmptyRgn(RgnHandle rgn);
void Platform_OffsetRgn(RgnHandle rgn, short dh, short dv);
void Platform_SetClipRgn(GrafPtr port, RgnHandle rgn);

/*
 * Native window management
 */
void Platform_CreateNativeWindow(WindowPtr window);
void Platform_DestroyNativeWindow(WindowPtr window);
void Platform_ShowNativeWindow(WindowPtr window, Boolean show);
void Platform_MoveNativeWindow(WindowPtr window, short h, short v);
void Platform_SizeNativeWindow(WindowPtr window, short w, short h);
void Platform_SetNativeWindowTitle(WindowPtr window, ConstStr255Param title);
void Platform_BringNativeWindowToFront(WindowPtr window);
void Platform_SendNativeWindowBehind(WindowPtr window, WindowPtr behind);
void Platform_UpdateNativeWindowOrder(void);
void Platform_DisableWindow(WindowPtr window);

/*
 * Window drawing and updating
 */
void Platform_InvalidateWindowContent(WindowPtr window);
void Platform_InvalidateWindowFrame(WindowPtr window);
void Platform_InvalidateWindowRect(WindowPtr window, const Rect* rect);
void Platform_BeginWindowDraw(WindowPtr window);
void Platform_EndWindowDraw(WindowPtr window);
void Platform_UpdateWindowColors(WindowPtr window);

/*
 * Window region calculation
 */
void Platform_CalculateWindowRegions(WindowPtr window);
void Platform_GetWindowFrameRect(WindowPtr window, Rect* frameRect);
void Platform_GetWindowContentRect(WindowPtr window, Rect* contentRect);
void Platform_GetWindowTitleBarRect(WindowPtr window, Rect* titleRect);
void Platform_GetWindowCloseBoxRect(WindowPtr window, Rect* closeRect);
void Platform_GetWindowZoomBoxRect(WindowPtr window, Rect* zoomRect);
#include "WindowManager/zinc_frame.h"
/* With the Appearance Manager loaded (not under Extensions Off) a modal dialog box gets a blank title bar: no title,
 * no widgets, the Zinc accent colour (purple) where Platinum's is red. */

static inline int WM_DialogHasTitleBar(short procID) {
    return (procID == dBoxProc || procID == plainDBox || procID == altDBoxProc) && !BootKeys_ExtensionsOff();
}
/* A window's frame insets: the zinc frame's, from the art, for windows with a title bar; a modal dialog box is a plain
 * box (1 px outline, a 2 px shadow right and bottom), plus the blank title bar when Appearance is on. */
static inline void WM_FrameInsets(short procID, short* l, short* t, short* r, short* b) {
    if (procID == dBoxProc || procID == plainDBox || procID == altDBoxProc) { *l = 1; *t = WM_DialogHasTitleBar(procID) ? ZF_TOP : 1; *r = 2; *b = 1; }
    else { *l = ZF_LEFT; *t = ZF_TOP; *r = ZF_RIGHT; *b = ZF_BOTTOM; }
}
void Platform_GetWindowShadeBoxRect(WindowPtr window, Rect* shadeRect);   /* 12x12, 4 px left of the zoom box */
void WM_XorOutline(const Rect* global);
/* Live drag (LiveDrag.c): the window follows the mouse, drawn from an off-screen image over an off-screen backdrop. */
Boolean LiveDrag_Begin(WindowPtr w);
void LiveDrag_Move(short left, short top);
void LiveDrag_End(WindowPtr w, short left, short top);
void LiveDrag_Resize(short newFrameW, short newFrameH);     /* a resize step: the window composed at the new size */
void LiveDrag_EndResize(WindowPtr w);                                      /* the grey XOR outline drawn while a window is dragged or resized */
void WindowShade_Toggle(WindowPtr window);                                  /* collapse to the title bar / restore */
Boolean WindowShade_IsShaded(WindowPtr window);
/* One pixel of window chrome (WindowDisplay.c): to the screen, clipped to what the window owns, or to an off-screen image. */
void WM_ChromePixel(int x, int y, uint32_t colour);
void Platform_GetWindowGrowBoxRect(WindowPtr window, Rect* growRect);

/*
 * Hit testing
 */
short Platform_WindowHitTest(WindowPtr window, Point pt);
Boolean Platform_PointInWindowPart(WindowPtr window, Point pt, short part);
void Platform_HighlightWindowPart(WindowPtr window, short partCode, Boolean highlight);

/*
 * Window definition procedures
 */
Handle Platform_GetWindowDefProc(short procID);

/*
 * Screen and desktop management
 */
void Platform_GetScreenBounds(Rect* bounds);
void Platform_SetDesktopPattern(const Pattern* pattern);
PixPatHandle Platform_CreateStandardGrayPixPat(void);

/*
 * Color management
 */
void Platform_DisposeCTable(CTabHandle ctab);

/*
 * Event handling
 */
void Platform_PostWindowEvent(WindowPtr window, short eventType, long eventData);
Boolean Platform_ProcessPendingEvents(void);

/*
 * Window feedback and visual effects
 */
void Platform_ShowDragOutline(const Rect* rect);
void Platform_HideDragOutline(const Rect* rect);
void Platform_UpdateDragOutline(const Rect* oldRect, const Rect* newRect);
void Platform_ShowDragRect(const Rect* rect);
void Platform_HideDragRect(const Rect* rect);
void Platform_UpdateDragRect(const Rect* oldRect, const Rect* newRect);
void Platform_ShowSizeFeedback(const Rect* rect);
void Platform_HideSizeFeedback(const Rect* rect);
void Platform_UpdateSizeFeedback(const Rect* oldRect, const Rect* newRect);
void Platform_ShowZoomFrame(const Rect* rect);
void Platform_HideZoomFrame(const Rect* rect);
void Platform_EnableWindow(WindowPtr window);
Boolean Platform_GetPreferredDragFeedback(void);
Boolean Platform_IsResizeFeedbackEnabled(void);
Boolean Platform_IsSnapToEdgesEnabled(void);
Boolean Platform_IsSnapToSizeEnabled(void);
Boolean Platform_IsZoomAnimationEnabled(void);

/* ============================================================================
 * Internal Window Manager Functions
 * ============================================================================ */

/*
 * Window list management (WindowLayering.c)
 */
void WM_RecalculateWindowOrder(void);
void WM_RecalculateAllVisibility(void);
void WM_UpdateWindowVisibility(WindowPtr window);
WindowPtr WM_FindWindowAt(Point pt);
WindowPtr WM_GetNextVisibleWindow(WindowPtr window);
WindowPtr WM_GetPreviousWindow(WindowPtr window);
short WM_GetWindowLayer(WindowPtr window);
void WM_SetWindowLayer(WindowPtr window, short layer);
Boolean WM_IsFloatingWindow(WindowPtr window);
Boolean WM_IsAlertDialog(WindowPtr window);
Boolean WM_WindowsOverlap(WindowPtr window1, WindowPtr window2);

/*
 * Modal window management (WindowLayering.c)
 */
void WM_SetModalWindow(WindowPtr window);
void WM_ClearModalWindow(void);
WindowPtr WM_GetModalWindow(void);
void WM_EnableAllWindows(void);

/*
 * Floating window management (WindowLayering.c)
 */
void WM_AddFloatingWindow(WindowPtr window);
void WM_RemoveFloatingWindow(WindowPtr window);

/*
 * Window intersection and overlap detection (WindowLayering.c)
 */
Boolean WM_WindowIntersectsRect(WindowPtr window, const Rect* rect);
void WM_GetWindowsInRect(const Rect* rect, WindowPtr* windows, short maxWindows, short* numWindows);
WindowPtr WM_GetTopmostWindowInRect(const Rect* rect);

/*
 * Layer update and maintenance (WindowLayering.c)
 */
void WM_InvalidateLayerOrder(void);
Boolean WM_LayersNeedUpdate(void);
void WM_UpdateWindowLayers(void);

/*
 * Window state management
 */
void WM_SaveWindowState(WindowPtr window);
void WM_RestoreWindowState(WindowPtr window);
UInt32 WM_CalculateStateChecksum(WindowPtr window);
void WM_UpdateStateChecksum(WindowPtr window);
Boolean WM_ValidateStateChecksum(WindowPtr window);

/*
 * Window drawing coordination
 */
void WM_InvalidateWindowsBelow(WindowPtr topWindow, const Rect* rect);
void WM_UpdateWindowRegions(WindowPtr window);
void WM_DrawWindowFrame(WindowPtr window);
void WM_DrawAllWindows(void);
void WM_InvalidateScreenRegion(RgnHandle rgn);
void WM_CalculateWindowVisibility(WindowPtr window);
void WM_UpdateWindowVisibilityStats(WindowPtr window);

/*
 * Window tracking and interaction
 */
void WM_StartWindowDrag(WindowPtr window, Point startPt);
void WM_StartWindowResize(WindowPtr window, Point startPt);
Boolean WM_TrackWindowPart(WindowPtr window, Point startPt, short part);
void WM_StartDragFeedback(WindowPtr window, Point startPt);
void WM_UpdateDragFeedback(Point currentPt);
void WM_EndDragFeedback(void);
void WM_InitializeDragState(WindowPtr window, Point startPt);
void WM_CleanupDragState(void);
void WM_StartResizeFeedback(WindowPtr window, Point startPt);
void WM_UpdateResizeFeedback(Point currentPt);
void WM_EndResizeFeedback(void);
void WM_InitializeResizeState(WindowPtr window, Point startPt);
void WM_CleanupResizeState(void);
void WM_AnimateZoom(WindowPtr window, const Rect* fromRect, const Rect* toRect);
void WM_GenerateResizeUpdateEvents(WindowPtr window, const Rect* oldBounds, const Rect* newBounds);
void WM_DisableWindowsBehindModal(WindowPtr modalWindow);
void WM_UpdatePlatformWindowOrder(void);

/*
 * Update management
 */
void WM_AddToUpdateRegion(WindowPtr window, RgnHandle updateRgn);
void WM_ProcessWindowUpdates(void);
void WM_ScheduleWindowUpdate(WindowPtr window, WindowUpdateFlags flags);

/*
 * Window metrics and layout
 */
void WM_CalculateWindowMetrics(WindowPtr window, short procID);
void WM_AdjustWindowBounds(Rect* bounds, short procID);
Boolean WM_ValidateWindowBounds(const Rect* bounds);
Boolean WM_ValidateWindow(WindowPtr window);
Boolean WM_ValidateRect(const Rect* rect);
void WM_InitializeSnapSizes(void);
void WM_AddSnapSize(short width, short height);
void WM_ApplySnapToSize(Rect* rect);
void WM_ApplySnapToEdges(Rect* rect);
Rect WM_CalculateNewSize(WindowPtr window, Point currentPt, const Rect* limits);
Point WM_CalculateConstrainedWindowPosition(WindowPtr window, Point proposedPos);
Point WM_CalculateFinalWindowPosition(WindowPtr window, Point startPt, Point currentPt);
long WM_CalculateRegionArea(RgnHandle rgn);

/*
 * Window parts and capabilities (WindowParts.c)
 */
Boolean WM_WindowHasGrowBox(WindowPtr window);
Boolean WM_WindowHasZoomBox(WindowPtr window);
Boolean WM_WindowHasShadeBox(WindowPtr window);
Boolean WM_WindowIsZoomed(WindowPtr window);

/*
 * Window Definition Procedures (WDEF) (WindowParts.c)
 */
long WM_StandardWindowDefProc(short varCode, WindowPtr theWindow, short message, long param);
long WM_DialogWindowDefProc(short varCode, WindowPtr theWindow, short message, long param);

/*
 * Window frame drawing (WindowParts.c)
 */
void WM_DrawStandardWindowFrame(WindowPtr window, short varCode);
void WM_DrawDialogWindowFrame(WindowPtr window, short varCode);
void WM_DrawWindowBorder(WindowPtr window);
void WM_DrawDialogBorder(WindowPtr window);
void WM_DrawWindowTitleBar(WindowPtr window);
void WM_DrawWindowTitle(WindowPtr window, const Rect* titleRect);
void WM_DrawWindowCloseBox(WindowPtr window, WindowPartState state);
void WM_DrawWindowZoomBox(WindowPtr window, WindowPartState state);
void WM_DrawGrowIcon(WindowPtr window);
void WM_DrawGrowImage(WindowPtr window);

/*
 * Window region calculation (WindowParts.c)
 */
void WM_CalculateStandardWindowRegions(WindowPtr window, short varCode);
void WM_CalculateDialogWindowRegions(WindowPtr window, short varCode);

/*
 * Window parts initialization (WindowParts.c)
 */
void WM_InitializeWindowParts(WindowPtr window, short varCode);
void WM_InitializeDialogParts(WindowPtr window, short varCode);
void WM_CleanupWindowParts(WindowPtr window);

/*
 * Memory management helpers
 */
void* WM_AllocateMemory(size_t size);
void WM_FreeMemory(void* ptr);
Handle WM_AllocateHandle(size_t size);
void WM_DisposeHandle(Handle h);

/*
 * String utilities
 */
void WM_CopyPascalString(ConstStr255Param source, Str255 dest);
void WM_SetPascalString(Str255 dest, const char* source);
short WM_GetPascalStringLength(ConstStr255Param str);
Boolean WM_ComparePascalStrings(ConstStr255Param str1, ConstStr255Param str2);

/*
 * Geometry utilities
 */
void WM_SetRect(Rect* rect, short left, short top, short right, short bottom);
void WM_OffsetRect(Rect* rect, short dh, short dv);
void WM_InsetRect(Rect* rect, short dh, short dv);
void WM_UnionRect(const Rect* src1, const Rect* src2, Rect* dst);
void WM_IntersectRect(const Rect* src1, const Rect* src2, Rect* dst);
Boolean WM_EqualRect(const Rect* rect1, const Rect* rect2);
Boolean WM_EmptyRect(const Rect* rect);
Boolean WM_PtInRect(Point pt, const Rect* rect);
Boolean WM_RectsIntersect(const Rect* rect1, const Rect* rect2);
short WM_GetRectWidth(const Rect* rect);
short WM_GetRectHeight(const Rect* rect);
void WM_ConstrainToScreen(Rect* rect);
void WM_ConstrainToRect(Rect* rect, const Rect* bounds);
void WM_InterpolateRect(const Rect* from, const Rect* to, Rect* result, short fraction);

/*
 * Error handling and debugging
 */
void WM_Assert(Boolean condition, const char* message);

/* ============================================================================
 * Internal Data Structures
 * ============================================================================ */

/* Window Manager State - Full definition for internal use */
struct WindowManagerState {
    WMgrPort*       wMgrPort;          /* Window Manager graphics port (points to embedded port) */
    CGrafPort*      wMgrCPort;         /* Window Manager color port (points to embedded cPort) */
    WindowPtr       windowList;        /* Head of window list */
    WindowPtr       activeWindow;      /* Currently active window */
    AuxWinHandle    auxWinHead;        /* Auxiliary window list */
    Pattern         desktopPattern;    /* Desktop pattern */
    PixPatHandle    desktopPixPat;     /* Desktop pixel pattern (Color QD) */
    short           nextWindowID;      /* Next window ID to assign */
    Boolean         colorQDAvailable;  /* Color QuickDraw available */
    Boolean         initialized;       /* Window Manager initialized */
    void*           platformData;      /* Platform-specific data */
    GrafPort        port;              /* Embedded GrafPort (static storage - avoids heap conflicts) */
    CGrafPort       cPort;             /* Embedded CGrafPort (static storage - avoids heap conflicts) */
    WindowPtr       ghostWindow;       /* Ghost window for dragging */
    short           menuBarHeight;     /* Menu bar height */
    RgnHandle       grayRgn;           /* Desktop gray region */
    Pattern         deskPattern;       /* Alias for desktopPattern */
    Boolean         isDragging;        /* Window drag in progress */
    Point           dragOffset;        /* Drag offset from window origin */
    Boolean         isGrowing;         /* Window resize in progress */
};

/* Access to Window Manager state */

/* Extended window record for internal state tracking */

/* Window update queue entry */

/* Platform-specific data structure */

/* ============================================================================
 * Global State Extensions
 * ============================================================================ */

/* Extended Window Manager state (internal) */

/* ============================================================================
 * Utility Macros
 * ============================================================================ */

/* NOTE: Debug logging macros (WM_LOG_*, WM_DEBUG) are now defined in WMLogging.h */

/* Assertion macro */
#ifdef DEBUG_WINDOW_MANAGER
#define WM_ASSERT(cond, msg) WM_Assert(cond, msg)
#else
#define WM_ASSERT(cond, msg)
#endif

/* Safe pointer checks */
#define WM_VALID_WINDOW(w) ((w) != NULL && (w)->windowKind != 0)
#define WM_VALID_RECT(r) ((r) != NULL && (r)->right > (r)->left && (r)->bottom > (r)->top)
#define WM_VALID_POINT(p) (true) /* Points are always valid */

/* Rectangle utilities */
#define WM_RECT_WIDTH(r) ((r)->right - (r)->left)
#define WM_RECT_HEIGHT(r) ((r)->bottom - (r)->top)

#include "SystemTypes.h"
#define WM_RECT_CENTER_H(r) ((r)->left + WM_RECT_WIDTH(r) / 2)

#include "SystemTypes.h"
#define WM_RECT_CENTER_V(r) ((r)->top + WM_RECT_HEIGHT(r) / 2)

#include "SystemTypes.h"

/* Window property checks */
#define WM_WINDOW_IS_VISIBLE(w) (WM_VALID_WINDOW(w) && (w)->visible)
#define WM_WINDOW_IS_ACTIVE(w) (WM_VALID_WINDOW(w) && (w)->hilited)
#define WM_WINDOW_HAS_CLOSE_BOX(w) (WM_VALID_WINDOW(w) && (w)->goAwayFlag)

#include "SystemTypes.h"

/* A window's offscreen buffer as its retained layer (WindowLayers.c). Regions are global. */
void WM_AttachBacking(WindowPtr w);              /* its port draws into its buffer from now on (backingValid and the snapshot cleared first) */
void WM_DetachBacking(WindowPtr w);              /* before the buffer goes: the port draws on the screen again */
Boolean WM_HasBacking(WindowPtr w);
void WM_BackingBeginUpdate(WindowPtr w, RgnHandle area);          /* area (NULL: all) erased in the buffer */
void WM_BackingEndUpdate(WindowPtr w, RgnHandle area);            /* area (NULL: all) on the screen where visible; the buffer holds it */
Boolean WM_BackingPaint(WindowPtr w, RgnHandle area, RgnHandle invalid);   /* what the buffer holds put back; the rest in invalid */
void WM_FlushWindows(void);                      /* what windows drew outside updates, onto the screen (at most once a tick) */

/* A window whose refCon is this has no frame, no fill and no shadow: what its program draws sits straight on the desktop (Login). */
#define kWindowRefConFrameless 0x4E4F4652u   /* 'NOFR' */
/* In a frameless window this colour (255,1,255) is not painted as it is: it becomes kFramelessOutline over the desktop, at the
 * strength below - a translucent outline around text. The colour is the system's, so it can change in a release without the
 * programs knowing. */
#define kFramelessOutlineR 255
#define kFramelessOutlineG 128
#define kFramelessOutlineB 0
#define kFramelessOutlineAlpha 160           /* of 255 */
/* (255,2,255) is a dark halo outside it, so the outline stays legible over bright parts of the desktop. */
#define kFramelessHaloAlpha 150              /* of 255, black */

#ifdef __cplusplus
}
#endif

#endif /* __WINDOW_MANAGER_INTERNAL_H__ */