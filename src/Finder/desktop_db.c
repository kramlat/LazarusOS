/*
 * desktop_db.c - the Desktop Database
 *
 * The Desktop Manager's index of what the volume's files are: which application owns which creator, and the icon family
 * each (creator, file type) pair shows. The Finder never reads an application's resource fork to draw a window - it asks
 * here. The database is filled in two ways, as in Classic Mac OS:
 *
 *   Rebuild  (DT_Rebuild)   purge everything, then walk the catalog and register every file that can carry a bundle;
 *   Notice   (DT_Register)  a file the Finder meets that is not in the database yet is registered on the spot.
 *
 * Registering a file reads its own resource fork: the BNDL whose owner is the file's creator, the FREF for the file type
 * that names a local icon number, the BNDL's ICN# map from that number to a real resource ID, and the icon family
 * (ICN# + ics# 1-bit with mask, icl8 + ics8 colour) under that ID. Spatial positions live in the catalog, not here, so a
 * rebuild never moves an icon. (The database is kept in memory for now; the Desktop DB / Desktop DF files at the volume's
 * root will hold it once the kernel writes HFS+.)
 */
#include "Finder/desktop_db.h"
#include "Finder/Icon/icon_types.h"
#include "FS/vfs.h"
#include "MemoryMgr/MemoryManager.h"
#include <string.h>
#include <stdint.h>
#include <stddef.h>

#include "Finder/Icon/icon_resources.h"
#include "System71StdLib.h"
#include "FS/trash.h"
#include "stdio.h"



static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }

/* Find resource (type, id) in a resource fork held in memory; id == INT32_MIN finds the first of the type. */
static bool ForkFind(const uint8_t* f, uint32_t size, uint32_t type, int32_t id, uint32_t* off, uint32_t* len) {
    if (size < 30) return false;
    uint32_t dataOff = rd32(f), mapOff = rd32(f + 4), mapLen = rd32(f + 12);
    if ((uint64_t)mapOff + mapLen > size || mapLen < 30) return false;
    const uint8_t* m = f + mapOff;
    uint32_t typeList = rd16(m + 24);
    if (typeList + 2 > mapLen) return false;
    uint32_t nTypes = (uint32_t)rd16(m + typeList) + 1;
    for (uint32_t i = 0; i < nTypes; i++) {
        const uint8_t* t = m + typeList + 2 + 8 * i;
        if ((uint64_t)typeList + 2 + 8 * (i + 1) > mapLen) return false;
        if (rd32(t) != type) continue;
        uint32_t count = (uint32_t)rd16(t + 4) + 1, refOff = rd16(t + 6);
        for (uint32_t j = 0; j < count; j++) {
            const uint8_t* ref = m + typeList + refOff + 12 * j;
            if ((uint64_t)typeList + refOff + 12 * (j + 1) > mapLen) return false;
            if (id != INT32_MIN && (int16_t)rd16(ref) != id) continue;
            uint32_t d = (uint32_t)ref[5] << 16 | (uint32_t)ref[6] << 8 | ref[7];
            if ((uint64_t)dataOff + d + 4 > size) return false;
            *len = rd32(f + dataOff + d); *off = dataOff + d + 4;
            return (uint64_t)*off + *len <= size;
        }
    }
    return false;
}

/* The standard Macintosh 8-bit palette (see scripts/mkbundle.pl): colour cube from white, ramps, black last. */
static uint32_t gPal[256]; static bool gPalReady;
static void PalInit(void) {
    if (gPalReady) return;
    int n = 0;
    for (int r = 0; r < 6; r++) for (int g = 0; g < 6; g++) for (int b = 0; b < 6; b++) {
        if (r == 5 && g == 5 && b == 5) continue;
        gPal[n++] = 0xFF000000u | (uint32_t)(255 - 51 * r) << 16 | (uint32_t)(255 - 51 * g) << 8 | (uint32_t)(255 - 51 * b);
    }
    static const uint8_t ramp[10] = { 0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11 };
    for (int i = 0; i < 10; i++) gPal[n++] = 0xFF000000u | (uint32_t)ramp[i] << 16;
    for (int i = 0; i < 10; i++) gPal[n++] = 0xFF000000u | (uint32_t)ramp[i] << 8;
    for (int i = 0; i < 10; i++) gPal[n++] = 0xFF000000u | ramp[i];
    for (int i = 0; i < 10; i++) gPal[n++] = 0xFF000000u | (uint32_t)ramp[i] << 16 | (uint32_t)ramp[i] << 8 | ramp[i];
    gPal[n++] = 0xFF000000u;
    gPalReady = true;
}

/* Build one size of the family (32 or 16) from ICN#/ics# (1-bit + mask) and icl8/ics8 (8-bit colour) in the fork. */
static bool LoadSize(const uint8_t* f, uint32_t fsize, int size, int16_t id, IconBitmap* out) {
    uint32_t o1, l1, o8, l8; const int n = size * size, nb = n / 8;
    uint32_t t1 = size == 32 ? 0x49434E23u /* 'ICN#' */ : 0x69637323u /* 'ics#' */;
    uint32_t t8 = size == 32 ? 0x69636C38u /* 'icl8' */ : 0x69637338u /* 'ics8' */;
    if (!ForkFind(f, fsize, t1, id, &o1, &l1) || l1 < (uint32_t)(2 * nb)) return false;
    uint8_t* img = (uint8_t*)NewPtr(nb), *mask = (uint8_t*)NewPtr(nb);
    if (!img || !mask) return false;
    memcpy(img, f + o1, nb); memcpy(mask, f + o1 + nb, nb);
    out->w = out->h = (uint16_t)size; out->mask1b = mask; out->img1b = img;
    if (ForkFind(f, fsize, t8, id, &o8, &l8) && l8 >= (uint32_t)n) {
        uint32_t* argb = (uint32_t*)NewPtr(n * 4);
        if (argb) {
            PalInit();
            for (int i = 0; i < n; i++) argb[i] = (mask[i / 8] & (0x80 >> (i % 8))) ? gPal[f[o8 + i]] : 0;
            out->depth = kIconColor32; out->argb32 = argb;
            return true;
        }
    }
    out->depth = kIconDepth1; out->argb32 = NULL;
    return true;
}

#define DT_MAX 64
static struct { uint32_t type, creator; bool ok; IconFamily fam; } gDT[DT_MAX];
static int gDTCount;

/* the desktop database's application records: creator -> the application file */
#define DT_MAXAPPS 96
static struct { uint32_t creator; int16_t vref; uint32_t fileID; } gApp[DT_MAXAPPS];
static int gAppCount;

bool DT_FindApplication(uint32_t creator, int16_t* vref, uint32_t* fileID) {
    if (creator == FOURCC('t','t','x','t')) { if (vref) *vref = 0; if (fileID) *fileID = 0; return true; }      /* SimpleText is built in: it opens its own documents, with no file of its own to find */
    for (int i = 0; i < gAppCount; i++)
        if (gApp[i].creator == creator) { if (vref) *vref = gApp[i].vref; if (fileID) *fileID = gApp[i].fileID; return true; }
    return false;
}
static void NoteApplication(int16_t vref, uint32_t fileID, uint32_t creator) {

    if (!creator || creator == 0x3F3F3F3F /* '\?\?\?\?' */ || gAppCount >= DT_MAXAPPS || DT_FindApplication(creator, 0, 0)) return;
    if (Trash_IsInside((VRefNum)vref, (FileID)fileID)) return;            /* an application in the Trash is not one the Finder can use */
    gApp[gAppCount].creator = creator; gApp[gAppCount].vref = vref; gApp[gAppCount].fileID = fileID; gAppCount++;
}

static bool DT_ReadBundle(int16_t vref, uint32_t fileID, uint32_t type, uint32_t creator, IconFamily* out) {
    bool ok = false; IconFamily fam; memset(&fam, 0, sizeof fam);
    VFSFile* vf = VFS_OpenFile((VRefNum)vref, (FileID)fileID, true);
    if (vf) {
        uint32_t size = VFS_GetFileSize(vf);
        uint8_t* f = size ? (uint8_t*)NewPtr(size) : NULL; uint32_t got = 0;
        if (f && VFS_ReadFile(vf, f, size, &got) && got == size) {
            uint32_t bo, bl, fo, fl; int16_t iconLocal = -1, iconID = 0; bool haveLocal = false;
            if (ForkFind(f, size, 0x424E444Cu /* 'BNDL' */, INT32_MIN, &bo, &bl) && bl >= 8 && rd32(f + bo) == creator) {
                uint32_t nTypes = (uint32_t)rd16(f + bo + 6) + 1, p = bo + 8;
                const uint8_t* frefMap = NULL; uint32_t frefN = 0; const uint8_t* icnMap = NULL; uint32_t icnN = 0;
                for (uint32_t t = 0; t < nTypes && p + 6 <= bo + bl; t++) {
                    uint32_t rt = rd32(f + p), cnt = (uint32_t)rd16(f + p + 4) + 1;
                    if (p + 6 + 4 * cnt > bo + bl) break;
                    if (rt == 0x46524546u /* 'FREF' */) { frefMap = f + p + 6; frefN = cnt; }
                    if (rt == 0x49434E23u /* 'ICN#' */) { icnMap = f + p + 6; icnN = cnt; }
                    p += 6 + 4 * cnt;
                }
                for (uint32_t i = 0; frefMap && i < frefN && !haveLocal; i++) {                  /* each FREF: the file type and its icon's local ID */
                    if (ForkFind(f, size, 0x46524546u, (int16_t)rd16(frefMap + 4 * i + 2), &fo, &fl) && fl >= 6 && rd32(f + fo) == type) {
                        iconLocal = (int16_t)rd16(f + fo + 4); haveLocal = true;
                    }
                }
                for (uint32_t i = 0; haveLocal && icnMap && i < icnN; i++)                        /* the ICN# map: local ID -> resource ID */
                    if ((int16_t)rd16(icnMap + 4 * i) == iconLocal) { iconID = (int16_t)rd16(icnMap + 4 * i + 2); ok = true; }
            }
            if (ok) {
                ok = LoadSize(f, size, 32, iconID, &fam.large);
                if (ok) fam.hasSmall = LoadSize(f, size, 16, iconID, &fam.small);
            }
        }
        if (f) DisposePtr((Ptr)f);
        VFS_CloseFile(vf);
    }
    if (ok) *out = fam;
    return ok;
}

/* ---- the database ------------------------------------------------------------------------------------------------------ */
bool DT_Lookup(uint32_t creator, uint32_t type, const IconFamily** out) {
    for (int i = 0; i < gDTCount; i++)
        if (gDT[i].type == type && gDT[i].creator == creator) { if (gDT[i].ok) { *out = &gDT[i].fam; return true; } return false; }
    return false;
}

/* a file the database has not seen: read its bundle (success or failure is remembered, so a file is read once) */
bool DT_Register(int16_t vref, uint32_t fileID, uint32_t type, uint32_t creator) {
    if (type == FOURCC('A','P','P','L')) NoteApplication(vref, fileID, creator);
    for (int i = 0; i < gDTCount; i++) if (gDT[i].type == type && gDT[i].creator == creator) return gDT[i].ok;
    if (gDTCount >= DT_MAX) return false;
    bool ok = DT_ReadBundle(vref, fileID, type, creator, &gDT[gDTCount].fam);
    gDT[gDTCount].type = type; gDT[gDTCount].creator = creator; gDT[gDTCount].ok = ok; gDTCount++;
    return ok;
}

/* a document: its icon comes from the bundle of the application that owns its creator code */
bool DT_RegisterDocument(uint32_t type, uint32_t creator) {
    int16_t av; uint32_t af;
    for (int i = 0; i < gDTCount; i++) if (gDT[i].type == type && gDT[i].creator == creator) return gDT[i].ok;
    if (!DT_FindApplication(creator, &av, &af) || !af) return false;
    return DT_Register(av, af, type, creator);
}

bool DT_CanCarryBundle(uint32_t type) {
    return type == FOURCC('I','N','I','T') || type == FOURCC('A','P','P','L') || type == FOURCC('A','P','P','C') || type == FOURCC('c','d','e','v') || type == FOURCC('a','p','p','e') || type == FOURCC('G','B','L','Y');
}

void DT_Purge(void) { gDTCount = 0; gAppCount = 0; }        /* (the family buffers are not returned: a rebuild is rare) */

static void Crawl(VRefNum v, DirID dir, int depth, int* files) {
    static CatEntry ents[4][48];
    if (depth >= 4) return;
    int n = 0;
    if (!VFS_Enumerate(v, dir, ents[depth], 48, &n)) return;
    for (int i = 0; i < n; i++) {
        CatEntry e = ents[depth][i];
        if (e.kind == kNodeDir) { Crawl(v, (DirID)e.id, depth + 1, files); continue; }
        if (!DT_CanCarryBundle(e.type)) continue;
        (*files)++;
        DT_Register((int16_t)v, (uint32_t)e.id, e.type, e.creator);
    }
}

/* Rebuild the desktop: purge, then walk the volume registering every file that can carry a bundle. */
void DT_Rebuild(int16_t vref) {
    VRefNum v = vref ? (VRefNum)vref : VFS_GetBootVRef();
    DT_Purge();
    int files = 0; Crawl(v, 2, 0, &files);
    int icons = 0; for (int i = 0; i < gDTCount; i++) icons += gDT[i].ok;
    char b[96]; snprintf(b, sizeof b, "DesktopDB: rebuilt - %d bundle-capable files, %d with icons of their own\n", files, icons); serial_puts(b);
}
