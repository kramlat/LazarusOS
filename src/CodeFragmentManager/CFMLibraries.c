/*
 * CFMLibraries.c - the toolkit's own libraries, registered with the Code Fragment Manager so a
 * fragment's imports can resolve against them. LO64 fragments are native x86-64, so the addresses
 * are the real entry points, called directly (System V calling convention).
 */
#include "CodeFragments.h"
#include "Appearance/Appearance.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "FS/vfs.h"
#include "FontManager/FontManager.h"
#include "Platform/PRAM.h"
#include "ControlManager/ControlDefProcs.h"
#include "ControlManager/ControlManager.h"
#include "ControlManager/StandardControls.h"
#include "MemoryMgr/MemoryManager.h"
#include "WindowManager/WindowEvents.h"
#include "WindowManager/WindowManager.h"
#include <string.h>
#include "main.h"
#include "CodeFragmentManager/CFMLibraries.h"
#include "QuickDraw/QDCompositor.h"

void CFM_RegisterToolkitLibraries(void) {
    static const CFMSymbol appearance[] = {
        { "RegisterAppearanceClient",   (void*)RegisterAppearanceClient,   kCodeCFragSymbol },
        { "UnregisterAppearanceClient", (void*)UnregisterAppearanceClient, kCodeCFragSymbol },
        { "IsAppearanceClient",         (void*)IsAppearanceClient,         kCodeCFragSymbol },
        { "SetThemeBackground",         (void*)SetThemeBackground,         kCodeCFragSymbol },
        { "SetThemePen",                (void*)SetThemePen,                kCodeCFragSymbol },
        { "SetThemeTextColor",          (void*)SetThemeTextColor,          kCodeCFragSymbol },
        { "DrawThemeSeparator",         (void*)DrawThemeSeparator,         kCodeCFragSymbol },
        { "DrawThemePlacard",           (void*)DrawThemePlacard,           kCodeCFragSymbol },
        { "DrawThemeGenericWell",       (void*)DrawThemeGenericWell,       kCodeCFragSymbol },
        { "DrawThemeFocusRect",         (void*)DrawThemeFocusRect,         kCodeCFragSymbol },
        { "DrawThemeTabPane",           (void*)DrawThemeTabPane,           kCodeCFragSymbol },
        { "DrawThemeTab",               (void*)DrawThemeTab,               kCodeCFragSymbol },
        { "DrawThemeButton",            (void*)DrawThemeButton,            kCodeCFragSymbol },
        { "GetThemeMetric",             (void*)GetThemeMetric,             kCodeCFragSymbol },
        { "GetTheme",                   (void*)GetTheme,                   kCodeCFragSymbol },
        { "SetTheme",                   (void*)SetTheme,                   kCodeCFragSymbol },
        { "IterateThemes",              (void*)IterateThemes,              kCodeCFragSymbol },
        { "Appearance_GetCompositing",  (void*)Appearance_GetCompositing,  kCodeCFragSymbol },
    };
    /* InterfaceLib: the toolkit entry points that fragments import (QuickDraw, the VFS, and the few C library
     * functions they use until POSIX LibC is a shared library of its own). */
    static const CFMSymbol interface[] = {
        { "PaintRect", (void*)PaintRect, kCodeCFragSymbol },     { "PenNormal", (void*)PenNormal, kCodeCFragSymbol },
        { "PenPat", (void*)PenPat, kCodeCFragSymbol },           { "GetPort", (void*)GetPort, kCodeCFragSymbol },
        { "ForeColor", (void*)ForeColor, kCodeCFragSymbol },     { "BackColor", (void*)BackColor, kCodeCFragSymbol },
        { "RGBForeColor", (void*)RGBForeColor, kCodeCFragSymbol }, { "RGBBackColor", (void*)RGBBackColor, kCodeCFragSymbol },
        { "qd", (void*)&qd, kDataCFragSymbol },
        { "VFS_GetBootVRef", (void*)VFS_GetBootVRef, kCodeCFragSymbol }, { "VFS_Lookup", (void*)VFS_Lookup, kCodeCFragSymbol },
        { "VFS_Enumerate", (void*)VFS_Enumerate, kCodeCFragSymbol },
        { "strcmp", (void*)strcmp, kCodeCFragSymbol },           { "strncpy", (void*)strncpy, kCodeCFragSymbol },
        { "memcpy", (void*)memcpy, kCodeCFragSymbol },           { "memset", (void*)memset, kCodeCFragSymbol },
        { "TextFont", (void*)TextFont, kCodeCFragSymbol },
        { "TextSize", (void*)TextSize, kCodeCFragSymbol },
        { "TextFace", (void*)TextFace, kCodeCFragSymbol },
        { "SetPort", (void*)SetPort, kCodeCFragSymbol },
        { "InvalRect", (void*)InvalRect, kCodeCFragSymbol },
        { "RectRgn", (void*)RectRgn, kCodeCFragSymbol },
        { "SetRect", (void*)SetRect, kCodeCFragSymbol },
        { "NewPtr", (void*)NewPtr, kCodeCFragSymbol },
        { "DisposePtr", (void*)DisposePtr, kCodeCFragSymbol },
        { "PRAM_GetByte", (void*)PRAM_GetByte, kCodeCFragSymbol },
        { "PRAM_SetByte", (void*)PRAM_SetByte, kCodeCFragSymbol },
        { "PRAM_Read", (void*)PRAM_Read, kCodeCFragSymbol },
        { "PRAM_Write", (void*)PRAM_Write, kCodeCFragSymbol },
        { "strlen", (void*)strlen, kCodeCFragSymbol },
        { "CTL_DrawChasingArrows", (void*)CTL_DrawChasingArrows, kCodeCFragSymbol },
        { "CTL_DrawCheckBox", (void*)CTL_DrawCheckBox, kCodeCFragSymbol },
        { "CTL_DrawEditFrame", (void*)CTL_DrawEditFrame, kCodeCFragSymbol },
        { "CTL_DrawGroupBox", (void*)CTL_DrawGroupBox, kCodeCFragSymbol },
        { "CTL_DrawImageWell", (void*)CTL_DrawImageWell, kCodeCFragSymbol },
        { "CTL_DrawPopupButton", (void*)CTL_DrawPopupButton, kCodeCFragSymbol },
        { "CTL_DrawProgress", (void*)CTL_DrawProgress, kCodeCFragSymbol },
        { "CTL_DrawProgressBusy", (void*)CTL_DrawProgressBusy, kCodeCFragSymbol },
        { "CTL_DrawPushButton", (void*)CTL_DrawPushButton, kCodeCFragSymbol },
        { "CTL_DrawRadio", (void*)CTL_DrawRadio, kCodeCFragSymbol },
        { "CTL_DrawSlider", (void*)CTL_DrawSlider, kCodeCFragSymbol },
        { "CTL_DrawTab", (void*)CTL_DrawTab, kCodeCFragSymbol },
        { "CTL_DrawTabPane", (void*)CTL_DrawTabPane, kCodeCFragSymbol },
        { "CTL_DrawWindowHeader", (void*)CTL_DrawWindowHeader, kCodeCFragSymbol },
        { "CTL_SliderThumbRect", (void*)CTL_SliderThumbRect, kCodeCFragSymbol },
        { "CTL_SliderValueAt", (void*)CTL_SliderValueAt, kCodeCFragSymbol },
        { "ZincScrollBar_DragRatio", (void*)ZincScrollBar_DragRatio, kCodeCFragSymbol },
        { "ZincScrollBar_Draw", (void*)ZincScrollBar_Draw, kCodeCFragSymbol },
        { "ZincScrollBar_GetThumb", (void*)ZincScrollBar_GetThumb, kCodeCFragSymbol },
        { "ZincScrollBar_HitTest", (void*)ZincScrollBar_HitTest, kCodeCFragSymbol },
    };
    CFM_RegisterLibrary("InterfaceLib", interface, (SInt32)(sizeof interface / sizeof interface[0]));
    CFM_RegisterLibrary("AppearanceLib (ROM)", appearance, (SInt32)(sizeof appearance / sizeof appearance[0]));

    /* VulkanLib: the Vulkan device's entry points (src/Vulkan), for code that runs in the system - the Compositing Extension. */
    static const CFMSymbol vulkan[] = {
#include "gen/vulkanlib_symbols.h"
    };
    /* QuickDrawVulkanLib: what QuickDraw lends the Compositing Extension - its Vulkan device, its images - and where it installs itself. */
    static const CFMSymbol qdvulkan[] = {
        { "QDVK_GetDeviceInfo", (void*)QDVK_GetDeviceInfo, kCodeCFragSymbol },
        { "QDVK_GetImage", (void*)QDVK_GetImage, kCodeCFragSymbol },
        { "QDVK_Log", (void*)QDVK_Log, kCodeCFragSymbol },
        { "QDVK_InstallCompositor", (void*)QDVK_InstallCompositor, kCodeCFragSymbol },
    };
    CFM_RegisterLibrary("VulkanLib", vulkan, (SInt32)(sizeof vulkan / sizeof vulkan[0]));
    CFM_RegisterLibrary("QuickDrawVulkanLib", qdvulkan, (SInt32)(sizeof qdvulkan / sizeof qdvulkan[0]));
}
