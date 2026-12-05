/* wallpaper_menu.c - File > Finder Wallpaper: skins a folder's window with a 'ppat' tile, except in list view.
 *
 * Not a classic Mac OS feature: a LazarusOS convenience. The list is the Resource Manager's own 'ppat' resources, so a
 * wallpaper added to the System file (or a mod) shows up without code. The choice is per folder, like its icon arrangement:
 * the chosen pattern is copied into the folder's hidden "Icon\r" file (folder_icon_file.h), so it belongs to the folder and
 * travels with it. "None" removes it. Icon-view windows, kernel-drawn and ring-3 alike, call Wallpaper_FillRect with the
 * folder they show. */
#include "SystemTypes.h"
#include "MemoryMgr/MemoryManager.h"
#include "MenuManager/MenuManager.h"
#include "ResourceMgr/ResourceMgr.h"
#include "QuickDraw/QuickDrawPlatform.h"
#include "Finder/folder_icon_file.h"
#include "FS/vfs.h"
#include <string.h>

#define kWallpaperMenuID 137
#define kWallMax 64
#define kTileMax 128
#define kSlots   6
#define kPpat    0x70706174u      /* 'ppat' */

extern void CheckItem(MenuHandle theMenu, short item, Boolean checked);
extern void EnableItem(MenuHandle theMenu, short item);
extern void DisableItem(MenuHandle theMenu, short item);
extern bool DecodePixPat(const uint8_t* d, size_t n, uint32_t* out, uint16_t* outW, uint16_t* outH);
extern Handle PM_LoadPPAT(int16_t id);
extern uint32_t pack_color(uint8_t r, uint8_t g, uint8_t b);
extern WindowPtr FrontWindow(void);
extern Boolean IsFolderWindow(WindowPtr w);
extern VRefNum FolderWindow_GetVRef(WindowPtr w);
extern DirID FolderWindow_GetCurrentDir(WindowPtr w);
extern Boolean UserToolbox_FolderOfWindow(WindowPtr w, VRefNum* vref, DirID* dir);
extern void InvalRect(const Rect* r);
extern void SetPort(GrafPtr p);
extern void FolderWindow_RefreshAll(void);

static MenuHandle gWallMenu;
static unsigned char gWallName[kWallMax][32];   /* item i + 3 is wallpaper i: item 1 is None, item 2 its rule */
static short gWallID[kWallMax];
static short gWallCount;

/* A few folders' tiles, decoded: a window repaints often and the file is not read each time. A slot with no tile is the
 * answer "this folder has none", kept so that a plain window costs one lookup, not one per paint. */
static struct { VRefNum v; DirID dir; Boolean used, has; uint16_t w, h; unsigned char name[32]; uint32_t px[kTileMax * kTileMax]; } gSlot[kSlots];
static int gNext;

static void Forget(VRefNum v, DirID dir) { for (int i = 0; i < kSlots; i++) if (gSlot[i].used && gSlot[i].v == v && gSlot[i].dir == dir) gSlot[i].used = false; }

static int SlotFor(VRefNum v, DirID dir) {
    for (int i = 0; i < kSlots; i++) if (gSlot[i].used && gSlot[i].v == v && gSlot[i].dir == dir) return i;
    int s = gNext; gNext = (gNext + 1) % kSlots;
    gSlot[s].used = true; gSlot[s].v = v; gSlot[s].dir = dir; gSlot[s].has = false; gSlot[s].name[0] = 0;
    uint8_t* d = NULL; uint32_t n = 0;
    if (IconFile_GetResource(v, dir, kPpat, kFolderWallpaperResID, &d, &n, gSlot[s].name)) {
        uint16_t w = 0, h = 0;
        if (DecodePixPat(d, n, gSlot[s].px, &w, &h) && w && h && w <= kTileMax && h <= kTileMax) { gSlot[s].w = w; gSlot[s].h = h; gSlot[s].has = true; }
        DisposePtr((Ptr)d);
    }
    return s;
}

/* The folder the front window shows, if it shows a real one (not the Trash, not a system listing). */
static Boolean FrontFolder(WindowPtr* win, VRefNum* v, DirID* dir) {
    WindowPtr w = FrontWindow();
    if (!w) return false;
    if (IsFolderWindow(w)) {
        *v = FolderWindow_GetVRef(w); *dir = FolderWindow_GetCurrentDir(w);
        if (w->refCon == 0x54525348 || (uint32_t)*dir >= 0x40000000u || (int32_t)*dir <= 0 || *dir == 18) return false;
    } else if (!UserToolbox_FolderOfWindow(w, v, dir)) return false;
    if (*v == 0) *v = VFS_GetBootVRef();
    *win = w; return true;
}

/* The menu as the front window's folder has it: the chosen wallpaper ticked, and nothing to choose without a folder. */
Boolean Wallpaper_AdjustMenu(void) {
    if (!gWallMenu) return false;
    WindowPtr w; VRefNum v; DirID dir;
    Boolean have = FrontFolder(&w, &v, &dir);
    int s = have ? SlotFor(v, dir) : -1;
    Boolean none = s < 0 || !gSlot[s].has;
    CheckItem(gWallMenu, 1, have && none);
    for (short i = 0; i < gWallCount; i++) {
        Boolean on = !none && gSlot[s].name[0] == gWallName[i][0] && memcmp(gSlot[s].name + 1, gWallName[i] + 1, gWallName[i][0]) == 0;
        CheckItem(gWallMenu, (short)(i + 3), on);
    }
    return have;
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
        Str255 item; size_t len = (unsigned char)name[0]; if (len > 31) len = 31;      /* the name is a Pascal string */
        item[0] = (unsigned char)len;
        for (size_t k = 0; k < len; k++) item[k + 1] = name[k + 1] == '_' ? ' ' : (unsigned char)name[k + 1];
        AppendMenu(gWallMenu, item);
        gWallName[gWallCount][0] = (unsigned char)len; memcpy(gWallName[gWallCount] + 1, item + 1, len);
        gWallID[gWallCount++] = id;
    }
    Wallpaper_AdjustMenu();
    return gWallMenu;
}

void Wallpaper_Choose(short item) {
    WindowPtr w; VRefNum v; DirID dir;
    if (!FrontFolder(&w, &v, &dir)) return;
    if (item == 1) IconFile_PutResource(v, dir, kPpat, kFolderWallpaperResID, NULL, NULL, 0);
    else if (item >= 3 && item - 3 < gWallCount) {
        Handle h = PM_LoadPPAT(gWallID[item - 3]);
        if (!h) return;
        HLock(h);
        IconFile_PutResource(v, dir, kPpat, kFolderWallpaperResID, gWallName[item - 3], (const uint8_t*)*h, (uint32_t)GetHandleSize(h));
        HUnlock(h); DisposeHandle(h);
    } else return;
    Forget(v, dir);
    Wallpaper_AdjustMenu();

    /* the folder's window repaints: a kernel one from its state, a ring-3 one by being asked for an update */
    GrafPtr save; GetPort(&save);
    SetPort((GrafPtr)w); InvalRect(&w->port.portRect);
    SetPort(save);
    if (IsFolderWindow(w)) FolderWindow_RefreshAll();
}

/* Fill `r` (the current port's local coordinates) with the wallpaper of folder (vref, dir), tiled from the port's origin.
 * False when it has none, and the caller paints its own white. */
Boolean Wallpaper_FillRect(const Rect* r, VRefNum v, DirID dir) {
    if (!r) return false;
    if (v == 0) v = VFS_GetBootVRef();
    int s = SlotFor(v, dir);
    if (!gSlot[s].has) return false;
    uint16_t tw = gSlot[s].w, th = gSlot[s].h;
    for (short y = r->top; y < r->bottom; y++) {
        const uint32_t* row = &gSlot[s].px[(unsigned)(y % th + th) % th * tw];
        for (short x = r->left; x < r->right; x++) {
            uint32_t c = row[(unsigned)(x % tw + tw) % tw];
            QDPlatform_SetPixel(x, y, pack_color((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c));
        }
    }
    return true;
}
