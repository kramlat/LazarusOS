/*
 * WallpaperState.c - the wallpaper in the running system
 *
 * The pictures are the files of System Folder:Appearance:Desktop Pictures (the loader hands them over at boot like the shared
 * libraries). Choosing one reads the file, decodes it (Image_Decode finds out what it is from its first bytes, whatever its
 * name), lays it out for the whole desktop (Wallpaper_Compose) and gives the result to the Pattern Manager, which the desktop
 * and the startup screen paint from. The choice - file name and position - is kept in parameter RAM, so the next boot's
 * startup screen already shows it.
 */
#include "Image/Wallpaper.h"
#include "Image/ImageMem.h"
#include "FS/vfs.h"
#include "Platform/PRAM.h"
#include "PatternMgr/pattern_manager.h"
#include <string.h>
#include "CodeFragmentManager/CFMDisk.h"
#include "System71StdLib.h"
#include "main.h"
#include "Toolbox/rom_client.h"
#include "Image/WallpaperState.h"


static char gName[32]; static int gMode = -1; static int gFolderV; static long gFolderD;   /* gFolderD 0: the Desktop Pictures folder */                        /* gMode -1: none */
#define BG_COLOUR 0x000000u

static VRefNum PicturesDir(DirID* dir) {
    VRefNum v = VFS_GetBootVRef();
    CatEntry sf, ap, pd;
    *dir = 0;
    if (VFS_Lookup(v, 2, "System Folder", &sf) && VFS_Lookup(v, sf.id, "Appearance", &ap) && VFS_Lookup(v, ap.id, "Desktop Pictures", &pd)) *dir = pd.id;
    return v;
}

static int ListAll(int index, char* name, int cap) {      /* index < 0: just count; else copy name `index` out. returns the count */
    static CatEntry ents[32]; int n = 0, k = 0; DirID d;
    VRefNum v = PicturesDir(&d);
    if (d && VFS_Enumerate(v, d, ents, 32, &n)) {
        for (int i = 0; i < n; i++) {
            if (ents[i].kind != kNodeFile) continue;
            if (k == index && name) { strncpy(name, ents[i].name, (size_t)cap - 1); name[cap - 1] = 0; }
            k++;
        }
    }
    return k;
}

int Wallpaper_Count(void) { return ListAll(-1, 0, 0); }
bool Wallpaper_NameAt(int index, char* name, int cap) {
    if (!name || cap < 1 || index < 0 || index >= ListAll(-1, 0, 0)) return false;
    ListAll(index, name, cap);
    return true;
}

/* read the file and lay it out; the buffer (screen-sized) is returned, 0 if anything fails */
static int gPicW, gPicH;                                 /* the picture's own size, for Wallpaper_CoversPattern */
static ImageRGBA gPrevImg; static bool gPrevOk; static char gPrevName[32]; static int gPrevV; static long gPrevD;   /* the decoded picture the Desktop tab's preview lays out again for each pattern it browses */

static uint32_t* Build(VRefNum fv, DirID fd, const char* fileName, int mode, int* outW, int* outH, const uint32_t* ovTile, int ovW, int ovH) {   /* fd 0: System Folder:Appearance:Desktop Pictures */
    int sw = (int)(desk_width ? desk_width : fb_width), sh = (int)(desk_height ? desk_height : fb_height);
    if (sw <= 0 || sh <= 0) return 0;
    uint8_t* data = 0; uint32_t size = 0; bool owned = false;
    ImageRGBA img; bool ok;
    if (ovTile && gPrevOk && gPrevD == (long)fd && gPrevV == (int)fv && !strcmp(gPrevName, fileName)) { img = gPrevImg; ok = true; }
    else {
    if (ovTile) Wallpaper_PreviewRelease();
    {
        DirID d = fd; VRefNum v = fv; CatEntry e;
        if (!d) v = PicturesDir(&d);
        if (!d || !VFS_Lookup(v, d, fileName, &e) || e.kind != kNodeFile) return 0;
        VFSFile* f = VFS_OpenFile(v, e.id, false);
        if (!f) return 0;
        uint32_t got = 0; size = VFS_GetFileSize(f);
        data = size ? (uint8_t*)Img_Malloc(size) : 0; owned = true;
        if (!data) serial_printf("Wallpaper: no memory (%u bytes) to read %s\n", (unsigned)size, fileName);
        if (!data || !VFS_ReadFile(f, data, size, &got) || got != size) { VFS_CloseFile(f); Img_Free(data); return 0; }
        VFS_CloseFile(f);
    }
    ok = Image_Decode(data, size, &img);
    if (owned) Img_Free(data);
    if (!ok) { serial_puts("Wallpaper: cannot decode the picture\n"); return 0; }
    if (ovTile) { gPrevImg = img; gPrevOk = true; strncpy(gPrevName, fileName, 31); gPrevName[31] = 0; gPrevV = (int)fv; gPrevD = (long)fd; }
    }
    gPicW = img.w; gPicH = img.h;
    uint32_t* buf = (uint32_t*)Img_Malloc((size_t)sw * (size_t)sh * 4);
    PM_Init();                                              /* idempotent: the default pattern is there even at boot, before the desktop starts */
    uint32_t one[64]; const uint32_t* tile = 0; int tw = 8, th = 8;     /* what shows past the picture's edges: the active desktop pattern */
    if (ovTile) { tile = ovTile; tw = ovW; th = ovH; }
    else { uint32_t* cp = 0; uint16_t cw = 0, ch = 0;
      if (PM_GetColorPatternEx(&cp, &cw, &ch) && cp && cw && ch) { tile = cp; tw = cw; th = ch; }
      else { Pattern bp; PM_GetBackPat(&bp);
             for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) one[y * 8 + x] = (bp.pat[y] >> (7 - x)) & 1 ? 0x000000u : 0xFFFFFFu;
             tile = one; } }
    if (buf && !Wallpaper_Compose(&img, mode, sw, sh, BG_COLOUR, tile, tw, th, buf)) { Img_Free(buf); buf = 0; }
    if (!ovTile) Image_Free(&img);
    if (!buf) { serial_puts("Wallpaper: no memory to lay the picture out\n"); return 0; }
    *outW = sw; *outH = sh;
    return buf;
}

static void Save(void) {
    char name[32]; memset(name, 0, sizeof name);
    if (gMode >= 0) strncpy(name, gName, 31);
    PRAM_Write(kPramWallName, name, 32);
    PRAM_SetByte(kPramWallMode, gMode >= 0 ? (uint8_t)(gMode + 1) : 0);
}

bool Wallpaper_Set(const char* fileName, int mode) {
    if (!fileName || mode < 0 || mode >= WP_MODES) return false;
    int w = 0, h = 0;
    Wallpaper_PreviewRelease();
    uint32_t* buf = Build(0, 0, fileName, mode, &w, &h, 0, 0, 0);
    if (!buf) return false;
    PM_SetWallpaper(buf, w, h);
    strncpy(gName, fileName, 31); gName[31] = 0; gMode = mode; gFolderD = 0;
    Save();
    return true;
}

bool Wallpaper_SetFile(int vref, long dir, const char* fileName, int mode) {
    DirID pd; VRefNum pv = PicturesDir(&pd);
    if (!fileName || mode < 0 || mode >= WP_MODES) return false;
    if (dir == 0 || ((long)pd == dir && (int)pv == vref)) return Wallpaper_Set(fileName, mode);   /* in the Desktop Pictures folder: remembered across restarts */
    int w = 0, h = 0;
    Wallpaper_PreviewRelease();
    uint32_t* buf = Build((VRefNum)vref, (DirID)dir, fileName, mode, &w, &h, 0, 0, 0);   /* anywhere else: for this session; the folder's file system is in RAM */
    if (!buf) return false;
    PM_SetWallpaper(buf, w, h);
    strncpy(gName, fileName, 31); gName[31] = 0; gMode = mode; gFolderV = vref; gFolderD = dir;
    PRAM_SetByte(kPramWallMode, 0);
    return true;
}

bool Wallpaper_PicturesFolder(int* vref, long* dir) {
    DirID d; VRefNum v = PicturesDir(&d);
    if (!d) return false;
    if (vref) *vref = (int)v;
    if (dir) *dir = (long)d;
    return true;
}

bool Wallpaper_Relayout(void) { return gMode >= 0 && Wallpaper_SetMode(gMode); }

bool Wallpaper_SetMode(int mode) { return gMode >= 0 && (gFolderD ? Wallpaper_SetFile(gFolderV, gFolderD, gName, mode) : Wallpaper_Set(gName, mode)); }

void Wallpaper_Remove(void) {
    Wallpaper_PreviewRelease();
    PM_SetWallpaper(0, 0, 0);
    gMode = -1; gName[0] = 0;
    Save();
}

bool Wallpaper_Restore(void) {
    uint8_t m = PRAM_GetByte(kPramWallMode);
    if (m == 0 || m > WP_MODES) return false;
    char name[32]; PRAM_Read(kPramWallName, name, 32); name[31] = 0;
    if (!name[0]) return false;
    int w = 0, h = 0;
    uint32_t* buf = Build(0, 0, name, m - 1, &w, &h, 0, 0, 0);
    if (!buf) return false;
    PM_SetWallpaper(buf, w, h);
    strcpy(gName, name); gMode = m - 1;
    return true;
}

/* A picture shown for a while (the login screen) without becoming the user's choice: nothing is saved and the choice is untouched. */
bool Wallpaper_Override(const char* fileName) {
    int w = 0, h = 0;
    Wallpaper_PreviewRelease();
    uint32_t* buf = Build(0, 0, fileName, WP_FILL, &w, &h, 0, 0, 0);
    if (!buf) { serial_puts("Wallpaper: cannot show "); serial_puts(fileName); serial_puts("\n"); return false; }
    PM_SetWallpaper(buf, w, h);
    return true;
}

void Wallpaper_EndOverride(void) {
    if (!Wallpaper_Refresh()) PM_SetWallpaper(0, 0, 0);       /* the user's own choice again, or the pattern if there is none */
}

bool Wallpaper_Refresh(void) {
    if (gMode < 0) return false;
    int w = 0, h = 0;
    uint32_t* buf = Build(gFolderD ? (VRefNum)gFolderV : 0, (DirID)gFolderD, gName, gMode, &w, &h, 0, 0, 0);
    if (!buf) return false;
    PM_SetWallpaper(buf, w, h);
    return true;
}

bool Wallpaper_Current(char* name, int cap, int* mode) {
    if (gMode < 0) return false;
    if (name && cap > 0) { strncpy(name, gName, (size_t)cap - 1); name[cap - 1] = 0; }
    if (mode) *mode = gMode;
    return true;
}

uint32_t* Wallpaper_LayoutOver(const uint32_t* tile, int tw, int th, int* w, int* h) {
    if (gMode < 0 || !tile) return 0;
    return Build(gFolderD ? (VRefNum)gFolderV : 0, (DirID)gFolderD, gName, gMode, w, h, tile, tw, th);
}

void Wallpaper_LayoutDone(uint32_t* buf) { Img_Free(buf); }

void Wallpaper_PreviewRelease(void) { if (gPrevOk) Image_Free(&gPrevImg); gPrevOk = false; }

bool Wallpaper_CoversPattern(void) {
    if (gMode < 0) return false;
    int sw = (int)(desk_width ? desk_width : fb_width), sh = (int)(desk_height ? desk_height : fb_height);
    switch (gMode) {
        case WP_CENTER: return gPicW >= sw && gPicH >= sh;
        case WP_FIT:    return (long)gPicW * sh >= (long)gPicH * sw - gPicH && (long)gPicW * sh <= (long)gPicH * sw + gPicH;   /* the picture's shape is the screen's */
        default:        return true;                    /* tile, scale and fill reach every edge */
    }
}
