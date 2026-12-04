/*
 * CFMLibraries.c - the toolkit's own libraries, registered with the Code Fragment Manager so a
 * fragment's imports can resolve against them. LO64 fragments are native x86-64, so the addresses
 * are the real entry points, called directly (System V calling convention).
 */
#include "CodeFragments.h"
#include "Appearance/Appearance.h"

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
    CFM_RegisterLibrary("AppearanceLib", appearance, (SInt32)(sizeof appearance / sizeof appearance[0]));
}
