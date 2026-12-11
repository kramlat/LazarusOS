/*
 * WindowPlatform.h - Window Manager Platform Abstraction Layer
 *
 * This header defines the platform abstraction layer for the Window Manager,
 * providing interfaces that must be implemented by each target platform
 * (X11, Cocoa, Win32, Wayland, etc.) to support native windowing.
 *
 * Copyright (c) 2025 - System 7.1 Portable Project
 */

#ifndef __WINDOW_PLATFORM_H__
#define __WINDOW_PLATFORM_H__

#include "SystemTypes.h"

#include "SystemTypes.h"

#include "WindowTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Platform Configuration
 * ============================================================================ */

/* Platform capabilities flags */

/* Platform-specific window data */

/* ============================================================================
 * Platform Initialization and Shutdown
 * ============================================================================ */

/*
 * Platform_InitWindowing - Initialize platform windowing system
 *
 * Must be called before any other platform functions.
 */

/*
 * Platform_ShutdownWindowing - Shutdown platform windowing system
 *
 * Cleans up platform resources and shuts down windowing system.
 */

/*
 * Platform_GetCapabilities - Get platform capabilities
 *
 * Returns a bitmask of supported platform features.
 */
UInt32 Platform_GetCapabilities(void);

/*
 * Platform_HasColorQuickDraw - Check for Color QuickDraw support
 *
 * Returns true if platform supports color graphics operations.
 */

/* ============================================================================
 * Screen and Display Management
 * ============================================================================ */

/*
 * Platform_GetScreenBounds - Get main screen bounds
 *
 * Returns the bounds of the main display in global coordinates.
 */

/*
 * Platform_GetScreenCount - Get number of screens
 *
 * Returns the number of available displays.
 */
short Platform_GetScreenCount(void);

/*
 * Platform_GetScreenBoundsForIndex - Get bounds for specific screen
 *
 * Returns the bounds of the specified display.
 */
void Platform_GetScreenBoundsForIndex(short screenIndex, Rect* bounds);

/*
 * Platform_GetScreenFromPoint - Find screen containing point
 *
 * Returns the index of the screen containing the specified point.
 */
short Platform_GetScreenFromPoint(Point pt);

/* ============================================================================
 * Native Window Management
 * ============================================================================ */

/*
 * Platform_CreateNativeWindow - Create platform native window
 *
 * Creates the underlying native window for a Mac OS window.
 */

/*
 * Platform_DestroyNativeWindow - Destroy platform native window
 *
 * Destroys the underlying native window.
 */

/*
 * Platform_ShowNativeWindow - Show or hide native window
 *
 * Controls the visibility of the native window.
 */

/*
 * Platform_MoveNativeWindow - Move native window
 *
 * Moves the native window to the specified position.
 */

/*
 * Platform_SizeNativeWindow - Resize native window
 *
 * Changes the size of the native window.
 */

/*
 * Platform_SetNativeWindowTitle - Set native window title
 *
 * Sets the title displayed by the native window system.
 */

/*
 * Platform_BringNativeWindowToFront - Bring window to front
 *
 * Brings the native window to the front of the stacking order.
 */

/*
 * Platform_SendNativeWindowBehind - Send window behind another
 *
 * Places the native window behind another window in stacking order.
 */

/* ============================================================================
 * Graphics Port Management
 * ============================================================================ */

/*
 * Platform_InitializePort - Initialize graphics port
 *
 * Sets up a basic graphics port structure.
 */

/*
 * Platform_InitializeColorPort - Initialize color graphics port
 *
 * Sets up a color graphics port structure.
 */

/*
 * Platform_InitializeWindowPort - Initialize window's graphics port
 *
 * Sets up the graphics port for a specific window.
 */

/*
 * Platform_InitializeColorWindowPort - Initialize window's color port
 *
 * Sets up the color graphics port for a specific window.
 */

/*
 * Platform_CleanupWindowPort - Clean up window's graphics port
 *
 * Releases resources associated with a window's port.
 */

/* ============================================================================
 * Region Management
 * ============================================================================ */

/*
 * Platform_NewRgn - Create new region
 *
 * Allocates and initializes a new region handle.
 */

/*
 * Platform_DisposeRgn - Dispose region
 *
 * Releases memory used by a region.
 */

/*
 * Platform_SetRectRgn - Set region to rectangle
 *
 * Sets a region to contain the specified rectangle.
 */

/*
 * Platform_SetEmptyRgn - Set region to empty
 *
 * Sets a region to be empty (contain no points).
 */

/*
 * Platform_CopyRgn - Copy region
 *
 * Copies the contents of one region to another.
 */

/*
 * Platform_UnionRgn - Union two regions
 *
 * Sets destination region to the union of two source regions.
 */

/*
 * Platform_IntersectRgn - Intersect two regions
 *
 * Sets destination region to the intersection of two source regions.
 */

/*
 * Platform_DiffRgn - Subtract regions
 *
 * Sets destination region to srcA minus srcB.
 */

/*
 * Platform_OffsetRgn - Offset region
 *
 * Moves a region by the specified offset.
 */

/*
 * Platform_PtInRgn - Test if point is in region
 *
 * Returns true if the point is within the region.
 */

/*
 * Platform_EmptyRgn - Test if region is empty
 *
 * Returns true if the region contains no points.
 */

/*
 * Platform_GetRegionBounds - Get region bounding rectangle
 *
 * Returns the smallest rectangle that contains the region.
 */

/* ============================================================================
 * Window Drawing and Updates
 * ============================================================================ */

/*
 * Platform_BeginWindowDraw - Begin drawing in window
 *
 * Prepares the window for drawing operations.
 */

/*
 * Platform_EndWindowDraw - End drawing in window
 *
 * Finishes drawing operations and updates the display.
 */

/*
 * Platform_InvalidateWindowContent - Invalidate window content
 *
 * Marks the window's content area as needing redraw.
 */

/*
 * Platform_InvalidateWindowFrame - Invalidate window frame
 *
 * Marks the window's frame as needing redraw.
 */

/*
 * Platform_InvalidateWindowRect - Invalidate rectangle in window
 *
 * Marks the specified rectangle as needing redraw.
 */

/*
 * Platform_UpdateWindowColors - Update window color scheme
 *
 * Updates the window's appearance based on color table changes.
 */

/* ============================================================================
 * Window Regions and Layout
 * ============================================================================ */

/*
 * Platform_CalculateWindowRegions - Calculate window regions
 *
 * Computes the structure, content, and other regions for a window.
 */

/*
 * Platform_GetWindowFrameRect - Get window frame rectangle
 *
 * Returns the rectangle that includes the window frame.
 */

/*
 * Platform_GetWindowContentRect - Get window content rectangle
 *
 * Returns the rectangle of the window's content area.
 */

/*
 * Platform_GetWindowTitleBarRect - Get title bar rectangle
 *
 * Returns the rectangle of the window's title bar.
 */

/*
 * Platform_GetWindowCloseBoxRect - Get close box rectangle
 *
 * Returns the rectangle of the window's close box.
 */

/*
 * Platform_GetWindowZoomBoxRect - Get zoom box rectangle
 *
 * Returns the rectangle of the window's zoom box.
 */

/*
 * Platform_GetWindowGrowBoxRect - Get grow box rectangle
 *
 * Returns the rectangle of the window's grow box.
 */

/* ============================================================================
 * Hit Testing and Mouse Tracking
 * ============================================================================ */

/*
 * Platform_WindowHitTest - Hit test window parts
 *
 * Determines which part of the window contains the specified point.
 */

/*
 * Platform_PointInWindowPart - Test point in window part
 *
 * Returns true if the point is in the specified window part.
 */

/*
 * Platform_IsMouseDown - Check if mouse button is down
 *
 * Returns true if any mouse button is currently pressed.
 */

/*
 * Platform_GetMousePosition - Get current mouse position
 *
 * Returns the current mouse position in global coordinates.
 */

/*
 * Platform_WaitTicks - Wait for specified time
 *
 * Waits for approximately the specified number of ticks (1/60 second).
 */

/* ============================================================================
 * Visual Feedback and Tracking
 * ============================================================================ */

/*
 * Platform_HighlightWindowPart - Highlight window part
 *
 * Provides visual feedback for window part interaction.
 */

/*
 * Platform_ShowDragOutline - Show drag outline
 *
 * Displays a gray outline of the rectangle being dragged.
 */

/*
 * Platform_UpdateDragOutline - Update drag outline
 *
 * Updates the position of the drag outline from oldRect to newRect.
 */

/*
 * Platform_HideDragOutline - Hide drag outline
 *
 * Removes the drag outline from the display.
 */

/* ============================================================================
 * Event System Integration
 * ============================================================================ */

/*
 * Platform_PostWindowEvent - Post window event
 *
 * Posts an event related to a specific window.
 */

/*
 * Platform_ProcessPendingEvents - Process pending events
 *
 * Processes any pending platform events. Returns true if events were processed.
 */

/* ============================================================================
 * Color and Pattern Management
 * ============================================================================ */

/*
 * Platform_CreateStandardGrayPixPat - Create standard gray pattern
 *
 * Creates a standard 50% gray pixel pattern for the desktop.
 */

/*
 * Platform_SetDesktopPattern - Set desktop background pattern
 *
 * Sets the pattern used for the desktop background.
 */

/*
 * Platform_DisposeCTable - Dispose color table
 *
 * Releases memory used by a color table.
 */

/* ============================================================================
 * Platform-Specific Extensions
 * ============================================================================ */

/*
 * Platform_GetPlatformWindowData - Get platform-specific data
 *
 * Returns platform-specific data associated with a window.
 */
void* Platform_GetPlatformWindowData(WindowPtr window);

/*
 * Platform_SetPlatformWindowData - Set platform-specific data
 *
 * Associates platform-specific data with a window.
 */
void Platform_SetPlatformWindowData(WindowPtr window, void* data);

/*
 * Platform_GetNativeWindowHandle - Get native window handle
 *
 * Returns the native window handle for platform-specific operations.
 */
void* Platform_GetNativeWindowHandle(WindowPtr window);

/*
 * Platform_PerformNativeWindowOperation - Perform native operation
 *
 * Performs a platform-specific operation on the native window.
 */
Boolean Platform_PerformNativeWindowOperation(WindowPtr window, UInt32 operation, void* data);

/* ============================================================================
 * Error Handling and Debugging
 * ============================================================================ */

/*
 * Platform_GetLastError - Get last platform error
 *
 * Returns a description of the last platform error that occurred.
 */
const char* Platform_GetLastError(void);

/*
 * Platform_ClearLastError - Clear last error
 *
 * Clears the last recorded platform error.
 */
void Platform_ClearLastError(void);

/*
 * Platform_DebugPrint - Platform debug output
 *
 * Outputs debug information using platform-appropriate mechanisms.
 */
void Platform_DebugPrint(const char* format, ...);

/* ============================================================================
 * Platform Detection Macros
 * ============================================================================ */

/* Platform identification */
#if defined(__APPLE__) && defined(__MACH__)
    #define PLATFORM_MACOS 1
    #if TARGET_OS_IPHONE
        #define PLATFORM_IOS 1
    #endif
#elif defined(_WIN32) || defined(_WIN64)
    #define PLATFORM_WINDOWS 1
#elif defined(__linux__)
    #define PLATFORM_LINUX 1
#elif defined(__unix__) || defined(__unix)
    #define PLATFORM_UNIX 1
#endif

/* Windowing system detection */
#if defined(PLATFORM_MACOS) && !defined(PLATFORM_IOS)
    #define WINDOWING_COCOA 1
#elif defined(PLATFORM_WINDOWS)
    #define WINDOWING_WIN32 1
#elif defined(PLATFORM_LINUX) || defined(PLATFORM_UNIX)
    #if defined(WAYLAND_AVAILABLE)
        #define WINDOWING_WAYLAND 1
    #else
        #define WINDOWING_X11 1
    #endif
#endif

void PlatformDrawRGBABitmap(const UInt8* rgba_data, int width, int height, int dest_x, int dest_y);

#ifdef __cplusplus
}
#endif


#endif /* __WINDOW_PLATFORM_H__ */
