/* folder_icon_file.c - read and write resources in a folder's hidden "Icon\r" file. See folder_icon_file.h.
 *
 * The file's resource fork is a real Mac resource file (header, data, map), so every Resource Manager and every classic tool
 * reads it. The writer rebuilds the whole fork - there are only ever a couple of resources in it. */
#include "Finder/folder_icon_file.h"
#include "FS/vfs.h"
#include "FS/vfs_ops.h"
#include "MemoryMgr/MemoryManager.h"
#include <string.h>

#define kMaxRes   8
#define kMaxFork  (300u * 1024u)

typedef struct { uint32_t type; int16_t id; unsigned char name[32]; uint32_t len; uint8_t* data; } IRes;

static uint32_t Rd32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t Rd16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
static void Wr32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void Wr16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

static bool FindIconFile(VRefNum v, DirID dir, FileID* id) {
    CatEntry e;
    if (!VFS_Lookup(v, dir, kIconFileName, &e) || e.kind != kNodeFile) return false;
    *id = e.id; return true;
}

/* the whole resource fork of the file, in a NewPtr block */
static uint8_t* ReadFork(VRefNum v, FileID id, uint32_t* size) {
    VFSFile* f = VFS_OpenFile(v, id, true);
    if (!f) return NULL;
    uint32_t n = VFS_GetFileSize(f);
    uint8_t* buf = NULL;
    if (n >= 256 && n <= kMaxFork && (buf = (uint8_t*)NewPtr(n))) {
        uint32_t got = 0;
        VFS_SeekFile(f, 0);
        if (!VFS_ReadFile(f, buf, n, &got) || got != n) { DisposePtr((Ptr)buf); buf = NULL; }
    }
    VFS_CloseFile(f);
    if (buf) *size = n;
    return buf;
}

/* parse a fork into `out` (data copied); returns how many resources */
static int ParseFork(const uint8_t* fk, uint32_t n, IRes* out) {
    int count = 0;
    uint32_t dOff = Rd32(fk), mOff = Rd32(fk + 4), dLen = Rd32(fk + 8), mLen = Rd32(fk + 12);
    if (dOff > n || mOff > n || dLen > n - dOff || mLen > n - mOff || mLen < 30) return 0;
    const uint8_t* map = fk + mOff;
    uint32_t tl = Rd16(map + 24), nl = Rd16(map + 26);
    if (tl + 2 > mLen) return 0;
    int types = (int)(int16_t)Rd16(map + tl) + 1;
    for (int t = 0; t < types && count < kMaxRes; t++) {
        const uint8_t* te = map + tl + 2 + t * 8;
        if (te + 8 > map + mLen) break;
        uint32_t type = Rd32(te); int refs = Rd16(te + 4) + 1; uint32_t ro = tl + Rd16(te + 6);
        for (int r = 0; r < refs && count < kMaxRes; r++) {
            const uint8_t* re = map + ro + r * 12;
            if (re + 12 > map + mLen) break;
            uint32_t doff = Rd32(re + 4) & 0x00FFFFFF;
            if (doff + 4 > dLen) continue;
            uint32_t len = Rd32(fk + dOff + doff);
            if (len > dLen - doff - 4) continue;
            IRes* o = &out[count];
            memset(o, 0, sizeof *o);
            o->type = type; o->id = (int16_t)Rd16(re); o->len = len;
            uint16_t no = Rd16(re + 2);
            if (no != 0xFFFF && nl + no < mLen) { unsigned nlen = map[nl + no]; if (nlen > 31) nlen = 31; o->name[0] = (unsigned char)nlen; memcpy(o->name + 1, map + nl + no + 1, nlen); }
            o->data = (uint8_t*)NewPtr(len ? len : 1);
            if (!o->data) continue;
            memcpy(o->data, fk + dOff + 4 + doff, len);
            count++;
        }
    }
    return count;
}

static void FreeRes(IRes* r, int n) { for (int i = 0; i < n; i++) if (r[i].data) DisposePtr((Ptr)r[i].data); }

bool IconFile_GetResource(VRefNum v, DirID dir, uint32_t type, int16_t id, uint8_t** data, uint32_t* len, unsigned char* pname) {
    FileID fid; uint32_t n = 0;
    if (!FindIconFile(v, dir, &fid)) return false;
    uint8_t* fk = ReadFork(v, fid, &n);
    if (!fk) return false;
    IRes res[kMaxRes];
    int c = ParseFork(fk, n, res);
    DisposePtr((Ptr)fk);
    bool found = false;
    for (int i = 0; i < c; i++) {
        if (!found && res[i].type == type && res[i].id == id) {
            *data = res[i].data; *len = res[i].len; res[i].data = NULL; found = true;     /* handed to the caller */
            if (pname) memcpy(pname, res[i].name, 32);
        }
    }
    FreeRes(res, c);
    return found;
}

bool IconFile_PutResource(VRefNum v, DirID dir, uint32_t type, int16_t id, const unsigned char* pname, const uint8_t* data, uint32_t len) {
    IRes res[kMaxRes + 1]; int c = 0; FileID fid = 0;
    bool had = FindIconFile(v, dir, &fid);
    if (had) { uint32_t n = 0; uint8_t* fk = ReadFork(v, fid, &n); if (fk) { c = ParseFork(fk, n, res); DisposePtr((Ptr)fk); } }
    if (!had && !data) return true;                                     /* nothing to remove from a file that is not there */

    /* drop the old one; add the new */
    int keep = 0;
    for (int i = 0; i < c; i++) {
        if (res[i].type == type && res[i].id == id) { DisposePtr((Ptr)res[i].data); continue; }
        if (keep != i) res[keep] = res[i];
        keep++;
    }
    c = keep;
    if (data) {
        if (c >= kMaxRes) { FreeRes(res, c); return false; }
        IRes* o = &res[c]; memset(o, 0, sizeof *o);
        o->type = type; o->id = id; o->len = len;
        if (pname) { unsigned nl = pname[0] > 31 ? 31 : pname[0]; o->name[0] = (unsigned char)nl; memcpy(o->name + 1, pname + 1, nl); }
        o->data = (uint8_t*)NewPtr(len ? len : 1);
        if (!o->data) { FreeRes(res, c); return false; }
        memcpy(o->data, data, len);
        c++;
    }

    /* serialise: header + data area, then the map */
    uint32_t dataLen = 0, nameLen = 0;
    for (int i = 0; i < c; i++) { dataLen += 4 + res[i].len; if (res[i].name[0]) nameLen += 1 + res[i].name[0]; }
    int order[kMaxRes], types = 0; uint32_t typeList[kMaxRes]; int typeCount[kMaxRes];
    int no = 0;
    for (int i = 0; i < c; i++) {                                       /* resources grouped by type, in first-seen order */
        int t; for (t = 0; t < types; t++) if (typeList[t] == res[i].type) break;
        if (t == types) { typeList[types] = res[i].type; typeCount[types++] = 0; }
    }
    for (int t = 0; t < types; t++) for (int i = 0; i < c; i++) if (res[i].type == typeList[t]) { order[no++] = i; typeCount[t]++; }
    uint32_t mapLen = 28 + 2 + (uint32_t)types * 8 + (uint32_t)c * 12 + nameLen;
    uint32_t total = 256 + dataLen + mapLen;
    uint8_t* out = (uint8_t*)NewPtr(total);
    if (!out) { FreeRes(res, c); return false; }
    memset(out, 0, total);
    Wr32(out, 256); Wr32(out + 4, 256 + dataLen); Wr32(out + 8, dataLen); Wr32(out + 12, mapLen);
    uint32_t dOffs[kMaxRes], dp = 256;
    for (int k = 0; k < c; k++) { IRes* r = &res[order[k]]; dOffs[k] = dp - 256; Wr32(out + dp, r->len); memcpy(out + dp + 4, r->data, r->len); dp += 4 + r->len; }
    uint8_t* map = out + 256 + dataLen;
    memcpy(map, out, 16);
    Wr16(map + 24, 28); Wr16(map + 26, (uint16_t)(28 + 2 + types * 8 + c * 12));
    Wr16(map + 28, (uint16_t)(types - 1));
    int k = 0; uint32_t nOff = 0;
    for (int t = 0; t < types; t++) {
        uint8_t* te = map + 30 + t * 8;
        Wr32(te, typeList[t]); Wr16(te + 4, (uint16_t)(typeCount[t] - 1)); Wr16(te + 6, (uint16_t)(2 + types * 8 + k * 12));
        for (int j = 0; j < typeCount[t]; j++, k++) {
            IRes* r = &res[order[k]]; uint8_t* re = map + 30 + types * 8 + k * 12;
            Wr16(re, (uint16_t)r->id);
            if (r->name[0]) { Wr16(re + 2, (uint16_t)nOff); memcpy(map + 28 + 2 + types * 8 + c * 12 + nOff, r->name, 1 + r->name[0]); nOff += 1 + r->name[0]; }
            else Wr16(re + 2, 0xFFFF);
            Wr32(re + 4, dOffs[k] & 0x00FFFFFF);
        }
    }
    FreeRes(res, c);

    if (!had) {                                                         /* the file, hidden: the Finder never lists it */
        if (!VFS_CreateFile(v, dir, kIconFileName, 0x69636F6E /* 'icon' */, 0x4D414353 /* 'MACS' */, &fid)) { DisposePtr((Ptr)out); return false; }
        VFS_SetCatEntryInfo(v, fid, 0x69636F6E, 0x4D414353, kFinderFlagHidden);
    }
    VFSFile* f = VFS_OpenFile(v, fid, true);
    bool ok = false;
    if (f) { uint32_t wr = 0; VFS_SeekFile(f, 0); ok = VFS_WriteFile(f, out, total, &wr) && wr == total; VFS_CloseFile(f); }
    DisposePtr((Ptr)out);
    return ok;
}
