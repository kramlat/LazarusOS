/* wallpaper_menu.c - File > Finder Wallpaper: skins the Finder's windows with a 'ppat' tile, except in list view.
 *
 * Not a classic Mac OS feature: a LazarusOS convenience. The list is the Resource Manager's own 'ppat' resources, so a
 * wallpaper added to the System file (or a mod) shows up without code. "None" gives back the plain white window. The choice
 * is held in memory like the desktop pattern (there is no preferences file yet). Icon-view windows, kernel-drawn and ring-3
 * alike, call Wallpaper_FillRect for their background. */
#include "SystemTypes.h"
#include "MemoryMgr/MemoryManager.h"
#include "MenuManager/MenuManager.h"
#include "ResourceMgr/ResourceMgr.h"
#include "QuickDraw/QuickDrawPlatform.h"
#include <string.h>

#define kWallpaperMenuID 137
#define kWallMax 64
#define kTileMax 128

extern void CheckItem(MenuHandle theMenu, short item, Boolean checked);
extern bool DecodePixPat(const uint8_t* d, size_t n, uint32_t* out, uint16_t* outW, uint16_t* outH);
extern Handle PM_LoadPPAT(int16_t id);
extern uint32_t pack_color(uint8_t r, uint8_t g, uint8_t b);
extern WindowPtr FrontWindow(void);
extern void InvalRect(const Rect* r);
extern void SetPort(GrafPtr p);
extern void FolderWindow_RefreshAll(void);

static MenuHandle gWallMenu;
static short gWallID[kWallMax];       /* item i + 3 is wallpaper i: item 1 is None, item 2 its rule */
static short gWallCount;
static short gActiveID;               /* 0 = none */
static uint32_t gTile[kTileMax * kTileMax];
static uint16_t gTileW, gTileH;

static void MarkCurrent(void) {
    CheckItem(gWallMenu, 1, gActiveID == 0);
    for (short i = 0; i < gWallCount; i++) CheckItem(gWallMenu, (short)(i + 3), gActiveID == gWallID[i]);
}

MenuHandle Wallpaper_BuildMenu(void) {
    gWallMenu = NewMenu(kWallpaperMenuID, (ConstStr255Param)"\020Finder Wallpaper");
    if (!gWallMenu) return NULL;
    AppendMenu(gWallMenu, (ConstStr255Param)"\004None");
    AppendMenu(gWallMenu, (ConstStr255Param)"\002(-");
    /* The wallpapers are the 'ppat' resources 128 and up (16 is the marble again, for the old pattern slot). They are asked
     * for by ID: GetIndResource only looks in the current resource file, and the Finder's is not the System file's. */
    for (short id = 128; id < 128 + 128 && gWallCount < kWallMax; id++) {
        Handle h = GetResource('ppat', id);
        if (!h) continue;
        ResID rid; ResType type; char name[256];
        name[0] = 0;
        GetResInfo(h, &rid, &type, name);
        if (!name[0]) continue;
        Str255 item; size_t len = (unsigned char)name[0]; if (len > 40) len = 40;      /* the name is a Pascal string */
        item[0] = (unsigned char)len;
        for (size_t k = 0; k < len; k++) item[k + 1] = name[k + 1] == '_' ? ' ' : (unsigned char)name[k + 1];
        AppendMenu(gWallMenu, item);
        gWallID[gWallCount++] = id;
    }
    MarkCurrent();
    return gWallMenu;
}

void Wallpaper_Choose(short item) {
    if (item == 1) { gActiveID = 0; gTileW = gTileH = 0; }
    else if (item >= 3 && item - 3 < gWallCount) {
        Handle h = PM_LoadPPAT(gWallID[item - 3]);
        uint16_t w = 0, hh = 0;
        if (!h) return;
        HLock(h);
        bool ok = DecodePixPat((const uint8_t*)*h, (size_t)GetHandleSize(h), gTile, &w, &hh);
        HUnlock(h); DisposeHandle(h);
        if (!ok || !w || !hh || w > kTileMax || hh > kTileMax) return;
        gTileW = w; gTileH = hh; gActiveID = gWallID[item - 3];
    } else return;
    MarkCurrent();

    /* every window repaints: kernel folder windows from their state, ring-3 ones by being asked for an update */
    GrafPtr save; GetPort(&save);
    int guard = 0;
    for (WindowPtr w = FrontWindow(); w && guard++ < 64; w = w->nextWindow) { SetPort((GrafPtr)w); InvalRect(&w->port.portRect); }
    SetPort(save);
    FolderWindow_RefreshAll();
}

/* Fill `r` (the current port's local coordinates) with the wallpaper, tiled from the port's origin. False when there is none,
 * and the caller paints its own white. */
Boolean Wallpaper_FillRect(const Rect* r) {
    if (!gActiveID || !gTileW || !r) return false;
    for (short y = r->top; y < r->bottom; y++) {
        const uint32_t* row = &gTile[(unsigned)(y % gTileH + gTileH) % gTileH * gTileW];
        for (short x = r->left; x < r->right; x++) {
            uint32_t c = row[(unsigned)(x % gTileW + gTileW) % gTileW];
            QDPlatform_SetPixel(x, y, pack_color((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c));
        }
    }
    return true;
}
