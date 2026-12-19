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
 * Implemented so far (src/Appearance/Appearance.c): the client calls; brushes, pen, text colour and window background;
 * the separator, placard, well, focus rect, group, tab pane, tab, push/check/radio/popup button, edit text frame, list box
 * frame, window header, popup arrow, chasing arrows, grow box and scroll bar delimiter drawers; button geometry; the drawing
 * state; theme fonts; the track API (scroll bars, sliders, progress bars: draw, hit test, thumb geometry); GetThemeMetric;
 * and GetTheme / SetTheme / IterateThemes. Still to come: menu and window frame drawers, theme text boxes (they take
 * CFStrings), cursors and sounds. Nothing is declared here that is not implemented.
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
Boolean  Appearance_GetShadeOnDoubleClick(void);               /* Options > collapse windows when double-clicking the title bar */
void     Appearance_SetShadeOnDoubleClick(Boolean on);
/* Compositing (drawn by the Compositing Extension when it is installed): translucent drag outlines rather than XOR frames, soft
 * shadows under windows and menus, and a menu bar and menus the desktop shows through. All on unless turned off; kept in PRAM. */
typedef struct { Boolean translucentOutlines; Boolean windowShadows; Boolean translucentMenus; } AppearanceCompositing;
void     Appearance_GetCompositing(AppearanceCompositing* out);
void     Appearance_SetCompositing(const AppearanceCompositing* in);
OSStatus GetThemeMetric(ThemeMetric metric, SInt32* outMetric);

/* Themes: Zinc is built in; every other theme is a 'thme' file in System Folder:Appearance:Theme Files. */
OSStatus GetTheme(char* outName, UInt32 nameSize);
OSStatus SetTheme(const char* name);
OSStatus IterateThemes(ThemeIteratorProc proc, void* userData);
void     Appearance_FindTheme(const char* name, Boolean* found);

/* ---- Tier 1 additions: more drawers, button geometry, grow boxes, drawing state, fonts ---------------------------------- */
typedef SInt16 ThemeFontIDValue;
typedef UInt16 ThemeArrowOrientation;
typedef UInt16 ThemePopupArrowSize;
typedef UInt16 ThemeGrowDirection;
typedef UInt16 ThemeBackgroundKind;
typedef UInt32 ThemeWindowAttributes;
typedef void (*ThemeEraseProcPtr)(const Rect* bounds, UInt32 eraseData, SInt16 depth, Boolean isColorDev);
typedef struct ThemeDrawingStateRec* ThemeDrawingState;

enum { kThemeArrowLeft = 0, kThemeArrowDown = 1, kThemeArrowRight = 2, kThemeArrowUp = 3 };
enum { kThemeArrow3pt = 0, kThemeArrow5pt = 1, kThemeArrow7pt = 2, kThemeArrow9pt = 3 };
enum { kThemeGrowLeft = 1, kThemeGrowRight = 2, kThemeGrowUp = 4, kThemeGrowDown = 8 };
enum { kThemeBackgroundTabPane = 1, kThemeBackgroundPlacard = 2, kThemeBackgroundWindowHeader = 3,
       kThemeBackgroundListViewWindowHeader = 4, kThemeBackgroundSecondaryGroupBox = 5 };
enum { kThemeSystemFont = 0, kThemeSmallSystemFont = 1, kThemeSmallEmphasizedSystemFont = 2, kThemeViewsFont = 3,
       kThemeEmphasizedSystemFont = 4, kThemeApplicationFont = 5, kThemeLabelFont = 6, kThemeMenuTitleFont = 100,
       kThemeMenuItemFont = 101, kThemeMenuItemMarkFont = 102, kThemeMenuItemCmdKeyFont = 103, kThemeWindowTitleFont = 104,
       kThemePushButtonFont = 105, kThemeUtilityWindowTitleFont = 106, kThemeAlertHeaderFont = 107,
       kThemeToolbarFont = 108, kThemeMiniSystemFont = 109 };
enum { kThemeWindowHasGrow = 1, kThemeWindowHasHorizontalScrollBar = 2, kThemeWindowHasVerticalScrollBar = 4,
       kThemeWindowHasFullZoom = 8, kThemeWindowHasCloseBox = 0x10, kThemeWindowHasCollapseBox = 0x20 };

Boolean  IsThemeInColor(SInt16 inDepth, Boolean inIsColorDevice);
OSStatus SetThemeWindowBackground(WindowPtr inWindow, ThemeBrush inBrush, Boolean inUpdate);
OSStatus ApplyThemeBackground(ThemeBackgroundKind inKind, const Rect* bounds, ThemeDrawState state, SInt16 inDepth, Boolean inIsColorDevice);

OSStatus DrawThemeWindowHeader(const Rect* bounds, ThemeDrawState state);
OSStatus DrawThemeWindowListViewHeader(const Rect* bounds, ThemeDrawState state);
OSStatus DrawThemeEditTextFrame(const Rect* bounds, ThemeDrawState state);
OSStatus DrawThemeListBoxFrame(const Rect* bounds, ThemeDrawState state);
OSStatus DrawThemeModelessDialogFrame(const Rect* bounds, ThemeDrawState state);
OSStatus DrawThemePopupArrow(const Rect* bounds, ThemeArrowOrientation orientation, ThemePopupArrowSize size,
                             ThemeDrawState state, ThemeEraseProcPtr eraseProc, UInt32 eraseData);
OSStatus DrawThemeChasingArrows(const Rect* bounds, UInt32 index, ThemeDrawState state, ThemeEraseProcPtr eraseProc, UInt32 eraseData);
OSStatus DrawThemeStandaloneGrowBox(Point origin, ThemeGrowDirection growDirection, Boolean isSmall, ThemeDrawState state);
OSStatus DrawThemeStandaloneNoGrowBox(Point origin, ThemeGrowDirection growDirection, Boolean isSmall, ThemeDrawState state);
OSStatus GetThemeStandaloneGrowBoxBounds(Point origin, ThemeGrowDirection growDirection, Boolean isSmall, Rect* outBounds);
OSStatus DrawThemeScrollBarDelimiters(ThemeWindowType flavor, const Rect* inContRect, ThemeDrawState state, ThemeWindowAttributes attributes);

OSStatus GetThemeButtonContentBounds(const Rect* inBounds, ThemeButtonKind inKind, const ThemeButtonDrawInfo* inDrawInfo, Rect* outBounds);
OSStatus GetThemeButtonBackgroundBounds(const Rect* inBounds, ThemeButtonKind inKind, const ThemeButtonDrawInfo* inDrawInfo, Rect* outBounds);

OSStatus NormalizeThemeDrawingState(void);
OSStatus GetThemeDrawingState(ThemeDrawingState* outState);
OSStatus SetThemeDrawingState(ThemeDrawingState inState, Boolean inDisposeNow);
OSStatus DisposeThemeDrawingState(ThemeDrawingState inState);

OSStatus UseThemeFont(ThemeFontID inFontID, ScriptCode inScript);
OSStatus GetThemeFont(ThemeFontID inFontID, ScriptCode inScript, Str255 outFontName, SInt16* outFontSize, Style* outStyle);

/* ---- Tier 2: tracks (scroll bars, sliders, progress bars) ---- */
typedef UInt8 ThemeTrackEnableState;
typedef UInt32 ThemeTrackAttributes;
enum { kThemeScrollBarMedium = 0, kThemeSmallScrollBar = 1, kThemeSliderMedium = 3, kThemeProgressBarMedium = 12,
       kThemeIndeterminateBarMedium = 13, kThemeRelevanceBar = 14 };
enum { kThemeTrackHorizontal = 1, kThemeTrackRightToLeft = 2, kThemeTrackShowThumb = 4, kThemeTrackThumbRgnIsNotGhost = 8,
       kThemeTrackNoScrollBarArrows = 16, kThemeTrackHasFocus = 32 };
enum { kThemeTrackActive = 0, kThemeTrackDisabled = 1, kThemeTrackNothingToScroll = 2, kThemeTrackInactive = 3 };
enum { kThemePartUpButton = 20, kThemePartDownButton = 21, kThemePartPageUpArea = 22, kThemePartPageDownArea = 23, kThemePartIndicator = 129 };

typedef struct { SInt32 viewsize; UInt8 pressState; } ScrollBarTrackInfo;
typedef struct { UInt8 thumbDir; UInt8 pressState; } SliderTrackInfo;
typedef struct { UInt8 phase; } ProgressTrackInfo;
typedef struct {
    ThemeTrackKind kind; Rect bounds; SInt32 min, max, value; UInt32 reserved; ThemeTrackAttributes attributes;
    ThemeTrackEnableState enableState; UInt8 filler1;
    union { ScrollBarTrackInfo scrollbar; SliderTrackInfo slider; ProgressTrackInfo progress; } trackInfo;
} ThemeTrackDrawInfo;

OSStatus DrawThemeTrack(const ThemeTrackDrawInfo* drawInfo, RgnHandle rgnGhost, ThemeEraseProcPtr eraseProc, UInt32 eraseData);
Boolean  HitTestThemeTrack(const ThemeTrackDrawInfo* drawInfo, Point mouse, ControlPartCode* partHit);
OSStatus GetThemeTrackBounds(const ThemeTrackDrawInfo* drawInfo, Rect* bounds);
OSStatus GetThemeTrackThumbBounds(const ThemeTrackDrawInfo* drawInfo, Rect* thumb);
OSStatus GetThemeTrackThumbRgn(const ThemeTrackDrawInfo* drawInfo, RgnHandle thumbRgn);
OSStatus GetThemeTrackDragRect(const ThemeTrackDrawInfo* drawInfo, Rect* dragRect);
OSStatus GetThemeTrackThumbPositionFromOffset(const ThemeTrackDrawInfo* drawInfo, Point thumbOffset, SInt32* relativePosition);
OSStatus GetThemeTrackLiveValue(const ThemeTrackDrawInfo* drawInfo, SInt32 relativePosition, SInt32* currentValue);
OSStatus DrawThemeTrackTickMarks(const ThemeTrackDrawInfo* drawInfo, UInt32 numTicks, ThemeEraseProcPtr eraseProc, UInt32 eraseData);

#endif
