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
#include <string.h>
#include "main.h"
#include "CodeFragmentManager/CFMLibraries.h"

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
    };
    CFM_RegisterLibrary("InterfaceLib", interface, (SInt32)(sizeof interface / sizeof interface[0]));
    CFM_RegisterLibrary("AppearanceLib (ROM)", appearance, (SInt32)(sizeof appearance / sizeof appearance[0]));
}
