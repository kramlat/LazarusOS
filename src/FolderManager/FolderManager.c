/* FolderManager.c - FindFolder from the 'fld#' / 'nfd#' / 'ufd#' descriptors in the System file.
 *
 * 'fld#' (ID 0): OSType type, uint16 version, Pascal name padded even - the folders of a System 7 volume.
 * 'nfd#' (ID 0): OSType type, OSType parent, uint32 flags, Pascal name padded even - nested and later folders.
 * 'ufd#' (ID 0): like 'nfd#' for the user's folders and the root level, plus an SInt16 icon ID after the flags
 *                (an 'ICN#' in the System file, 0 = none): OSType type, OSType parent, uint32 flags, SInt16 icon, Pascal name padded even.
 *                Applications and Documents are defined here.
 * A type resolves through its parent: 'macs' is anchored to the volume's blessed System Folder, everything else is looked up
 * by name inside its parent. If the resources are missing only the three folders a volume cannot do without are known. */
#include "FolderManager/FolderManager.h"
#include "MemoryMgr/MemoryManager.h"
#include "ResourceMgr/ResourceMgr.h"
#include <stdio.h>
#include <string.h>

extern void serial_puts(const char* s);

#define FM_MAX 64
typedef struct { OSType type, parent; uint32_t flags; int16_t icon; char name[34]; } FMDesc;
static FMDesc gFM[FM_MAX];
static int    gFMCount;
static int    gFMLoaded;

static void Add(OSType type, OSType parent, uint32_t flags, int16_t icon, const unsigned char* pname) {
    if (gFMCount >= FM_MAX) return;
    FMDesc* d = &gFM[gFMCount++];
    d->type = type; d->parent = parent; d->flags = flags; d->icon = icon;
    unsigned n = pname[0] > 31 ? 31 : pname[0]; memcpy(d->name, pname + 1, n); d->name[n] = 0;
}
static OSType BE32(const unsigned char* p) { return ((OSType)p[0] << 24) | ((OSType)p[1] << 16) | ((OSType)p[2] << 8) | p[3]; }
static int RootLevel(OSType t) { return t == FOURCC('m','a','c','s') || t == FOURCC('d','e','s','k') || t == FOURCC('t','r','s','h') || t == FOURCC('e','m','p','t') || t == FOURCC('t','e','m','p'); }

static void Load(void) {
    gFMLoaded = 1; gFMCount = 0;
    Handle h = GetResource(FOURCC('f','l','d','#'), 0);
    if (h) {
        const unsigned char* p = (const unsigned char*)*h; long n = GetHandleSize(h), i = 0;
        while (i + 7 <= n) {
            OSType t = BE32(p + i); unsigned len = p[i + 6]; long rec = 6 + 1 + len; if (rec & 1) rec++;
            if (i + rec > n) break;
            Add(t, RootLevel(t) ? 0 : FOURCC('m','a','c','s'), 0, 0, p + i + 6);
            i += rec;
        }
    }
    h = GetResource(FOURCC('n','f','d','#'), 0);
    if (h) {
        const unsigned char* p = (const unsigned char*)*h; long n = GetHandleSize(h), i = 0;
        while (i + 13 <= n) {
            OSType t = BE32(p + i), par = BE32(p + i + 4); uint32_t fl = BE32(p + i + 8); unsigned len = p[i + 12]; long rec = 12 + 1 + len; if (rec & 1) rec++;
            if (i + rec > n) break;
            Add(t, par, fl, 0, p + i + 12);
            i += rec;
        }
    }
    h = GetResource(FOURCC('u','f','d','#'), 0);
    if (h) {
        const unsigned char* p = (const unsigned char*)*h; long n = GetHandleSize(h), i = 0;
        while (i + 15 <= n) {
            OSType t = BE32(p + i), par = BE32(p + i + 4); uint32_t fl = BE32(p + i + 8);
            int16_t ic = (int16_t)(((unsigned)p[i + 12] << 8) | p[i + 13]); unsigned len = p[i + 14]; long rec = 14 + 1 + len; if (rec & 1) rec++;
            if (i + rec > n) break;
            Add(t, par, fl, ic, p + i + 14);
            i += rec;
        }
    }
    if (gFMCount == 0) {                                       /* no resources: the three a volume cannot do without */
        serial_puts("[FolderMgr] no 'fld#' in the System file; only macs/desk/trsh are known\n");
        Add(FOURCC('m','a','c','s'), 0, 0, 0, (const unsigned char*)"\014System Folder");
        Add(FOURCC('d','e','s','k'), 0, 0, 0, (const unsigned char*)"\016Desktop Folder");
        Add(FOURCC('t','r','s','h'), 0, 0, 0, (const unsigned char*)"\005Trash");
    } else {
        char b[64]; snprintf(b, sizeof b, "[FolderMgr] %d folder descriptors loaded\n", gFMCount); serial_puts(b);
    }
}
static void Ensure(void) { if (!gFMLoaded) Load(); }
void FolderMgr_Reload(void) { gFMLoaded = 0; Ensure(); }

static const FMDesc* Find(OSType t) { for (int i = 0; i < gFMCount; i++) if (gFM[i].type == t) return &gFM[i]; return NULL; }

/* The directory a type lives in on a volume, by its descriptor and its parents'. 0 if it is not there (and create is false). */
static DirID Resolve(VRefNum v, OSType type, Boolean create, int depth) {
    const FMDesc* d = Find(type);
    if (!d || depth > 6) return 0;
    DirID parent = 2;
    if (d->parent) { parent = Resolve(v, d->parent, create, depth + 1); if (!parent) return 0; }
    CatEntry e;
    if (VFS_Lookup(v, parent, d->name, &e) && e.kind == kNodeDir) return (DirID)e.id;
    if (create) { DirID made = 0; if (VFS_CreateFolder(v, parent, d->name, &made)) return made; }
    return 0;
}

DirID FolderMgr_BlessedSystemFolder(VRefNum vref) { Ensure(); return Resolve(vref, FOURCC('m','a','c','s'), false, 0); }

OSErr FindFolder(SInt16 vRefNum, OSType folderType, Boolean createFolder, SInt16* foundVRefNum, SInt32* foundDirID) {
    Ensure();
    VRefNum v = (vRefNum == -32768 /* kOnSystemDisk */ || vRefNum == 0) ? VFS_GetBootVRef() : (VRefNum)vRefNum;
    DirID dir;
    if (folderType == FOURCC('d','e','s','k')) dir = 2;                          /* the Desktop is the root of the volume */
    else { dir = Resolve(v, folderType, createFolder, 0); if (!dir) return fnfErr; }
    if (foundVRefNum) *foundVRefNum = (SInt16)v;
    if (foundDirID) *foundDirID = (SInt32)dir;
    return noErr;
}

/* What FindFolder would find here: the folder is of the type whose descriptor resolves to it. */
OSType FolderMgr_TypeOf(VRefNum vref, DirID dir) {
    Ensure();
    CatEntry e;
    if (dir <= 2 || !VFS_GetByID(vref, (FileID)dir, &e) || e.kind != kNodeDir) return 0;
    for (int i = 0; i < gFMCount; i++) {
        if (gFM[i].type == FOURCC('e','m','p','t') || strcmp(gFM[i].name, e.name) != 0) continue;
        if (Resolve(vref, gFM[i].type, false, 0) == dir) return gFM[i].type;
    }
    return 0;
}

/* The 'ICN#' ID the 'ufd#' descriptor gives a folder type (0 if the type has none). */
int16_t FolderMgr_IconIDForType(OSType type) { Ensure(); const FMDesc* d = Find(type); return d ? d->icon : 0; }
