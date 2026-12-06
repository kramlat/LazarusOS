/*
 * Appearance.h - the start of the Appearance Manager
 *
 * For now it holds one setting, monochrome, and the rule for drawing the zinc
 * look in black and white: every zinc colour falls into black, white, or (for
 * the middle greys) a 50% dither. Icons switch to their 1-bit versions. The
 * Appearance Manager proper (colour schemes, highlight colour, shade button)
 * grows out of this.
 */
#ifndef APPEARANCE_H
#define APPEARANCE_H

#include "SystemTypes.h"
#include <stdint.h>

Boolean  Appearance_IsMonochrome(void);
void     Appearance_SetMonochrome(Boolean mono);

/* The selection colour (default purple 0xFFCD7DF7): the purple, pink and magenta of every control follows it.
 * Appearance_Accent maps a colour from the art to the same colour in the selection hue (greys and other hues pass through). */
uint32_t Appearance_GetSelectionColor(void);
void     Appearance_SetSelectionColor(uint32_t argb);
uint32_t Appearance_Accent(uint32_t argb);
/* The highlight colour: selected text and list rows (the primary highlight brush). */
uint32_t Appearance_GetHighlightColor(void);
void     Appearance_SetHighlightColor(uint32_t argb);

/* Where a scroll bar puts its two arrow buttons: one at each end, or both together at the bottom / right end. */
enum { kScrollArrowsSplit = 0, kScrollArrowsTogether = 1 };
short    Appearance_GetScrollArrows(void);
void     Appearance_SetScrollArrows(short placement);

/* After changing any of the settings above: recalculate every control, repaint every window and the menu bar, so the
 * change shows on the fly. */
void     Appearance_Refresh(void);

/* A zinc colour (0xAARRGGBB) as the monochrome look draws it at (x, y). */
uint32_t Appearance_MonoPixel(uint32_t argb, int x, int y);

/* Paint r (current port, local coordinates) in a zinc colour through QuickDraw,
 * or its black/white/grey-pattern simplification in monochrome. Leaves the
 * port's pen and colours as it found them. */
void     Appearance_PaintRectRGB(const Rect* r, uint32_t argb);


/* ===========================================================================================
 * The Appearance Manager API, after Apple's Universal Interfaces 3.2 (AppearanceLib 1.1), with
 * Zinc (kThemeZincAppearance, 'zinc') as the default and only built-in theme. Types, constants
 * and calls follow the Apple names and argument orders so Appearance-aware code ports as is.
 * Implemented so far (src/Appearance/Appearance.c): the client calls, SetThemeBackground /
 * SetThemePen / SetThemeTextColor, the separator, placard, well, focus rect, group, tab pane,
 * tab and push-button drawers, GetThemeMetric (the Zinc metrics), and GetTheme / SetTheme /
 * IterateThemes. The rest of the API (track, menu and window drawers, theme text, sounds,
 * cursors) is still to come; nothing is declared here that is not implemented.
 * ======================================================================================== */
typedef SInt16 ThemeBrush;
typedef SInt16 ThemeTextColor;
typedef UInt32 ThemeDrawState;
typedef UInt16 ThemeButtonKind;
typedef UInt16 ThemeButtonValue;
typedef UInt16 ThemeButtonAdornment;
typedef UInt32 ThemeMetric;
typedef UInt16 ThemeFontID;
typedef UInt16 ThemeTrackKind;
typedef UInt16 ThemeWindowType;
typedef UInt16 ThemeTabStyle;
typedef UInt16 ThemeTabDirection;

enum { kThemeStateInactive = 0, kThemeStateActive = 1, kThemeStatePressed = 2, kThemeStateRollover = 6,
       kThemeStateUnavailable = 7, kThemeStateUnavailableInactive = 8 };

/* ThemeBrush: 1-31 as in the Universal Interfaces; 32-49 are the button and bevel shadows. */
enum {
    kThemeBrushBlack = -1, kThemeBrushWhite = -2, kThemeBrushPrimaryHighlightColor = -3, kThemeBrushSecondaryHighlightColor = -4,
    kThemeBrushDialogBackgroundActive = 1, kThemeBrushDialogBackgroundInactive = 2,
    kThemeBrushAlertBackgroundActive = 3, kThemeBrushAlertBackgroundInactive = 4,
    kThemeBrushModelessDialogBackgroundActive = 5, kThemeBrushModelessDialogBackgroundInactive = 6,
    kThemeBrushUtilityWindowBackgroundActive = 7, kThemeBrushUtilityWindowBackgroundInactive = 8,
    kThemeBrushListViewSortColumnBackground = 9, kThemeBrushListViewBackground = 10,
    kThemeBrushIconLabelBackground = 11, kThemeBrushListViewSeparator = 12, kThemeBrushChasingArrows = 13,
    kThemeBrushDragHilite = 14, kThemeBrushDocumentWindowBackground = 15, kThemeBrushFinderWindowBackground = 16,
    kThemeBrushScrollBarDelimiterActive = 17, kThemeBrushScrollBarDelimiterInactive = 18,
    kThemeBrushFocusHighlight = 19, kThemeBrushPopupArrowActive = 20, kThemeBrushPopupArrowPressed = 21,
    kThemeBrushPopupArrowInactive = 22, kThemeBrushAppleGuideCoachmark = 23, kThemeBrushIconLabelBackgroundSelected = 24,
    kThemeBrushStaticAreaFill = 25, kThemeBrushActiveAreaFill = 26,
    kThemeBrushButtonFrameActive = 27, kThemeBrushButtonFrameInactive = 28,
    kThemeBrushButtonFaceActive = 29, kThemeBrushButtonFacePressed = 30, kThemeBrushButtonFaceInactive = 31,
    kThemeBrushButtonActiveDarkShadow = 32, kThemeBrushButtonActiveLightShadow = 33,
    kThemeBrushButtonInactiveDarkShadow = 34, kThemeBrushButtonInactiveLightShadow = 35,
    kThemeBrushButtonPressedDarkShadow = 36, kThemeBrushButtonPressedLightShadow = 37,
    kThemeBrushBevelActiveLight = 38, kThemeBrushBevelActiveDark = 39,
    kThemeBrushBevelInactiveLight = 40, kThemeBrushBevelInactiveDark = 41,
    kThemeBrushNotificationWindowBackground = 42, kThemeBrushMovableModalBackground = 43,
    kThemeBrushSheetBackgroundOpaque = 44, kThemeBrushDrawerBackground = 45,
    kThemeBrushToolbarBackground = 46, kThemeBrushStaticAreaFillInactive = 47,
    kThemeBrushActiveAreaFillInactive = 48, kThemeBrushTabPaneBackground = 49
};

enum {
    kThemeTextColorDialogActive = 1, kThemeTextColorDialogInactive = 2, kThemeTextColorAlertActive = 3,
    kThemeTextColorAlertInactive = 4, kThemeTextColorModelessDialogActive = 5, kThemeTextColorModelessDialogInactive = 6,
    kThemeTextColorWindowHeaderActive = 7, kThemeTextColorWindowHeaderInactive = 8, kThemeTextColorPlacardActive = 9,
    kThemeTextColorPlacardInactive = 10, kThemeTextColorPlacardPressed = 11, kThemeTextColorPushButtonActive = 12,
    kThemeTextColorPushButtonInactive = 13, kThemeTextColorPushButtonPressed = 14, kThemeTextColorBevelButtonActive = 15,
    kThemeTextColorBevelButtonInactive = 16, kThemeTextColorBevelButtonPressed = 17, kThemeTextColorPopupButtonActive = 18,
    kThemeTextColorPopupButtonInactive = 19, kThemeTextColorPopupButtonPressed = 20, kThemeTextColorIconLabel = 21,
    kThemeTextColorListView = 22, kThemeTextColorWhite = 23, kThemeTextColorBlack = 24
};

enum { kThemePushButton = 0, kThemeCheckBox = 1, kThemeRadioButton = 2, kThemeBevelButton = 3, kThemePopupButton = 4 };
enum { kThemeButtonOff = 0, kThemeButtonOn = 1, kThemeButtonMixed = 2 };
enum { kThemeAdornmentNone = 0, kThemeAdornmentDefault = 1, kThemeAdornmentFocus = 4 };
enum { kThemeTabNonFront = 0, kThemeTabNonFrontPressed = 1, kThemeTabNonFrontInactive = 2, kThemeTabFront = 3,
       kThemeTabFrontInactive = 4, kThemeTabNonFrontUnavailable = 5, kThemeTabFrontUnavailable = 6 };
enum { kThemeTabNorth = 0, kThemeTabSouth = 1, kThemeTabEast = 2, kThemeTabWest = 3 };

enum {   /* ThemeMetric: the Zinc values */
    kThemeMetricScrollBarWidth = 0, kThemeMetricSmallScrollBarWidth = 1, kThemeMetricCheckBoxHeight = 2,
    kThemeMetricRadioButtonHeight = 3, kThemeMetricPushButtonHeight = 19, kThemeMetricTabFrameOverlap = 20,
    kThemeMetricTabHeight = 21, kThemeMetricMenuBarHeight = 22, kThemeMetricPopupButtonHeight = 24
};

#define kThemeZincAppearance 0x7A696E63u   /* 'zinc' */
#define kAppearanceChanged   0x6368616Eu   /* 'chan': the Appearance suite's event, sent on any change */

typedef struct { ThemeDrawState state; ThemeButtonValue value; ThemeButtonAdornment adornment; } ThemeButtonDrawInfo;
typedef void (*ThemeTabTitleDrawProcPtr)(const Rect* bounds, ThemeTabStyle style, ThemeTabDirection direction,
                                         SInt16 depth, Boolean isColorDev, UInt32 userData);
typedef void (*ThemeButtonDrawProcPtr)(const Rect* bounds, ThemeButtonKind kind, const ThemeButtonDrawInfo* info,
                                       UInt32 userData, SInt16 depth, Boolean isColorDev);
typedef Boolean (*ThemeIteratorProc)(const char* name, UInt32 themeType, void* userData);   /* return false to stop */

OSStatus RegisterAppearanceClient(void);
OSStatus UnregisterAppearanceClient(void);
Boolean  IsAppearanceClient(void);

OSStatus SetThemeBackground(ThemeBrush inBrush, SInt16 inDepth, Boolean inIsColorDevice);
OSStatus SetThemePen(ThemeBrush inBrush, SInt16 inDepth, Boolean inIsColorDevice);
OSStatus SetThemeTextColor(ThemeTextColor inColor, SInt16 inDepth, Boolean inIsColorDevice);
uint32_t Appearance_BrushRGB(ThemeBrush brush);    /* the Zinc colour (0xAARRGGBB) behind a brush */

OSStatus DrawThemeSeparator(const Rect* bounds, ThemeDrawState state);
OSStatus DrawThemePlacard(const Rect* bounds, ThemeDrawState state);
OSStatus DrawThemeGenericWell(const Rect* bounds, ThemeDrawState state, Boolean fillCenter);
OSStatus DrawThemeFocusRect(const Rect* bounds, Boolean hasFocus);
OSStatus DrawThemePrimaryGroup(const Rect* bounds, ThemeDrawState state);
OSStatus DrawThemeSecondaryGroup(const Rect* bounds, ThemeDrawState state);
OSStatus DrawThemeTabPane(const Rect* bounds, ThemeDrawState state);
OSStatus DrawThemeTab(const Rect* bounds, ThemeTabStyle style, ThemeTabDirection direction,
                      ThemeTabTitleDrawProcPtr labelProc, UInt32 userData);
OSStatus DrawThemeButton(const Rect* bounds, ThemeButtonKind kind, const ThemeButtonDrawInfo* newInfo,
                         const ThemeButtonDrawInfo* prevInfo, void* eraseProc, ThemeButtonDrawProcPtr labelProc, UInt32 userData);
OSStatus GetThemeMetric(ThemeMetric metric, SInt32* outMetric);

/* Themes: Zinc is built in; every other theme is a 'thme' file in System Folder:Appearance:Theme Files. */
OSStatus GetTheme(char* outName, UInt32 nameSize);
OSStatus SetTheme(const char* name);
OSStatus IterateThemes(ThemeIteratorProc proc, void* userData);
void     Appearance_FindTheme(const char* name, Boolean* found);

#endif
