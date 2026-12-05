/* font_suitcase.c - the window a font suitcase (type FFIL, creator DMOV) opens. */
#include "Finder/font_suitcase.h"
#include "FontManager/OutlineFont.h"
#include "FontManager/FontManager.h"
#include "WindowManager/WindowManager.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "System71StdLib.h"
#include <string.h>

extern QDGlobals qd;
extern void DrawTextUTF8(const char* utf8, short byteCount);

#define MAX_SUITCASES 4
typedef struct { WindowPtr window; short fontID; short face; char name[40]; } Suitcase;
static Suitcase g_cases[MAX_SUITCASES];

static const short kSizes[] = { 9, 12, 14, 18, 24 };
#define kSizeCount ((short)(sizeof kSizes / sizeof kSizes[0]))
static const char kSample[] = "Aa Bb Cc  The quick brown fox 0123 \xC3\xA9\xCE\xA9\xE6\x97\xA5";

/* Family name -> classic font ID. "System" is the bitmap font, ID 0. */
static int lookup_family(const char* name, short* id) {
    if (strcmp(name, "System") == 0) { *id = 0; return 1; }
    for (short i = 0; i < OF_FamilyCount(); i++) {
        const OutlineFamilyInfo* f = OF_FamilyAt(i);
        if (strcmp(f->name, name) == 0) { *id = f->id; return 1; }
    }
    return 0;
}

bool FontSuitcase_FontID(const char* familyName, short* fontID) { return familyName && lookup_family(familyName, fontID); }

static const struct { const char* suffix; short face; } kStyleSuffix[] = {
    { " Bold Italic", 3 }, { " Bold", 1 }, { " Italic", 2 },
};

/* "Liberation Mono Bold" -> family id + face. Plain family names give face 0. */
static int lookup(const char* name, short* id, short* face) {
    *face = 0;
    if (lookup_family(name, id)) return 1;
    size_t n = strlen(name);
    for (unsigned i = 0; i < sizeof kStyleSuffix / sizeof kStyleSuffix[0]; i++) {
        size_t sl = strlen(kStyleSuffix[i].suffix);
        if (n > sl && strcmp(name + n - sl, kStyleSuffix[i].suffix) == 0) {
            char base[40];
            size_t bl = n - sl; if (bl >= sizeof base) bl = sizeof base - 1;
            memcpy(base, name, bl); base[bl] = 0;
            if (lookup_family(base, id)) { *face = kStyleSuffix[i].face; return 1; }
        }
    }
    return 0;
}

int FontSuitcase_ListStyles(short fontID, FontSuitcaseEntry* out, int max) {
    const char* family = NULL;
    if (fontID == 0) family = "System";
    else for (short i = 0; i < OF_FamilyCount(); i++) { const OutlineFamilyInfo* f = OF_FamilyAt(i); if (f->id == fontID) { family = f->name; break; } }
    if (!family || max < 1) return 0;
    unsigned have = fontID == 0 ? 1u : OF_StyleMask(fontID);
    static const char* kSuffix[4] = { "", " Bold", " Italic", " Bold Italic" };
    int n = 0;
    for (int st = 0; st < 4 && n < max; st++) {
        if (!(have & (1u << st))) continue;
        snprintf(out[n].name, sizeof out[n].name, "%s%s", family, kSuffix[st]);
        out[n].styleMask = (unsigned)st;
        n++;
    }
    return n;
}

static Suitcase* find_window(WindowPtr w) {
    for (int i = 0; i < MAX_SUITCASES; i++) if (g_cases[i].window == w) return &g_cases[i];
    return NULL;
}

static short size_for(short fontID, short size) { return fontID == 0 ? 12 : size; }

static void draw(Suitcase* sc) {
    Rect r = sc->window->port.portRect;
    EraseRect(&r);
    TextFont(0); TextSize(12); TextFace(bold);
    MoveTo(10, 18); DrawTextUTF8(sc->name, (short)strlen(sc->name));
    TextFace(0);
    MoveTo(8, 24); LineTo((short)(r.right - 8), 24);
    short y = 24;
    for (short i = 0; i < kSizeCount; i++) {
        short sz = size_for(sc->fontID, kSizes[i]);
        if (sc->fontID == 0 && i > 0) break;           /* the bitmap font has one size */
        TextFont(sc->fontID); TextSize(sz); TextFace(sc->face);
        FMetricRec m; GetFontMetrics(&m);
        y += (short)(m.ascent + 4);
        MoveTo(10, y); DrawTextUTF8(kSample, (short)strlen(kSample));
        y += (short)m.descent;
        /* the size, in the system font, at the right edge */
        char tag[8]; snprintf(tag, sizeof tag, "%d", sz);
        TextFont(0); TextSize(12);
        MoveTo((short)(r.right - 8 - 8 * (short)strlen(tag)), (short)(y - 4)); DrawTextUTF8(tag, (short)strlen(tag));
    }
    TextFont(0); TextSize(12);
}

bool FontSuitcase_Open(const char* familyName) {
    short id, face;
    if (!familyName || !lookup(familyName, &id, &face)) return false;
    for (int i = 0; i < MAX_SUITCASES; i++) {
        if (g_cases[i].window && g_cases[i].fontID == id && g_cases[i].face == face) { SelectWindow(g_cases[i].window); return true; }
    }
    Suitcase* sc = NULL;
    for (int i = 0; i < MAX_SUITCASES; i++) if (!g_cases[i].window) { sc = &g_cases[i]; break; }
    if (!sc) return true;   /* all four in use: nothing more to show */

    short height = 40;
    for (short i = 0; i < kSizeCount; i++) {
        if (id == 0 && i > 0) break;
        height += (short)(size_for(id, kSizes[i]) * 14 / 10 + 8);
    }
    Rect bounds;
    short n = (short)(sc - g_cases);
    bounds.top = (short)(70 + n * 24); bounds.left = (short)(90 + n * 24);
    bounds.bottom = (short)(bounds.top + height); bounds.right = (short)(bounds.left + 600);
    static Str255 title;
    c2pstrcpy(title, familyName);
    WindowPtr w = NewWindow(NULL, &bounds, title, true, documentProc, (WindowPtr)-1L, true, 0);
    if (!w) return true;
    sc->window = w; sc->fontID = id; sc->face = face;
    strncpy(sc->name, familyName, sizeof sc->name - 1); sc->name[sizeof sc->name - 1] = 0;
    GrafPtr keep; GetPort(&keep);
    SetPort((GrafPtr)w);
    draw(sc);
    SetPort(keep);
    return true;
}

Boolean FontSuitcase_HandleEvent(EventRecord* event) {
    if (!event) return false;
    WindowPtr w = NULL;
    Suitcase* sc;
    switch (event->what) {
        case updateEvt:
            w = (WindowPtr)(uintptr_t)event->message;
            if (!(sc = find_window(w))) return false;
            BeginUpdate(w);
            { GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)w); draw(sc); SetPort(keep); }
            EndUpdate(w);
            return true;
        case mouseDown: {
            short part = FindWindow(event->where, &w);
            if (!w || !(sc = find_window(w))) return false;
            if (part == inGoAway) {
                if (TrackGoAway(w, event->where)) { DisposeWindow(w); sc->window = NULL; }
                return true;
            }
            if (part == inDrag) { extern uint32_t desk_width, desk_height; Rect limit = qd.screenBits.bounds; limit.right = (SInt16)desk_width; limit.bottom = (SInt16)desk_height; DragWindow(w, event->where, &limit); return true; }
            if (part == inContent) { SelectWindow(w); return true; }
            return false;
        }
        default:
            return false;
    }
}
