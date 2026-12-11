/*
 * MenuTrack.c - Basic dropdown rendering and tracking
 *
 * Draws menu item list under the title and lets user select with mouse.
 */

#include "SystemTypes.h"
#include "MenuManager/MenuManager.h"
#include "Appearance/Appearance.h"
#include "Finder/FinderLabels.h"
#include "QuickDrawConstants.h"
#include "System71StdLib.h"
#include "FontManager/FontTypes.h"
#include "MenuManager/MenuLogging.h"
#include "MenuManager/MenuDefProcs.h"
#include "MenuManager/MenuTypes.h"
#include "QuickDraw/QuickDraw.h"
#include "FontManager/FontManager.h"
#include "EventManager/EventTypes.h"  /* For mouse masks */

/* Function declarations */
extern SInt16 CountMenuItems(MenuHandle theMenu);

/* External functions */
extern void serial_puts(const char* str);
extern QDGlobals qd;
extern void QD_SetScreenPort(void);
extern void DrawDesktop(void);
extern void DrawText(const void* textBuf, short firstByte, short byteCount);
extern void DrawVolumeIcon(void);
extern Boolean Button(void);          /* Check if mouse button is pressed */
extern void GetMouse(Point* mouseLoc);
extern void MoveTo(short h, short v);
extern void DrawMenuBar(void);        /* Redraw the menu bar */
extern Boolean CheckMenuItemSeparator(MenuHandle theMenu, short item);
extern Boolean CheckMenuItemEnabled(MenuHandle theMenu, short item);
extern void GetItemCmd(MenuHandle theMenu, short item, short* cmdChar);
extern void GetItemMark(MenuHandle theMenu, short item, short* markChar);
extern void GetItemSubmenu(MenuHandle theMenu, short item, short* submenuID);

/* Forward declarations for static functions */
static void DrawHighlightRect(short left, short top, short right, short bottom, Boolean highlight);
static void DrawInvertedText(const char* text, short x, short y, Boolean inverted);
static void DrawInvertedAppleIcon(short x, short y);
void DrawMenuBarWithHighlight(short highlightMenuID);

/* Forward declarations for menu tracking functions */
long BeginTrackMenu(short menuID, Point *startPt);
void UpdateMenuTrackingNew(Point mousePt);
long EndMenuTrackingNew(void);
Boolean IsMenuTrackingNew(void);
long TrackMenu(short menuID, Point *startPt);

/* Global menu tracking state for event-based menu handling */
static struct {
    Boolean isTracking;        /* Are we currently tracking a menu? */
    MenuHandle activeMenu;      /* The menu being tracked */
    short menuID;              /* ID of active menu */
    short menuLeft;            /* Left edge of dropdown */
    short menuTop;             /* Top edge of dropdown */
    short menuWidth;           /* Width of dropdown */
    short menuHeight;          /* Height of dropdown */
    short itemCount;           /* Number of items */
    short highlightedItem;     /* Currently highlighted item (0=none) */
    short lineHeight;          /* Height of each menu item */
    short titleLeft;           /* Left position of menu title in menu bar */
    short titleWidth;          /* Width of menu title in menu bar */
} g_menuTrackState = {0};

/* Global framebuffer from main.c */
extern void* framebuffer;
extern uint32_t fb_width;
extern uint32_t fb_height;
extern uint32_t fb_pitch;

/* Rect helpers */
extern void SetRect(Rect* rect, short left, short top, short right, short bottom);
extern void InvalRect(const Rect* rect);

/* Draw filled rectangle */
/* The zinc look of a pull-down menu (from the supplied mock-up): a light grey face,
 * a two-tone divider, and a dark shadow down the right and bottom edges. */
/* The values belong to the current MDEF (MenuDefProcs.c), not to this file. */
#define MENU_FACE        (MDEF_Current()->face)
#define MENU_RULE_DARK   (MDEF_Current()->ruleDark)
#define MENU_RULE_LIGHT  (MDEF_Current()->ruleLight)
#define MENU_SHADOW      (MDEF_Current()->shadow)
/* Selection colour: purple, from the zinc mock-up. A fixed choice for now; the
 * Appearance Manager will make it configurable. */
#define MENU_HILITE      Appearance_Accent(MDEF_Current()->hilite)   /* the mock-up purple, in the control tint (Variation) hue */
#define kMenuShadow      (MDEF_Current()->shadowSize)

static void DrawMenuRect(short left, short top, short right, short bottom, uint32_t color) {
    if (!framebuffer) return;

    uint32_t *fb = (uint32_t*)framebuffer;
    int pitch = fb_pitch / 4;

    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > (int)fb_width) right = fb_width;
    if (bottom > (int)fb_height) bottom = fb_height;
    if (left >= right || top >= bottom) return;

    Boolean mono = Appearance_IsMonochrome();
    for (int y = top; y < bottom; y++) {
        for (int x = left; x < right; x++) {
            fb[y * pitch + x] = mono ? Appearance_MonoPixel(color, x, y) : color;
        }
    }
}

/*
 * Grey out a drawn row by removing every other pixel, which is what the System
 * 7 MDEF gets by drawing the item and then applying the 50% grey pattern in
 * patBic. Nothing here consulted the enable flags at all, so Print and
 * Sharing... - disabled on every pass through Finder_AdjustMenus - were drawn
 * in the same solid black as the items you can actually pick.
 */
static void DimMenuRow(short left, short top, short right, short bottom,
                       uint32_t background) {
    if (!framebuffer) return;

    uint32_t *fb = (uint32_t*)framebuffer;
    int pitch = fb_pitch / 4;

    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > (int)fb_width) right = fb_width;
    if (bottom > (int)fb_height) bottom = fb_height;

    for (int y = top; y < bottom; y++) {
        for (int x = left; x < right; x++) {
            if (((x + y) & 1) == 0) continue;
            fb[y * pitch + x] = background;
        }
    }
}


/*
 * The command ("cloverleaf") symbol shown beside command-key equivalents.
 *
 * Chicago carries this at character 0x11, but the strike extracted into this
 * tree only covers ASCII 32-126 and FM_DrawChicagoCharInternal rejects
 * ch < 32, so the character drew as nothing and menus showed a bare "N" where
 * System 7 shows the symbol followed by N. Rather than fabricate font data,
 * the glyph is drawn geometrically - the standard looped square (U+2318): a
 * 5x5 centre square with a loop wrapped around each corner.
 */
#define kCmdGlyphWidth  11
#define kCmdGlyphHeight 11

static const uint16_t kCommandGlyph[kCmdGlyphHeight] = {
    0x306,  /* .##.....##. */
    0x489,  /* #..#...#..# */
    0x489,  /* #..#...#..# */
    0x3FE,  /* .#########. */
    0x088,  /* ...#...#... */
    0x088,  /* ...#...#... */
    0x088,  /* ...#...#... */
    0x3FE,  /* .#########. */
    0x489,  /* #..#...#..# */
    0x489,  /* #..#...#..# */
    0x306,  /* .##.....##. */
};

/*
 * The check mark shown against a chosen item - the View menu's current view,
 * for instance. Chicago carries it at character 18, which is outside the ASCII
 * strike extracted into this tree, so it is drawn geometrically for the same
 * reason as the command symbol above.
 */
/* System 7 reserves a column on the left of every menu for the item mark, so
 * text starts clear of it and a check does not collide with the name. */
#define kMenuMarkColumn 16
#define kLabelSwatchW   18         /* the Label menu's colour swatches */
#define kLabelSwatchGap  6

/* Items 3..9 of the Label menu (ID 132) are labels 1..7, each with a colour swatch before its name. */
static short LabelMenuIndent(MenuHandle m, short item) {
    { short ic = 0; GetItemIcon(m, item, &ic); if (ic & 0x4000) return 20; }      /* an Apple menu item: its small icon and a gap */
    return (m && m == GetMenuHandle(132) && item >= 3 && item <= 9) ? (short)(kLabelSwatchW + kLabelSwatchGap) : 0;
}

#define kCheckGlyphWidth  9
#define kCheckGlyphHeight 9

static const uint16_t kCheckGlyph[kCheckGlyphHeight] = {
    0x001,  /* ........# */
    0x003,  /* .......## */
    0x006,  /* ......##. */
    0x00C,  /* .....##.. */
    0x098,  /* #..##.... */
    0x0F0,  /* .####.... */
    0x060,  /* ..##..... */
    0x040,  /* ...#..... */
    0x000,  /* ......... */
};

static void DrawCheckGlyph(short x, short y, uint32_t color) {
    for (short row = 0; row < kCheckGlyphHeight; row++) {
        uint16_t bits = kCheckGlyph[row];
        for (short col = 0; col < kCheckGlyphWidth; col++) {
            if (bits & (1 << (kCheckGlyphWidth - 1 - col))) {
                DrawMenuRect(x + col, y + row, x + col + 1, y + row + 1, color);
            }
        }
    }
}

static void DrawCommandGlyph(short x, short y, uint32_t color) {
    for (short row = 0; row < kCmdGlyphHeight; row++) {
        uint16_t bits = kCommandGlyph[row];
        for (short col = 0; col < kCmdGlyphWidth; col++) {
            if (bits & (1 << (kCmdGlyphWidth - 1 - col))) {
                DrawMenuRect(x + col, y + row, x + col + 1, y + row + 1, color);
            }
        }
    }
}

/* Draw text */
static void DrawMenuItemText(const char* text, short x, short y) {
    MoveTo(x, y);
    short len = 0;
    while (text[len] != 0) len++;
    if (len > 0) {
        GrafPtr keep; GetPort(&keep);
        Style oldFace = keep ? keep->txFace : 0;
        TextFace(bold);   /* menu items are Unifont bold */
        DrawText(text, 0, len);
        TextFace(oldFace);
    }

    MENU_LOG_TRACE("Drawing menu item: %s at (%d,%d)\n", text, x, y);
}

/* --- Get actual menu items from menu handle --- */
static void GetItemText(MenuHandle theMenu, short index, char* text) {
    if (!theMenu || !text) {
        text[0] = 0;
        return;
    }

    /* Get item text from actual menu structure */
    Str255 itemString;
    GetMenuItemText(theMenu, index, itemString);

    /* Convert Pascal string to C string */
    short len = itemString[0];
    if (len > 63) len = 63;  /* Limit to buffer size */
    for (short i = 0; i < len; i++) {
        text[i] = itemString[i + 1];
    }
    text[len] = 0;
}

/*
 * CalcMenuWidth - size a menu to its widest item, as System 7 does.
 *
 * The widths used to be hardcoded per menu ID (120, or 150 for the Apple menu),
 * which left no room for the command-key column: once command keys were drawn,
 * "Close Window" ran straight into its own glyph. Measuring the items also means
 * a translated menu sizes itself instead of being clipped to an English width.
 */
static short CalcMenuWidth(MenuHandle theMenu, short itemCount) {
    short widest = 0;
    GrafPtr keepPort; GetPort(&keepPort);
    Style keepFace = keepPort ? keepPort->txFace : 0;
    TextFace(bold);   /* measured in the face they are drawn in */

    for (short i = 1; i <= itemCount; i++) {
        char itemText[64];
        short w = 0;
        short cmdChar = 0;
        short subID = 0;

        if (CheckMenuItemSeparator(theMenu, i)) continue;

        GetItemText(theMenu, i, itemText);
        for (short c = 0; itemText[c]; c++) {
            w += CharWidth((short)(unsigned char)itemText[c]);
        }
        w += LabelMenuIndent(theMenu, i);

        GetItemSubmenu(theMenu, i, &subID);
        GetItemCmd(theMenu, i, &cmdChar);
        if (subID != 0) {
            w += 20;                                     /* triangle column */
        } else if (cmdChar != 0) {
            w += kCmdGlyphWidth + 4 + CharWidth('W') + 8;
        }

        if (w > widest) widest = w;
    }

    TextFace(keepFace);
    widest += kMenuMarkColumn + 12;   /* mark column, plus right margin */
    if (widest < 100) widest = 100;
    return widest;
}

/*
 * DrawMenuItemRow - draw one menu item, normal or highlighted.
 *
 * Shared by the initial menu draw and by highlight tracking. Tracking used to
 * redraw only the item's text, so moving the mouse across "New Folder <cmd>N"
 * erased its command key and left the row half drawn; going through one routine
 * means whatever an item is made of gets restored.
 */
static void DrawMenuItemRowContents(MenuHandle theMenu, short i, short left, short itemTop,
                                    short menuWidth, short lineHeight, Boolean highlighted) {
    char itemText[64];
    short cmdChar = 0;
    short subID = 0;
    uint32_t ink = highlighted ? 0xFFFFFFFF : 0xFF000000;

    /* A divider is a grey line across the menu, not its text. This renderer
     * previously drew every item as plain text, so the Finder's dividers
     * appeared as a literal "-" (and, before the metacharacter fix, as "(-",
     * which reads on screen as a left arrow). MenuDisplay.c has a full item
     * renderer with dividers, marks and icons, but nothing calls it; this is
     * the live path. */
    if (CheckMenuItemSeparator(theMenu, i)) {
        DrawMenuRect(left + 1, itemTop + lineHeight / 2 - 1,
                     left + menuWidth - 1, itemTop + lineHeight / 2,
                     MENU_RULE_DARK);
        DrawMenuRect(left + 1, itemTop + lineHeight / 2,
                     left + menuWidth - 1, itemTop + lineHeight / 2 + 1,
                     MENU_RULE_LIGHT);
        return;
    }

    GetItemText(theMenu, i, itemText);
    if (itemText[0] == 0) return;

    short indent = LabelMenuIndent(theMenu, i);
    if (indent) {                                    /* the label's colour, framed, before its name */
        short sx = left + kMenuMarkColumn, sy = itemTop + 3;
        DrawMenuRect(sx - 1, sy - 1, sx + kLabelSwatchW + 1, sy + 10, 0xFF000000);
        DrawMenuRect(sx, sy, sx + kLabelSwatchW, sy + 9, FinderLabel_Color(i - 2));
    }
    {   /* an Apple Menu Items entry has its 16 x 16 icon before the name */
        short ic = 0; GetItemIcon(theMenu, i, &ic);
        if (ic & 0x4000) { extern void AppleMenuItems_DrawIcon(short, int, int); AppleMenuItems_DrawIcon(ic, left + kMenuMarkColumn, itemTop); }
    }
    if (highlighted) {
        DrawInvertedText(itemText, left + kMenuMarkColumn + indent, itemTop + 12, true);
    } else {
        DrawMenuItemText(itemText, left + kMenuMarkColumn + indent, itemTop + 12);
    }

    /* Item mark - the View menu checks its current view. CheckItem has always
     * maintained this; nothing drew it. */
    {
        short markChar = 0;
        GetItemMark(theMenu, i, &markChar);
        if (markChar != 0) {
            DrawCheckGlyph(left + 4, itemTop + 4, ink);
        }
    }

    /* A hierarchical item gets a filled right-pointing triangle at the right
     * edge, as the System 7 MDEF draws - not a literal '>'. */
    GetItemSubmenu(theMenu, i, &subID);
    if (subID != 0) {
        short tx = left + menuWidth - 12;
        short cy = itemTop + lineHeight / 2;
        for (short r = 0; r < 9; r++) {
            short d = r - 4;
            if (d < 0) d = -d;
            short w = 5 - d;
            if (w <= 0) continue;
            DrawMenuRect(tx, cy - 4 + r, tx + w, cy - 3 + r, ink);
        }
        return;   /* hierarchical items carry no command key */
    }

    /* Command-key equivalent, right aligned as in System 7 */
    GetItemCmd(theMenu, i, &cmdChar);
    if (cmdChar != 0) {
        char cmdBuf[2];
        cmdBuf[0] = (char)((cmdChar >= 'a' && cmdChar <= 'z')
                           ? cmdChar - 'a' + 'A' : cmdChar);
        cmdBuf[1] = 0;
        DrawCommandGlyph(left + menuWidth - 30, itemTop + 2, ink);
        if (highlighted) {
            DrawInvertedText(cmdBuf, left + menuWidth - 16, itemTop + 12, true);
        } else {
            DrawMenuItemText(cmdBuf, left + menuWidth - 16, itemTop + 12);
        }
    }
}

/*
 * Draw one row, then grey it if the item cannot be chosen. The dimming has to
 * come after everything else the row is made of - text, mark, command key,
 * submenu arrow - so it catches all of them.
 */
static void DrawMenuItemRow(MenuHandle theMenu, short i, short left, short itemTop,
                            short menuWidth, short lineHeight, Boolean highlighted) {
    DrawMenuItemRowContents(theMenu, i, left, itemTop, menuWidth, lineHeight, highlighted);

    if (!CheckMenuItemSeparator(theMenu, i) && !CheckMenuItemEnabled(theMenu, i)) {
        DimMenuRow(left + 1, itemTop, left + menuWidth - 1, itemTop + lineHeight,
                   highlighted ? MENU_HILITE : MENU_FACE);
    }
}

/* The chosen item flashes its highlight off and on three times (about 1/10 s a phase), ending highlighted. */
static void BlinkMenuItem(MenuHandle theMenu, short item, short left, short itemTop, short menuWidth, short lineHeight) {
    extern void SystemTask(void);
    extern UInt32 TickCount(void); extern void EventPumpYield(void);
    if (CheckMenuItemSeparator(theMenu, item) || !CheckMenuItemEnabled(theMenu, item)) return;
    GrafPtr savePort; GetPort(&savePort);
    if (qd.thePort) QD_SetScreenPort();
    for (int n = 0; n < 6; n++) {
        Boolean on = (n & 1) != 0;              /* off, on, off, on, off, on */
        DrawHighlightRect(left + 2, itemTop, left + menuWidth - 2, itemTop + lineHeight - 1, on);
        DrawMenuItemRow(theMenu, item, left, itemTop, menuWidth, lineHeight, on);
        UInt32 t0 = TickCount();
        while (TickCount() - t0 < 6) { SystemTask(); EventPumpYield(); }
    }
    SetPort(savePort);
}

/* Draw dropdown menu */
static void DrawMenuOld(MenuHandle theMenu, short left, short top, short itemCount, short menuWidth, short lineHeight) {
    /* Save current port and ensure we're in screen port for menu drawing */
    GrafPtr savePort;
    GetPort(&savePort);
    if (qd.thePort) {
        QD_SetScreenPort();  /* menus use global coordinates */
    }

    /* Drop shadow first (right and bottom edges), then the face over it */
    {
        short bottom = top + itemCount * lineHeight + 4;
        DrawMenuRect(left + menuWidth, top + kMenuShadow, left + menuWidth + kMenuShadow, bottom + kMenuShadow, MENU_SHADOW);
        DrawMenuRect(left + kMenuShadow, bottom, left + menuWidth, bottom + kMenuShadow, MENU_SHADOW);
    }

    /* Face */
    DrawMenuRect(left, top, left + menuWidth, top + itemCount * lineHeight + 4, MENU_FACE);
    volatile int stack_align = 0;  /* Fix stack alignment issue */
    stack_align++;  /* Prevent compiler optimization */

    /* Draw border */
    DrawMenuRect(left, top, left + menuWidth, top + 1, 0xFF000000);
    DrawMenuRect(left, top + itemCount * lineHeight + 3, left + menuWidth, top + itemCount * lineHeight + 4, 0xFF000000);
    DrawMenuRect(left, top, left + 1, top + itemCount * lineHeight + 4, 0xFF000000);
    DrawMenuRect(left + menuWidth - 1, top, left + menuWidth, top + itemCount * lineHeight + 4, 0xFF000000);

    /* Items - clamp iteration to prevent runaway loops */
    short maxItems = itemCount > 64 ? 64 : itemCount;
    for (short i = 1; i <= maxItems; i++) {
        DrawMenuItemRow(theMenu, i, left, top + 2 + (i - 1) * lineHeight,
                        menuWidth, lineHeight, false);
    }

    /* Restore original port */
    if (savePort) SetPort(savePort);
}

/* Begin tracking a menu - draws it and sets up state */
long BeginTrackMenu(short menuID, Point *startPt) {
    serial_puts("BeginTrackMenu: ENTER\n");

    /* Prevent re-entry */
    if (g_menuTrackState.isTracking) {
        serial_puts("BeginTrackMenu: Already tracking, aborting to prevent re-entry\n");
        return 0;
    }

    if (!framebuffer) {
        serial_puts("BeginTrackMenu: ERROR - No framebuffer!\n");
        return 0;
    }

    /* Save current port and ensure we draw in screen port */
    GrafPtr savePort;
    GetPort(&savePort);
    if (qd.thePort) {
        QD_SetScreenPort();  /* menus use global coordinates */
    }

    /* Get the actual menu handle for this menu ID */
    MenuHandle theMenu = GetMenuHandle(menuID);
    if (!theMenu) {
        MENU_LOG_TRACE("BeginTrackMenu: Menu %d not found\n", menuID);
        if (savePort) SetPort(savePort);
        return 0;
    }

    /* Get actual item count from menu */
    short itemCount = CountMenuItems(theMenu);
    if (itemCount == 0) itemCount = 5;  /* Fallback */

    short left = startPt->h;
    short top = 20;       /* below menubar */
    short menuWidth = CalcMenuWidth(theMenu, itemCount);
    short lineHeight = 16;
    if (left + menuWidth + kMenuShadow > (int)fb_width) left = (short)((int)fb_width - menuWidth - kMenuShadow);   /* right-end menus open leftwards */

    /* Save menu tracking state */
    g_menuTrackState.isTracking = true;
    g_menuTrackState.activeMenu = theMenu;
    g_menuTrackState.menuID = menuID;
    g_menuTrackState.menuLeft = left;
    g_menuTrackState.menuTop = top;
    g_menuTrackState.menuWidth = menuWidth;
    /* Use SInt32 to prevent overflow in height calculation */
    SInt32 calcHeight = (SInt32)itemCount * (SInt32)lineHeight + 4;
    if (calcHeight > 32767) calcHeight = 32767;  /* Clamp to max short */
    g_menuTrackState.menuHeight = (short)calcHeight;
    g_menuTrackState.itemCount = itemCount;
    g_menuTrackState.highlightedItem = 0;
    g_menuTrackState.lineHeight = lineHeight;
    MENU_LOG_TRACE("BeginTrackMenu: Initial highlightedItem = %d\n", g_menuTrackState.highlightedItem);

    /* Store the menu title position, taken from what the menu bar actually
     * measured rather than a table of guesses. The estimates that used to live
     * here - Apple 0/30, File 30/32, Edit 62/32, View 94/36, Label 130/40,
     * Special 170/50 - did not match the real layout at all: Special sits at
     * 247..305. They were also fixed English widths. */
    short titleX = 0;
    short titleW = 30;
    {
        extern Boolean GetMenuTitleRectByID(short menuID, Rect* outRect);
        Rect tr;
        if (GetMenuTitleRectByID(menuID, &tr)) {
            titleX = tr.left;
            titleW = tr.right - tr.left;
        }
    }

    g_menuTrackState.titleLeft = titleX;
    g_menuTrackState.titleWidth = titleW;

    serial_puts("BeginTrackMenu: About to call DrawMenuBarWithHighlight\n");
    /* Redraw the menu bar with the active menu highlighted */
    DrawMenuBarWithHighlight(menuID);
    serial_puts("BeginTrackMenu: Returned from DrawMenuBarWithHighlight\n");

    serial_puts("BeginTrackMenu: About to call DrawMenuOld\n");
    /* Draw the menu dropdown */
    DrawMenuOld(theMenu, left, top, itemCount, menuWidth, lineHeight);
    serial_puts("BeginTrackMenu: Dropdown drawn, tracking started\n");

    /* Restore original port */
    if (savePort) SetPort(savePort);

    /* Return 0 - actual selection will come from event handling */
    return 0;
}

/* Draw inverted text directly to framebuffer */
/*
 * Draw menu-bar title text, white on the selection or black off it.
 *
 * This used to blit Chicago glyphs itself and advance by each glyph's `advance`
 * field. That table is wrong (an "e" advances 5 pixels, an "l" 8), so a selected
 * "Help" drew its "l" over its "e" and "File" came out letter-spaced - while the
 * same title unselected, drawn through the Font Manager, was fine. Drawing both
 * the same way also keeps the selected title exactly as wide as the unselected one.
 */
static void DrawInvertedText(const char* text, short x, short y, Boolean inverted) {
    extern void QD_SetScreenPort(void);
    if (!text) return;

    GrafPtr keep;
    GetPort(&keep);
    QD_SetScreenPort();

    Str255 p;
    c2pstrcpy(p, text);
    Style oldFace = qd.thePort ? qd.thePort->txFace : 0;
    TextFont(chicagoFont);
    TextSize(12);
    TextFace(bold);
    ForeColor(inverted ? whiteColor : blackColor);
    MoveTo(x, y);
    DrawString(p);
    ForeColor(blackColor);
    TextFace(oldFace);

    SetPort(keep);
}

/* Draw rectangle with specified color */
static void DrawHighlightRect(short left, short top, short right, short bottom, Boolean highlight) {
    extern void* framebuffer;
    extern uint32_t fb_width;
    extern uint32_t fb_height;
    extern uint32_t fb_pitch;

    if (!framebuffer) return;

    uint32_t* fb = (uint32_t*)framebuffer;
    uint32_t color = highlight ? MENU_HILITE : MENU_FACE; /* purple for the selection, the menu face to clear */

    /* Fill rectangle */
    for (int y = top; y < bottom && y < fb_height; y++) {
        if (y < 0) continue;
        for (int x = left; x < right && x < fb_width; x++) {
            if (x < 0) continue;
            fb[y * (fb_pitch / 4) + x] = Appearance_IsMonochrome() ? Appearance_MonoPixel(color, x, y) : color;
        }
    }
}

/* Handle mouse movement while tracking menu */
void UpdateMenuTrackingNew(Point mousePt) {
    static int updateCount = 0;
    updateCount++;

    /* Only print debug every 10 calls to avoid overflow */
    if (updateCount % 10 == 0) {
        MENU_LOG_TRACE("UpdateMenu: call #%d, mouse at (%d,%d)\n",
                      updateCount, mousePt.h, mousePt.v);
    }

    if (!g_menuTrackState.isTracking) return;

    /* Validate tracking state to prevent crashes */
    if (!g_menuTrackState.activeMenu) {
        serial_puts("UpdateMenuTracking: activeMenu is NULL, aborting\n");
        return;
    }
    if (g_menuTrackState.itemCount <= 0) {
        serial_puts("UpdateMenuTracking: itemCount is 0, aborting\n");
        return;
    }

    short left = g_menuTrackState.menuLeft;
    short top = g_menuTrackState.menuTop;
    short menuWidth = g_menuTrackState.menuWidth;
    short lineHeight = g_menuTrackState.lineHeight;
    short itemCount = g_menuTrackState.itemCount;
    MenuHandle theMenu = g_menuTrackState.activeMenu;

    /* Check if mouse is over a menu item - account for 2px top padding */
    short newHighlight = 0;
    short itemsTop = top + 2;  /* Menu items start 2 pixels below menu top */

    /* First check if mouse is horizontally within menu */
    if (mousePt.h >= left && mousePt.h < left + menuWidth) {
        /* Check each item's position to find which one the mouse is over */
        for (short i = 1; i <= itemCount; i++) {
            short itemTop = itemsTop + (i - 1) * lineHeight;
            short itemBottom = itemTop + lineHeight;

            /* Check if mouse is vertically within this item */
            if (mousePt.v >= itemTop && mousePt.v < itemBottom) {
                /* Dividers and disabled items never highlight in System 7.
                 * Testing only for non-empty text let dividers highlight,
                 * since a divider's text is "-". */
                char itemText[64];
                GetItemText(theMenu, i, itemText);
                if (itemText[0] != 0 &&
                    !CheckMenuItemSeparator(theMenu, i) &&
                    CheckMenuItemEnabled(theMenu, i)) {
                    newHighlight = i;
                    MENU_LOG_TRACE("UpdateMenu: Mouse at (%d,%d) is over item %d\n",
                                 mousePt.h, mousePt.v, i);
                }
                break;  /* Found the item, stop searching */
            }
        }
    }

    /* Update highlight if changed */
    if (newHighlight != g_menuTrackState.highlightedItem) {
        extern void CursorLift(void); extern void CursorDrop(void);
        CursorLift();                                /* redrawing rows under a drawn pointer leaves afterimages */
        MENU_LOG_TRACE("UpdateMenu: Highlight change from %d to %d\n",
                      g_menuTrackState.highlightedItem, newHighlight);

        /* Clear old highlight and redraw text */
        if (g_menuTrackState.highlightedItem > 0) {
            short oldTop = top + 2 + (g_menuTrackState.highlightedItem - 1) * lineHeight;
            MENU_LOG_TRACE("UpdateMenu: Clearing old highlight at y=%d\n", oldTop);

            /* Draw white background to clear the highlight */
            DrawHighlightRect(left + 2, oldTop, left + menuWidth - 2, oldTop + lineHeight - 1, false);

            /* Restore the whole row, not just its text */
            DrawMenuItemRow(theMenu, g_menuTrackState.highlightedItem,
                            left, oldTop, menuWidth, lineHeight, false);
        }

        /* Draw new highlight and text */
        if (newHighlight > 0) {
            short itemTop = top + 2 + (newHighlight - 1) * lineHeight;
            MENU_LOG_TRACE("UpdateMenu: Drawing new highlight at y=%d for item %d\n", itemTop, newHighlight);

            /* Draw black background for highlight */
            DrawHighlightRect(left + 2, itemTop, left + menuWidth - 2, itemTop + lineHeight - 1, true);

            /* Redraw the whole row in white on black */
            DrawMenuItemRow(theMenu, newHighlight, left, itemTop,
                            menuWidth, lineHeight, true);
        }

        g_menuTrackState.highlightedItem = newHighlight;
        CursorDrop();
    }
}

/* End menu tracking and return selection */
long EndMenuTrackingNew(void) {
    extern void serial_printf(const char* fmt, ...);
    serial_printf("*** EndMenuTrackingNew: CALLED\n");
    serial_printf("***   isTracking=%d\n", g_menuTrackState.isTracking);
    serial_printf("***   menuID=%d\n", g_menuTrackState.menuID);
    serial_printf("***   highlightedItem=%d\n", g_menuTrackState.highlightedItem);

    if (!g_menuTrackState.isTracking) {
        serial_printf("***   Returning 0 (not tracking)\n");
        return 0;
    }

    long result = 0;
    if (g_menuTrackState.highlightedItem > 0) {
        /* Pack menuID in high word, item in low word */
        result = ((long)g_menuTrackState.menuID << 16) | g_menuTrackState.highlightedItem;
        serial_printf("***   Returning menuChoice=0x%lx (menu=%d, item=%d)\n",
                     result, g_menuTrackState.menuID, g_menuTrackState.highlightedItem);
        MENU_LOG_TRACE("EndMenuTracking: Selected item %d from menu %d\n",
                     g_menuTrackState.highlightedItem, g_menuTrackState.menuID);
    } else {
        serial_printf("***   Returning 0 (no item highlighted)\n");
    }

    /* Clear tracking state */
    g_menuTrackState.isTracking = false;
    g_menuTrackState.activeMenu = NULL;
    g_menuTrackState.highlightedItem = 0;
    g_menuTrackState.menuID = 0;

    /* Save current port and set screen port for redrawing */
    GrafPtr savePort;
    GetPort(&savePort);
    if (qd.thePort) {
        QD_SetScreenPort();
    }

    /* Redraw everything cleanly */
    DrawMenuBar();      /* This redraws menu bar without highlight */
    DrawDesktop();
    DrawVolumeIcon();

    /* Restore original port */
    if (savePort) SetPort(savePort);

    return result;
}

/* Check if we're currently tracking a menu */
Boolean IsMenuTrackingNew(void) {
    return g_menuTrackState.isTracking;
}

/* A contextual (pop-up) menu opens where it is asked to rather than under the menu bar: TrackPopupMenuAt sets this for one call. */
static short g_trackTop = -1;

/* TrackMenu - Full implementation with mouse tracking loop */
__attribute__((optimize("O0")))
long TrackMenu(short menuID, Point *startPt) {
    /* NULL check to prevent crash */
    if (!startPt) {
        return 0;
    }

    /* Declare all variables at function start */
    GrafPtr savePort;
    Rect menuRect;
    Handle savedBits;
    Point mousePt;
    long result = 0;

    /* External functions for event pumping */
    extern void SystemTask(void);
    extern void EventPumpYield(void);

    /* Save current port */
    GetPort(&savePort);
    QD_SetScreenPort();
    serial_puts("TrackMenu: SetPort done\n");

    /* Get the menu */
    MenuHandle theMenu = GetMenuHandle(menuID);
    serial_puts("TrackMenu: GetMenuHandle returned\n");
    if (!theMenu) {
        if (savePort) SetPort(savePort);
        // s_inTrackMenu cleared
        return 0;
    }

    /* Test if theMenu pointer is safe to dereference */
    unsigned long menuPtr = (unsigned long)theMenu;
    /* A menu handle can live in the heap (low memory) or, now that the kernel and ROM run in the higher half,
     * at a 0xFFFFFFFF8... address: only the null page is refused. */
    if (menuPtr < 0x1000) {
        serial_puts("TrackMenu: Menu handle looks invalid (bad address range)\n");
        if (savePort) SetPort(savePort);
        // s_inTrackMenu cleared
        return 0;
    }
    serial_puts("TrackMenu: Menu handle address looks reasonable\n");

    /* Calculate menu geometry */
    short itemCount = CountMenuItems(theMenu);
    serial_puts("TrackMenu: CountMenuItems returned\n");
    if (itemCount == 0) {
        itemCount = 5;
    } else {
    }


    /* Validate geometry to prevent zero/negative sizes */
    if (itemCount <= 0) {
        serial_puts("TrackMenu: Invalid itemCount, using default\n");
        itemCount = 5;
    }


    short menuWidth = CalcMenuWidth(theMenu, itemCount);

    if (menuWidth <= 0) {
        serial_puts("TrackMenu: Invalid menuWidth, using default\n");
        menuWidth = 120;
    }


    short lineHeight = 16;
    if (lineHeight <= 0) {
        serial_puts("TrackMenu: Invalid lineHeight, using default\n");
        lineHeight = 16;
    }

    /* Use SInt32 to prevent overflow in height calculation */
    SInt32 calcHeight = (SInt32)itemCount * (SInt32)lineHeight + 4;
    if (calcHeight > 32767) calcHeight = 32767;  /* Clamp to max short */
    short menuHeight = (short)calcHeight;

    /* Get coordinates from startPt (already validated non-NULL earlier) */
    short left = startPt->h;
    short top = g_trackTop >= 0 ? g_trackTop : 20;
    Boolean popped = g_trackTop >= 0;
    g_trackTop = -1;
    if (popped && top + menuHeight + kMenuShadow > (int)fb_height) top = (short)((int)fb_height - menuHeight - kMenuShadow);   /* near the bottom edge it opens upward from the edge */
    if (left + menuWidth + kMenuShadow > (int)fb_width) left = (short)((int)fb_width - menuWidth - kMenuShadow);   /* right-end menus open leftwards */

    /* Calculate menu rectangle */
    menuRect.left = left;
    menuRect.top = top;
    menuRect.right = left + menuWidth + kMenuShadow;     /* the saved area includes the shadow, */
    menuRect.bottom = top + menuHeight + kMenuShadow;    /* so closing the menu restores it too */

    /* Clip to screen bounds to prevent out-of-bounds save/restore */
    #define SCREEN_WIDTH ((int)fb_width)
    #define SCREEN_HEIGHT ((int)fb_height)
    if (menuRect.left < 0) menuRect.left = 0;
    if (menuRect.top < 0) menuRect.top = 0;
    if (menuRect.right > SCREEN_WIDTH) menuRect.right = SCREEN_WIDTH;
    if (menuRect.bottom > SCREEN_HEIGHT) menuRect.bottom = SCREEN_HEIGHT;

    /* Validate rect is non-empty after clipping */
    if (menuRect.right <= menuRect.left || menuRect.bottom <= menuRect.top) {
        serial_puts("TrackMenu: Invalid rect after clipping, aborting\n");
        if (savePort) SetPort(savePort);
        // s_inTrackMenu cleared
        return 0;
    }

    extern Handle SaveMenuBits(const Rect *menuRect);
    extern OSErr RestoreMenuBits(Handle bitsHandle);
    extern OSErr DiscardMenuBits(Handle bitsHandle);

    extern void CursorLift(void); extern void CursorDrop(void);
    CursorLift();                                    /* the pointer off the screen: the saved bits must not hold a picture of it */
    savedBits = SaveMenuBits(&menuRect);
    serial_puts("TrackMenu: SaveMenuBits returned\n");
    if (savedBits) {
    }

    /* Set up tracking state */
    g_menuTrackState.isTracking = true;
    g_menuTrackState.activeMenu = theMenu;
    g_menuTrackState.menuID = menuID;
    g_menuTrackState.menuLeft = left;
    g_menuTrackState.menuTop = top;
    g_menuTrackState.menuWidth = menuWidth;
    g_menuTrackState.menuHeight = menuHeight;
    g_menuTrackState.itemCount = itemCount;
    g_menuTrackState.highlightedItem = 0;
    g_menuTrackState.lineHeight = lineHeight;

    /* Draw the menu bar with the active menu highlighted */
    if (!popped) DrawMenuBarWithHighlight(menuID);
    serial_puts("TrackMenu: Menu bar highlight drawn\n");

    /* Draw the menu dropdown */
    DrawMenuOld(theMenu, left, top, itemCount, menuWidth, lineHeight);
    serial_puts("TrackMenu: DrawMenuOld returned\n");
    serial_puts("TrackMenu: Menu drawn, entering tracking loop\n");
    { extern void CursorManager_ForceVisible(void); CursorManager_ForceVisible(); }   /* menu drawn: the pointer is visible for the whole track (lifted again around each highlight redraw) */

    /* Persistent menu tracking - menu stays open until user makes a selection or clicks outside */
    /* ADD SAFETY TIMEOUT: Prevent infinite tracking loop */
    Boolean tracking = true;
    Boolean tearOff = false;       /* the Application menu, dragged past its bottom edge: it comes away as a palette */
    Boolean buttonWasReleased = false;
    Boolean secondPress = false;   /* a press after the menu was armed; it commits when released */
    int updateCount = 0;
    int buttonCheckCount = 0;

    /* Safety stop measured in ticks (1/60 s), not iterations.
     *
     * This loop is not paced: its body is SystemTask() plus an input pump that
     * returns immediately once the controller buffer is drained, so it runs
     * hundreds of thousands of times a second. A 1,000,000-iteration cap that
     * was meant to let "the menu stay open longer" actually expired after a
     * couple of seconds of real time - and on a faster machine, sooner - which
     * closed open menus out from under the user. Two minutes of wall time is a
     * genuine runaway; a fast loop is not. */
    extern UInt32 TickCount(void);
    const UInt32 MAX_TRACKING_TICKS = 60 * 120;  /* 2 minutes */
    const UInt32 trackStartTick = TickCount();
    UInt32 releaseStartTick = 0;  /* 0 = button not currently released */

    serial_puts("TrackMenu: Starting persistent menu tracking\n");

    /* Track menu - menu stays open even after button is released */
    while (tracking && (TickCount() - trackStartTick) < MAX_TRACKING_TICKS) {
        /* Pump events for responsive UI */
        SystemTask();          /* House-keeping tasks */
        EventPumpYield();      /* Platform's input pump */

        /* Increment update counter */
        updateCount++;

        /* Draw cursor (menu tracking has its own event loop that bypasses main loop) */
        extern void UpdateCursorDisplay(void);
        UpdateCursorDisplay();

        /* Get current mouse position */
        GetMouse(&mousePt);

        /* Update menu highlighting based on mouse position */
        UpdateMenuTrackingNew(mousePt);

        extern uint8_t GetMouseButtons(void);
        if (menuID == (short)0xBF97 && (GetMouseButtons() & 1) && mousePt.v > top + menuHeight + 6) { tearOff = true; result = 0; break; }

        /* Check button state.
         *
         * This used to declare `extern volatile uint8_t g_mouseState` and test
         * bit 0 of it. g_mouseState is not a byte - it is a struct in
         * Platform/x86_64/ps2.c whose first member is `int16_t x`, the cursor's
         * horizontal position. The mismatched extern is invisible to the
         * compiler (separate translation units) and to the linker, so this read
         * was fetching the low byte of the cursor X coordinate and testing its
         * least-significant bit. "Is the button down" was really "is the cursor
         * on an odd X pixel": menu selection either never fired or fired at
         * random depending on where the pointer happened to sit.
         *
         * GetMouseButtons() is the accessor ps2.c exports for exactly this. */
        buttonCheckCount++;
        extern uint8_t GetMouseButtons(void);
        Boolean buttonState = (GetMouseButtons() & 0x01) != 0;

        /* Debug output removed - was causing x86 build failure */

        /* Arm the menu for selection only once the button has been steadily up
         * for a short window AND the menu has been open a moment.
         *
         * The menu is opened by a click, so the very release that ends that
         * click arrives immediately afterwards. Arming on the first sample that
         * reads "up" meant the opening click's own release armed the menu, and
         * any bounce in the same physical gesture then read as the selecting
         * click - the menu appeared and vanished in one motion. That is the
         * normal case for a laptop touchpad, where a tap is a press and release
         * a few milliseconds apart, and where tap emulation is prone to
         * chattering around the transition.
         *
         * Both gates are in ticks, so they describe real time rather than however
         * fast this loop happens to spin. */
        const UInt32 MENU_ARM_TICKS     = 12; /* ~200ms open before selectable */
        const UInt32 RELEASE_DEBOUNCE   = 2;  /* ~33ms of steady release */

        /* Is the pointer over one of this menu's items right now? */
        Boolean overItem = false;
        {
            short itemsTop = top + 2;
            if (mousePt.h >= left && mousePt.h < left + menuWidth &&
                mousePt.v >= itemsTop &&
                mousePt.v < itemsTop + itemCount * lineHeight) {
                overItem = true;
            }
        }

        Boolean commitSelection = false;

        if (!buttonState) {
            if (releaseStartTick == 0) {
                releaseStartTick = TickCount();
                if (releaseStartTick == 0) releaseStartTick = 1;  /* 0 means "not released" */
            }
            if (!buttonWasReleased &&
                (TickCount() - releaseStartTick) >= RELEASE_DEBOUNCE &&
                (TickCount() - trackStartTick) >= MENU_ARM_TICKS) {

                /* System 7 accepts either gesture. Pressing the title,
                 * dragging down and releasing over an item chooses it; this
                 * only handled the other one - click to open, click again to
                 * choose - so a press-drag-release selected nothing and left
                 * the menu standing open. A release anywhere but over an item
                 * still arms the menu for that second click. */
                if (overItem) {
                    commitSelection = true;
                    serial_puts("TrackMenu: Released over an item\n");
                } else {
                    buttonWasReleased = true;
                    serial_puts("TrackMenu: Button released, menu armed for selection\n");
                }
            } else if (secondPress && (TickCount() - releaseStartTick) >= RELEASE_DEBOUNCE) {
                /* The press that started after the menu was armed has ended: that is
                 * the choice. Judging it at the press closed the menu the instant a
                 * drag began anywhere but over an item. */
                commitSelection = true;
                secondPress = false;
                serial_puts("TrackMenu: Second press released\n");
            }
        } else {
            releaseStartTick = 0;  /* button down again - restart release timing */
        }

        /* After the menu is armed, the next press makes the selection. */
        if (buttonWasReleased && buttonState && !secondPress) {
            serial_puts("TrackMenu: Second press started (choice is made on release)\n");
            secondPress = true;
        }

        if (commitSelection) {
            Point clickPt = mousePt;  /* Capture the indicated position */

            /* Check if click is within the menu bounds */
            if (clickPt.h >= left && clickPt.h < left + menuWidth) {
                short itemsTop = top + 2;
                if (clickPt.v >= itemsTop && clickPt.v < itemsTop + itemCount * lineHeight) {
                    /* Click was within menu - find which item was clicked */
                    /* Re-scan items to find which one the click was on */
                    short clickedItem = 0;
                    for (short i = 1; i <= itemCount; i++) {
                        short itemTop = itemsTop + (i - 1) * lineHeight;
                        short itemBottom = itemTop + lineHeight;
                        if (clickPt.v >= itemTop && clickPt.v < itemBottom) {
                            char itemText[64];
                            GetItemText(theMenu, i, itemText);
                            if (itemText[0] != 0) {  /* Skip empty items */
                                clickedItem = i;
                            }
                            break;
                        }
                    }

                    if (clickedItem > 0) {
                        /* Check if this item has a submenu */
                        short submenuID = 0;
                        GetItemSubmenu(theMenu, clickedItem, &submenuID);

                        char itemText[64];
                        GetItemText(theMenu, clickedItem, itemText);

                        char debugBuf[128];
                        snprintf(debugBuf, sizeof(debugBuf),
                                "[TM] Item %d (%s) submenuID=%d\n",
                                clickedItem, itemText, submenuID);
                        serial_puts(debugBuf);

                        if (submenuID != 0) {
                            /* This item has a submenu - open it instead of returning */
                            MENU_LOG_TRACE("TrackMenu: Item %d has submenu %d, opening it\n", clickedItem, submenuID);

                            /* Calculate submenu position to the right of current menu */
                            Point submenuPt;
                            submenuPt.h = left + menuWidth;  /* Open to the right */
                            submenuPt.v = top + 2 + (clickedItem - 1) * lineHeight;  /* Align with item */

                            /* Track the submenu - it will return the final selection */
                            result = TrackMenu(submenuID, &submenuPt);
                        } else {
                            /* No submenu - this is the final selection */
                            result = ((long)menuID << 16) | clickedItem;
                            MENU_LOG_TRACE("TrackMenu: Item %d selected by click\n", clickedItem);

                            /* The chosen item blinks its highlight three times before the command runs */
                            BlinkMenuItem(theMenu, clickedItem, left, top + 2 + (clickedItem - 1) * lineHeight, menuWidth, lineHeight);
                        }
                    }
                    tracking = false;
                    break;
                }
            }

            /* Click was outside menu - cancel and close */
            MENU_LOG_TRACE("TrackMenu: Click outside menu at (%d,%d), cancelling\n", clickPt.h, clickPt.v);
            result = 0;
            tracking = false;
            break;
        }

        /* Small delay to prevent CPU hogging */
        {
            volatile int i;
            for (i = 0; i < 100; i++);
        }

        /* Debug output every 100 updates to avoid spam */
        if (updateCount % 100 == 0) {
            MENU_LOG_TRACE("TrackMenu: Still tracking, update %d, menu open=%d\n", updateCount, buttonWasReleased);
        }
    }

    if ((TickCount() - trackStartTick) >= MAX_TRACKING_TICKS) {
        MENU_LOG_WARN("TrackMenu: Tracking timeout after %u ticks (%d updates)\n",
                      (unsigned)(TickCount() - trackStartTick), updateCount);
    }

    serial_puts("TrackMenu: Menu tracking complete\n");

    /* Restore background */
    CursorLift();                                    /* off the screen before the saved bits go back */
    if (savedBits) {
        RestoreMenuBits(savedBits);
        DiscardMenuBits(savedBits);
        serial_puts("TrackMenu: Background restored\n");
    }

    /* Clear tracking state */
    g_menuTrackState.isTracking = false;
    g_menuTrackState.activeMenu = NULL;
    g_menuTrackState.highlightedItem = 0;

    /* Restore port */
    if (savePort) SetPort(savePort);

    /* Invalidate cursor so it gets redrawn (menu operations corrupt cursor background) */
    extern void InvalidateCursor(void);
    CursorDrop();
    InvalidateCursor();

    if (tearOff) {                                   /* the menu is closed; the palette takes the pointer from here */
        extern void DrawMenuBar(void); extern void AppPalette_TearOff(Point where);
        DrawMenuBar();
        AppPalette_TearOff(mousePt);
    }

    /* Clear reentrancy flag before returning */
        // s_inTrackMenu cleared

    return result;
}

/* Draw inverted Apple icon for highlighted Apple menu */
static void DrawInvertedAppleIcon(short x, short y) {
    extern void* framebuffer;
    extern uint32_t fb_width;
    extern uint32_t fb_height;
    extern uint32_t fb_pitch;

    if (!framebuffer) return;

    uint32_t* fb = (uint32_t*)framebuffer;

    /* Simple Apple logo pattern - inverted colors (white on black) */
    static const uint8_t apple[13][11] = {
        {0,0,0,0,0,1,1,0,0,0,0},
        {0,0,0,0,1,1,1,0,0,0,0},
        {0,0,0,0,0,1,0,0,0,0,0},
        {0,0,1,1,1,1,1,1,1,0,0},
        {0,1,1,1,1,1,1,1,1,1,0},
        {1,1,1,1,1,1,1,1,1,1,1},
        {1,1,1,1,1,1,1,1,1,1,1},
        {1,1,1,1,1,1,1,1,1,1,1},
        {1,1,1,1,1,1,1,1,1,1,1},
        {1,1,1,1,1,1,1,1,1,1,1},
        {0,1,1,1,1,1,1,1,1,1,0},
        {0,0,1,1,0,0,0,1,1,0,0},
        {0,0,0,0,0,0,0,0,0,0,0}
    };

    /* Draw the inverted Apple logo (white pixels) */
    for (int row = 0; row < 13; row++) {
        for (int col = 0; col < 11; col++) {
            if (apple[row][col]) {
                int px = x + col;
                int py = y + row;
                if (px >= 0 && px < fb_width && py >= 0 && py < fb_height) {
                    fb[py * (fb_pitch / 4) + px] = 0xFFFFFFFF;  /* White */
                }
            }
        }
    }
}

/* Draw menu bar with a specific menu title highlighted */
void DrawMenuBarWithHighlight(short highlightMenuID) {
    static short lastHighlightMenuID = 0;
    static Boolean menuBarDrawn = false;

    /* Draw menu bar first time, or when clearing highlight */
    if (!menuBarDrawn || (highlightMenuID == 0 && lastHighlightMenuID != 0)) {
        DrawMenuBar();
        menuBarDrawn = true;
        if (highlightMenuID == 0) {
            lastHighlightMenuID = 0;
            return;
        }
    }

    /* If no menu to highlight and nothing was highlighted, do nothing */
    if (highlightMenuID == 0) {
        return;
    }

    /*
     * Use the title rectangle the menu bar actually measured when it drew
     * itself. DrawMenuBar records each one through AddMenuTitle, so it is the
     * only layout that matches what is on screen.
     *
     * This used to recompute the layout here from hardcoded English strings -
     * TextWidth("File",0,4) + 20, TextWidth("Label",0,5) + 20 and so on - which
     * was a third independent copy of the menu bar layout and disagreed with
     * the real one: selecting Special highlighted x=225..290 while the title
     * actually sat at 247..305, so the black box landed across "Label". It also
     * meant a translated build highlighted a region computed from English
     * widths, and drew English text into it.
     */
    extern Boolean GetMenuTitleRectByID(short menuID, Rect* outRect);
    Rect titleRect;
    if (!GetMenuTitleRectByID(highlightMenuID, &titleRect)) {
        return;
    }
    short titleX = titleRect.left;
    short titleW = titleRect.right - titleRect.left;

    /* Draw black background for the title */
    DrawHighlightRect(titleX, 0, titleX + titleW, 19, true);

    if (highlightMenuID == (short)0xBF97) {   /* kApplicationMenuID: icon and name, white on purple */
        extern short MenuAppIcon_Draw(struct GrafPort* port, short left, short top, Boolean highlighted);
        extern void QD_SetScreenPort(void);
        GrafPtr keep;
        GetPort(&keep);
        QD_SetScreenPort();
        MenuAppIcon_Draw(qd.thePort, titleX, 0, true);
        SetPort(keep);
    } else if (highlightMenuID != 128) {
        /* Title text comes from the menu itself, not a hardcoded table */
        MenuHandle theMenu = GetMenuHandle(highlightMenuID);
        if (theMenu) {
            char titleText[64];
            short len = (*(MenuInfo**)theMenu)->menuData[0];
            if (len > 63) len = 63;
            for (short i = 0; i < len; i++) {
                titleText[i] = (char)(*(MenuInfo**)theMenu)->menuData[1 + i];
            }
            titleText[len] = '\0';
            DrawInvertedText(titleText, titleX + 4, 14, true);
        }
    } else {
        /* For Apple menu, draw inverted Apple icon */
        DrawInvertedAppleIcon(8, 2);
    }

    lastHighlightMenuID = highlightMenuID;
}


/* The Contextual Menu Manager's tracker: the menu opens with its top-left corner at the given global point. */
long TrackPopupMenuAt(short menuID, Point* where) { g_trackTop = where->v; return TrackMenu(menuID, where); }
