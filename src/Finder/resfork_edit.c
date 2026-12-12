/* resfork_edit.c - edits and creates resource forks (see Finder/resfork_edit.h). The old fork is read whole, the new one is built
 * in memory - header, data, map - and only then written, so a failure leaves the file as it was. */
#include <string.h>
#include "Finder/resfork_edit.h"
#include "FS/vfs_ops.h"
#include "MemoryMgr/MemoryManager.h"

enum { kHdr = 256, kMapHdr = 28, kMaxFork = 0x4000000 };

typedef struct { uint32_t type; int16_t id; uint8_t attrs; uint8_t name[32]; const uint8_t* data; uint32_t len; } Ent;   /* name: Pascal; name[0] == 0xFF = none */

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
static void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void put16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

/* Reads the whole resource fork of a file into a locked handle; NULL if it has none. */
static Handle read_fork(VRefNum vref, FileID file, uint32_t* size) {
    VFSFile* f = VFS_OpenFile(vref, file, true);
    if (!f) return NULL;
    uint32_t n = VFS_GetFileSize(f), got = 0;
    Handle h = (n >= 30 && n <= kMaxFork) ? NewHandle((Size)n) : NULL;
    if (h) { HLock(h); if (!(VFS_ReadFile(f, *h, n, &got) && got == n)) { DisposeHandle(h); h = NULL; } }
    VFS_CloseFile(f);
    *size = n;
    return h;
}

/* Where the map, and the pieces of it, are in a fork image; false if it is not a resource fork. */
typedef struct { const uint8_t* fork; uint32_t size, dataOff, mapOff, mapLen, typeList, nameList; } Fork;
static bool open_fork(const uint8_t* d, uint32_t size, Fork* f) {
    if (size < kHdr) return false;
    f->fork = d; f->size = size; f->dataOff = be32(d); f->mapOff = be32(d + 4); f->mapLen = be32(d + 12);
    if (f->mapLen < kMapHdr + 2 || f->mapOff > size || f->mapLen > size - f->mapOff || f->dataOff > size) return false;
    f->typeList = be16(d + f->mapOff + 24); f->nameList = be16(d + f->mapOff + 26);
    return f->typeList + 2 <= f->mapLen;
}

/* Builds the image of a fork from entries. Returns it in a locked handle, or NULL. */
static Handle build(const Ent* e, uint32_t n, uint32_t* outSize) {
    uint32_t types = 0, dataLen = 0, namesLen = 0;
    Handle th = NewHandle((Size)((n ? n : 1) * sizeof(uint32_t)));
    if (!th) return NULL;
    HLock(th); uint32_t* ty = (uint32_t*)*th;
    for (uint32_t i = 0; i < n; i++) {
        bool seen = false;
        for (uint32_t k = 0; k < types; k++) if (ty[k] == e[i].type) { seen = true; break; }
        if (!seen) ty[types++] = e[i].type;
        dataLen += 4 + e[i].len;
        if (e[i].name[0] != 0xFF) namesLen += 1u + e[i].name[0];
    }
    uint32_t listOff = kMapHdr + 2 + types * 8 + n * 12, mapLen = listOff + namesLen, total = kHdr + dataLen + mapLen;
    if (dataLen >= 0x1000000u || total > kMaxFork) { DisposeHandle(th); return NULL; }
    Handle oh = NewHandle((Size)total);
    if (!oh) { DisposeHandle(th); return NULL; }
    HLock(oh);
    uint8_t* o = (uint8_t*)*oh; memset(o, 0, total);
    uint32_t mapOff = kHdr + dataLen;
    put32(o, kHdr); put32(o + 4, mapOff); put32(o + 8, dataLen); put32(o + 12, mapLen);
    uint8_t* m = o + mapOff;
    memcpy(m, o, 16);
    put16(m + 24, kMapHdr); put16(m + 26, listOff);
    uint8_t* tl = m + kMapHdr; put16(tl, types ? types - 1 : 0);
    uint32_t dpos = 0, npos = 0, refs = 0;
    for (uint32_t k = 0; k < types; k++) {
        uint32_t count = 0; for (uint32_t i = 0; i < n; i++) if (e[i].type == ty[k]) count++;
        uint8_t* te = tl + 2 + k * 8; put32(te, ty[k]); put16(te + 4, count - 1); put16(te + 6, 2 + types * 8 + refs * 12);
        uint8_t* re = tl + 2 + types * 8 + refs * 12;
        for (uint32_t i = 0; i < n; i++) {
            if (e[i].type != ty[k]) continue;
            put16(re, (uint16_t)e[i].id);
            put16(re + 2, e[i].name[0] != 0xFF ? npos : 0xFFFFu);
            re[4] = e[i].attrs; re[5] = (uint8_t)(dpos >> 16); put16(re + 6, dpos);
            re += 12;
            put32(o + kHdr + dpos, e[i].len); if (e[i].len) memcpy(o + kHdr + dpos + 4, e[i].data, e[i].len); dpos += 4 + e[i].len;
            if (e[i].name[0] != 0xFF) { memcpy(m + listOff + npos, e[i].name, 1u + e[i].name[0]); npos += 1u + e[i].name[0]; }
        }
        refs += count;
    }
    DisposeHandle(th);
    *outSize = total;
    return oh;
}

static void set_name(Ent* e, const char* name) {
    if (!name) { e->name[0] = 0xFF; return; }
    size_t l = strlen(name); if (l > 31) l = 31;
    e->name[0] = (uint8_t)l; memcpy(e->name + 1, name, l);
}

/* Reads resource (type, id) out of a parsed fork: its data pointer and length, attributes and name. */
static const uint8_t* find(const Fork* f, uint32_t type, int16_t id, uint32_t* len, uint8_t* attrs, uint32_t* nameOff) {
    const uint8_t* m = f->fork + f->mapOff;
    uint32_t types = (uint32_t)be16(m + f->typeList) + 1;
    for (uint32_t t = 0; t < types && f->typeList + 2 + (t + 1) * 8 <= f->mapLen; t++) {
        const uint8_t* te = m + f->typeList + 2 + t * 8;
        if (be32(te) != type) continue;
        uint32_t count = (uint32_t)be16(te + 4) + 1, rl = f->typeList + be16(te + 6);
        for (uint32_t i = 0; i < count && rl + (i + 1) * 12 <= f->mapLen; i++) {
            const uint8_t* r = m + rl + i * 12;
            if ((int16_t)be16(r) != id) continue;
            uint32_t off = f->dataOff + (((uint32_t)r[5] << 16) | be16(r + 6));
            if (off + 4 > f->size) return NULL;
            *len = be32(f->fork + off);
            if (off + 4 + *len > f->size) return NULL;
            if (attrs) *attrs = r[4];
            if (nameOff) *nameOff = be16(r + 2);
            return f->fork + off + 4;
        }
    }
    return NULL;
}

int32_t ResFork_Get(VRefNum vref, FileID file, uint32_t type, int16_t id, void* out, uint32_t max, uint8_t* attrs, char name[32]) {
    uint32_t size; Handle h = read_fork(vref, file, &size);
    if (!h) return -1;
    Fork f; int32_t r = -1;
    if (open_fork((const uint8_t*)*h, size, &f)) {
        uint32_t len, no = 0xFFFF; uint8_t at = 0;
        const uint8_t* d = find(&f, type, id, &len, &at, &no);
        if (d) {
            if (out) memcpy(out, d, len < max ? len : max);
            if (attrs) *attrs = at;
            if (name) {
                name[0] = 0;
                const uint8_t* nl = f.fork + f.mapOff + f.nameList;
                if (no != 0xFFFF && f.nameList + no < f.mapLen) { uint32_t l = nl[no]; if (l > 31) l = 31; memcpy(name, nl + no + 1, l); name[l] = 0; }
            }
            r = (int32_t)len;
        }
    }
    DisposeHandle(h);
    return r;
}

static int store(VRefNum vref, FileID file, const void* image, uint32_t size) {
    VFSFile* f = VFS_OpenFile(vref, file, true);
    if (!f) return -36;
    uint32_t put = 0;
    bool ok = VFS_WriteFile(f, image, size, &put) && put == size && VFS_SetFileSize(f, size);
    VFS_CloseFile(f);
    return ok ? 0 : -36;
}

/* The entries of an existing fork (minus 'out'), then 'in' (replacing equals), built into one image. */
static Handle merge(const Fork* old, const ResRef* out, int nOut, const ResPut* in, int nIn, uint32_t* size, int* err) {
    uint32_t oldCount = 0;
    const uint8_t* m = old ? old->fork + old->mapOff : NULL;
    if (old) { uint32_t types = (uint32_t)be16(m + old->typeList) + 1; for (uint32_t t = 0; t < types && old->typeList + 2 + (t + 1) * 8 <= old->mapLen; t++) oldCount += (uint32_t)be16(m + old->typeList + 2 + t * 8 + 4) + 1; }
    Handle eh = NewHandle((Size)((oldCount + (uint32_t)nIn + 1) * sizeof(Ent)));
    if (!eh) { *err = -108; return NULL; }
    HLock(eh);
    Ent* e = (Ent*)*eh; uint32_t n = 0;
    if (old) {
        uint32_t types = (uint32_t)be16(m + old->typeList) + 1;
        for (uint32_t t = 0; t < types && old->typeList + 2 + (t + 1) * 8 <= old->mapLen; t++) {
            const uint8_t* te = m + old->typeList + 2 + t * 8;
            uint32_t type = be32(te), count = (uint32_t)be16(te + 4) + 1, rl = old->typeList + be16(te + 6);
            for (uint32_t i = 0; i < count && rl + (i + 1) * 12 <= old->mapLen && n < oldCount; i++) {
                const uint8_t* r = m + rl + i * 12; int16_t id = (int16_t)be16(r); bool drop = false;
                for (int k = 0; k < nOut; k++) if (out[k].type == type && out[k].id == id) drop = true;
                for (int k = 0; k < nIn; k++) if (in[k].type == type && in[k].id == id) drop = true;       /* replaced */
                if (drop) continue;
                uint32_t len; uint8_t at;
                const uint8_t* d = find(old, type, id, &len, &at, NULL);
                if (!d) { DisposeHandle(eh); *err = -39; return NULL; }
                e[n].type = type; e[n].id = id; e[n].attrs = r[4]; e[n].data = d; e[n].len = len;
                uint16_t no = be16(r + 2);
                if (no != 0xFFFF && old->nameList + no < old->mapLen) { uint32_t l = m[old->nameList + no]; if (l > 31) l = 31; e[n].name[0] = (uint8_t)l; memcpy(e[n].name + 1, m + old->nameList + no + 1, l); }
                else e[n].name[0] = 0xFF;
                n++;
            }
        }
    }
    for (int k = 0; k < nIn; k++) {
        e[n].type = in[k].type; e[n].id = in[k].id; e[n].attrs = in[k].attrs; e[n].data = (const uint8_t*)in[k].data; e[n].len = in[k].len;
        set_name(&e[n], in[k].name); n++;
    }
    Handle img = build(e, n, size);
    DisposeHandle(eh);
    if (!img) *err = -108;
    return img;
}

int ResFork_Edit(VRefNum vref, FileID file, const ResRef* out, int nOut, const ResPut* in, int nIn) {
    uint32_t size = 0, newSize = 0; int err = 0;
    Handle h = read_fork(vref, file, &size);
    Fork f; bool have = h && open_fork((const uint8_t*)*h, size, &f);
    if (h && !have) { DisposeHandle(h); return -39; }                     /* a fork that is not a resource fork is left alone */
    Handle img = merge(have ? &f : NULL, out, nOut, in, nIn, &newSize, &err);
    if (h) DisposeHandle(h);
    if (!img) return err;
    err = store(vref, file, *img, newSize);
    DisposeHandle(img);
    return err;
}

int ResFork_Create(VRefNum vref, DirID dir, const char* name, uint32_t type, uint32_t creator, const ResPut* in, int nIn, FileID* newID) {
    int err = 0; uint32_t size = 0;
    Handle img = merge(NULL, NULL, 0, in, nIn, &size, &err);
    if (!img) return err;
    FileID id = 0;
    if (!VFS_CreateFile(vref, dir, name, type, creator, &id)) { DisposeHandle(img); return -48; }
    err = store(vref, id, *img, size);
    DisposeHandle(img);
    if (err == 0 && newID) *newID = id;
    return err;
}
