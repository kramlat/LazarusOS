/* clipping.c - clipping files, and dragging a Scrapbook item out to make one. */
#include "Finder/clipping.h"
#include "Finder/finder.h"
#include "Finder/desktop_manager.h"
#include "Platform/x86_64/toolbox_bridge.h"
#include "DragManager/DragManager.h"
#include "EventManager/EventGlobals.h"
#include "EventManager/ModernInput.h"
#include "WindowManager/WindowManager.h"
#include "FS/vfs.h"
#include "FS/vfs_ops.h"
#include "PS2Controller.h"
#include "Image/ImageMem.h"
#include "MemoryMgr/MemoryManager.h"
#include "ResourceMgr/ResourceMgr.h"
#include "ResourceManager.h"
#include <string.h>

#define kPayloadID 256
#define kDragResID 128
#define kDropRefused (-1850)         /* the Drag Manager's 'drag not accepted' */
#define MAXCLIP (8 * 1024 * 1024)       /* a screenshot (Command-Shift-6) is a picture of the whole desktop */

UInt32 Clipping_TypeFor(UInt32 flavor) {
    if (flavor == FOURCC('T','E','X','T')) return kClipText;
    if (flavor == FOURCC('P','I','C','T')) return kClipPicture;
    if (flavor == FOURCC('s','n','d',' ')) return kClipSound;
    return kClipUnknown;
}
Boolean Clipping_IsClippingType(UInt32 type) { return type == kClipText || type == kClipPicture || type == kClipSound || type == kClipUnknown; }
static const char* clip_name(UInt32 t) {
    return t == kClipText ? "text clipping" : t == kClipPicture ? "picture clipping" : t == kClipSound ? "sound clipping" : "clipping";
}
/* (The tables stay loaded: the Resource Manager keeps them, and a release makes the next fetch of the same resource fail.)
 * The row of a System 'fmap' table for this type: 8 bytes, the type and then the table's own value, ended by a row of zeros. */
static const unsigned char* fmap_row(Handle h, UInt32 type) {
    long n = GetHandleSize(h);
    const unsigned char* p = (const unsigned char*)*h;
    for (long i = 0; i + 8 <= n; i += 8) {
        UInt32 t = ((UInt32)p[i] << 24) | ((UInt32)p[i + 1] << 16) | ((UInt32)p[i + 2] << 8) | p[i + 3];
        if (t == 0) break;
        if (t == type) return p + i;
    }
    return NULL;
}
Boolean Clipping_KindName(UInt32 type, char* out, size_t outSize) {
    Handle h = GetResource(FOURCC('f','m','a','p'), 9710);
    if (!h || !outSize) return false;
    const unsigned char* r = fmap_row(h, type);
    long index = r ? (long)(((UInt32)r[4] << 24) | ((UInt32)r[5] << 16) | ((UInt32)r[6] << 8) | r[7]) : -1;
    if (index < 0 || index > 254) return false;
    unsigned char s[256];
    GetIndString(s, 9700, (SInt16)(index + 1));
    if (!s[0] || (size_t)s[0] + 1 > outSize) return false;
    memcpy(out, s + 1, s[0]); out[s[0]] = 0;
    return true;
}
SInt16 Finder_FmapIconID(UInt32 type) {
    Handle h = GetResource(FOURCC('f','m','a','p'), -6046);
    if (!h) return 0;
    const unsigned char* r = fmap_row(h, type);
    return r ? (SInt16)(((unsigned)r[4] << 8) | r[5]) : 0;
}
static void put16(unsigned char* p, unsigned v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
static void put32(unsigned char* p, unsigned long v) { p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v; }

/* the resource fork: two resources, the payload (ID 256) and the 'drag' flavor list (ID 128) */
static unsigned char* build_fork(UInt32 flavor, const void* data, long len, long* outLen) {
    unsigned char dr[2 + 14];                                   /* count, then flavor, resource type, resource ID, flags */
    put16(dr, 1); put32(dr + 2, flavor); put32(dr + 6, flavor); put16(dr + 10, kPayloadID); put32(dr + 12, 0);
    long dlen = (long)sizeof dr;
    long dataLen = (4 + len) + (4 + dlen);
    long mapOff = 256 + dataLen;
    long mapLen = 28 + 2 + 2 * 8 + 2 * 12;                      /* head, type count, two types, two references */
    unsigned char* f = Img_Malloc((size_t)(mapOff + mapLen));
    if (!f) return NULL;
    memset(f, 0, (size_t)(mapOff + mapLen));
    put32(f, 256); put32(f + 4, (unsigned long)mapOff); put32(f + 8, (unsigned long)dataLen); put32(f + 12, (unsigned long)mapLen);
    unsigned char* d = f + 256;
    put32(d, (unsigned long)len); memcpy(d + 4, data, (size_t)len);
    unsigned char* d2 = d + 4 + len;
    put32(d2, (unsigned long)dlen); memcpy(d2 + 4, dr, (size_t)dlen);
    unsigned char* m = f + mapOff;
    memcpy(m, f, 16);
    put16(m + 24, 28);                                          /* type list offset */
    put16(m + 26, (unsigned)mapLen);                            /* name list: empty, at the end */
    unsigned char* tl = m + 28;
    put16(tl, 1);                                               /* two types */
    put32(tl + 2, flavor);  put16(tl + 6, 0);  put16(tl + 8, 2 + 2 * 8);       /* the payload's type: one resource */
    put32(tl + 10, FOURCC('d','r','a','g')); put16(tl + 14, 0); put16(tl + 16, 2 + 2 * 8 + 12);
    unsigned char* r1 = tl + 2 + 2 * 8;
    put16(r1, kPayloadID); put16(r1 + 2, 0xFFFF); put32(r1 + 4, 0);                     /* attributes 0, data offset 0 */
    unsigned char* r2 = r1 + 12;
    put16(r2, kDragResID); put16(r2 + 2, 0xFFFF); put32(r2 + 4, (unsigned long)(4 + len));
    *outLen = mapOff + mapLen;
    return f;
}

Boolean Clipping_Create(VRefNum vref, DirID dir, UInt32 flavor, const void* data, long len, FileID* id) {
    if (!data || len <= 0 || len > MAXCLIP) return false;
    UInt32 t = Clipping_TypeFor(flavor);
    char name[32];
    if (!VFS_GenerateUniqueName(vref, dir, clip_name(t), name)) return false;
    FileID fid = 0;
    if (!VFS_CreateFile(vref, dir, name, t, kClippingCreator, &fid)) return false;
    long flen = 0; unsigned char* f = build_fork(flavor, data, len, &flen);
    Boolean ok = false;
    if (f) {
        VFSFile* fh = VFS_OpenFile(vref, fid, true);
        if (fh) { uint32_t n = 0; ok = VFS_WriteFile(fh, f, (uint32_t)flen, &n) && n == (uint32_t)flen; VFS_CloseFile(fh); }
        Img_Free(f);
    }
    if (!ok) { VFS_Delete(vref, fid); return false; }
    if (id) *id = fid;
    return true;
}

#define kMaxFork (8 * 1024 * 1024)

static unsigned rd16c(const unsigned char* p) { return (unsigned)p[0] << 8 | p[1]; }
static unsigned long rd32c(const unsigned char* p) { return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3]; }

/* The first picture, text or sound in a resource fork held in memory: a new handle, and its flavor. */
static Handle payload_of(const unsigned char* f, long n, UInt32* flavor, long* outLen) {
    if (n < 30) return NULL;
    unsigned long dataOff = rd32c(f), mapOff = rd32c(f + 4);
    if (mapOff + 30 > (unsigned long)n) return NULL;
    const unsigned char* m = f + mapOff;
    const unsigned char* tl = m + rd16c(m + 24);
    if (tl + 2 > f + n) return NULL;
    unsigned types = rd16c(tl) + 1u;
    for (unsigned i = 0; i < types; i++) {
        const unsigned char* t = tl + 2 + i * 8;
        if (t + 8 > f + n) return NULL;
        UInt32 type = (UInt32)rd32c(t);
        if (type != FOURCC('T','E','X','T') && type != FOURCC('P','I','C','T') && type != FOURCC('s','n','d',' ')) continue;
        const unsigned char* ref = tl + rd16c(t + 6);
        if (ref + 12 > f + n) return NULL;
        unsigned long off = dataOff + (rd32c(ref + 4) & 0x00FFFFFFu);
        if (off + 4 > (unsigned long)n) return NULL;
        unsigned long len = rd32c(f + off);
        if (len == 0 || off + 4 + len > (unsigned long)n) return NULL;
        Handle h = NewHandle((Size)len);
        if (!h) return NULL;
        memcpy(*h, f + off + 4, len);
        *flavor = type; *outLen = (long)len;
        return h;
    }
    return NULL;
}

Handle Clipping_Load(VRefNum vref, FileID id, UInt32* flavor, long* len) {
    VFSFile* fh = VFS_OpenFile(vref, id, true);
    if (!fh) return NULL;
    uint32_t size = VFS_GetFileSize(fh);
    Handle h = NULL;
    if (size >= 30 && size <= kMaxFork) {
        unsigned char* f = Img_Malloc(size);
        if (f) {
            uint32_t got = 0;
            if (VFS_ReadFile(fh, f, size, &got) && got == size) h = payload_of(f, (long)size, flavor, len);
            Img_Free(f);
        }
    }
    VFS_CloseFile(fh);
    return h;
}


OSErr Clipping_DragOut(UInt32 flavor, const Rect* dragRect, const void* data, long len) {
    if (!dragRect || !data || len <= 0 || len > MAXCLIP) return paramErr;
    DragReference drag = 0;
    if (NewDrag(&drag) != noErr) return paramErr;
    AddDragItemFlavor(drag, 1, flavor, NULL, 0, 0);               /* the Drag Manager holds the item; the bytes stay with the source until the drop */
    Rect g = *dragRect; Point last; GetMouse(&last);
    Desktop_GhostShowAt(&g);
    while ((gCurrentButtons & 1) != 0) {
        ProcessModernInput();
        Point cur; GetMouse(&cur);
        if (cur.h != last.h || cur.v != last.v) { OffsetRect(&g, cur.h - last.h, cur.v - last.v); Desktop_GhostShowAt(&g); last = cur; }
    }
    Desktop_GhostEraseIf();
    Point cur; GetMouse(&cur);
    OSErr err = kDropRefused;
    WindowPtr hit = NULL; short part = FindWindow(cur, &hit);
    VRefNum v = VFS_GetBootVRef(); DirID dir = 0; FileID fid = 0;
    if (part == inContent && hit && FolderWindow_DropTarget(hit, &v, &dir)) {
        if (Clipping_Create(v, dir, flavor, data, len, &fid)) { FolderWindow_ContentsChanged(hit); err = noErr; }
    } else if (part == inDesk) {
        dir = Desktop_FolderDir(v);
        if (dir != HFS_ROOT_DIR_ID && Clipping_Create(v, dir, flavor, data, len, &fid)) {
            CatEntry e;
            if (VFS_GetByID(v, fid, &e)) { Point where = cur; err = Desktop_PlaceNewItem(v, fid, e.name, where, e.type, e.creator, false); }
        }
    } else if (part == inContent && hit && UserToolbox_DeliverDrop(hit, flavor, data, len)) {
        err = noErr;                                                  /* a program's own window takes it */
    }
    DisposeDrag(drag);
    return err;
}
