/* ResourceManager.h - the Resource Manager for ring-3 programs, built on the fork calls (HOpenRF, FSRead, FSWrite, SetEOF).
 *
 * A resource file is read and written as the original format: a 16-byte header (data offset, map offset, data length, map
 * length), the data (each resource a length and its bytes), and the map (types, references, names). The handles are this
 * program's own: a master-pointer table and a small heap in its own memory, so a resource is a Handle as it always was.
 * Include this once, after the File Manager externs. */
#ifndef PLATFORM_USERRESOURCEMANAGER_H
#define PLATFORM_USERRESOURCEMANAGER_H

typedef unsigned long RMType;
/* the error and attribute constants come from SystemTypes.h */
#define RM_FILES 8
#define RM_ENTS  96
#define RM_HANDLES 512
#define RM_HEAP (512 * 1024)

typedef struct { RMType type; short id; unsigned char attrs; unsigned char name[32]; long off, size; short h; unsigned char changed; } RMEnt;   /* h: master slot + 1, 0 = not loaded */
typedef struct { int used; short ref; short vref; long dir; unsigned char name[32]; int n; int writable; RMEnt e[RM_ENTS]; } RMFile;

static RMFile g_rf[RM_FILES];
static int g_rfOrder[RM_FILES], g_rfCount;          /* the chain, most recently opened first */
static int g_rfCur = -1;
static short g_resError;
static unsigned char* g_rmMaster[RM_HANDLES]; static long g_rmSize[RM_HANDLES];
static unsigned char g_rmHeap[RM_HEAP]; static long g_rmTop;                /* a bump heap: handles freed at its top give the space back */
static unsigned char g_rmMap[32768];

static inline void rm_zero(void* p, long n) { unsigned char* b = p; while (n-- > 0) *b++ = 0; }
static inline void rm_copy(void* d, const void* s, long n) { unsigned char* a = d; const unsigned char* b = s; while (n-- > 0) *a++ = *b++; }
static inline unsigned long rm_be32(const unsigned char* p) { return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3]; }
static inline unsigned rm_be16(const unsigned char* p) { return ((unsigned)p[0] << 8) | p[1]; }
static inline void rm_put32(unsigned char* p, unsigned long v) { p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v; }
static inline void rm_put16(unsigned char* p, unsigned v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }

/* a handle's memory: slot + 1 is its number */
static inline short rm_newhandle(long size) {
    for (int i = 0; i < RM_HANDLES; i++) if (!g_rmMaster[i]) {
        if (g_rmTop + size + 8 > RM_HEAP) return 0;
        g_rmMaster[i] = g_rmHeap + g_rmTop; g_rmSize[i] = size; g_rmTop += (size + 7) & ~7L; return (short)(i + 1);
    }
    return 0;
}
static inline void rm_freehandle(short h) {
    if (h <= 0) return;
    int i = h - 1;
    if (g_rmMaster[i] && g_rmMaster[i] + ((g_rmSize[i] + 7) & ~7L) == g_rmHeap + g_rmTop) g_rmTop -= (g_rmSize[i] + 7) & ~7L;    /* the top block: reclaimed */
    g_rmMaster[i] = 0; g_rmSize[i] = 0;
}
static inline char** rm_hptr(short h) { return (char**)&g_rmMaster[h - 1]; }
static inline short rm_slot(char** h) { long i = (unsigned char**)h - g_rmMaster; return (i >= 0 && i < RM_HANDLES) ? (short)(i + 1) : 0; }

/* One entry of an open file's map, without loading its data: index is 0-based. Returns 0 past the last entry. */
static inline int GetResEntry(short refNum, int index, RMType* type, short* id, unsigned char* name, long* size) {
    if (refNum < 1 || refNum > RM_FILES || !g_rf[refNum - 1].used || index < 0 || index >= g_rf[refNum - 1].n) return 0;
    const RMEnt* e = &g_rf[refNum - 1].e[index];
    if (type) *type = e->type;
    if (id) *id = e->id;
    if (name) for (int k = 0; k <= e->name[0]; k++) name[k] = e->name[k];
    if (size) *size = e->size;
    return 1;
}
static inline short ResError(void) { return g_resError; }
static inline short CurResFile(void) { return g_rfCur >= 0 ? (short)(g_rfCur + 1) : 0; }
static inline void UseResFile(short refNum) { if (refNum >= 1 && refNum <= RM_FILES && g_rf[refNum - 1].used) g_rfCur = refNum - 1; }

static inline int rm_load_map(RMFile* f) {                                   /* parse the fork's map into the entry table */
    unsigned char hd[16]; long n = 16;
    f->n = 0;
    long eof = 0; if (GetEOF(f->ref, &eof) != 0) return 0;
    if (eof == 0) return 1;                                           /* a new, empty resource fork */
    if (SetFPos(f->ref, 1, 0) != 0 || FSRead(f->ref, &n, hd) != 0) return 0;
    unsigned long dataOff = rm_be32(hd), mapOff = rm_be32(hd + 4), mapLen = rm_be32(hd + 12);
    if (mapLen < 30 || mapLen > sizeof g_rmMap || mapOff + mapLen > (unsigned long)eof) return 0;
    n = (long)mapLen; if (SetFPos(f->ref, 1, (long)mapOff) != 0 || FSRead(f->ref, &n, g_rmMap) != 0) return 0;
    unsigned tl = rm_be16(g_rmMap + 24), nl = rm_be16(g_rmMap + 26);
    int ntypes = (int)rm_be16(g_rmMap + tl) + 1;
    for (int t = 0; t < ntypes && f->n < RM_ENTS; t++) {
        const unsigned char* te = g_rmMap + tl + 2 + 8 * t;
        RMType type = rm_be32(te); int cnt = (int)rm_be16(te + 4) + 1; unsigned ro = rm_be16(te + 6);
        for (int k = 0; k < cnt && f->n < RM_ENTS; k++) {
            const unsigned char* r = g_rmMap + tl + ro + 12 * k; RMEnt* e = &f->e[f->n++];
            e->type = type; e->id = (short)rm_be16(r); e->attrs = r[4]; e->h = 0; e->changed = 0; e->name[0] = 0;
            unsigned no = rm_be16(r + 2);
            if (no != 0xFFFF) { const unsigned char* nm = g_rmMap + nl + no; int len = nm[0] > 31 ? 31 : nm[0]; e->name[0] = (unsigned char)len; rm_copy(e->name + 1, nm + 1, len); }
            long dOff = (long)dataOff + (long)(((unsigned long)r[5] << 16) | ((unsigned long)r[6] << 8) | r[7]);
            unsigned char lb[4]; long ln = 4;
            e->off = dOff + 4; e->size = 0;
            if (SetFPos(f->ref, 1, dOff) == 0 && FSRead(f->ref, &ln, lb) == 0) e->size = (long)rm_be32(lb);
        }
    }
    return 1;
}

static inline short HOpenResFile(short vRefNum, long dirID, ConstStr255Param fileName, char permission) {
    int slot = -1; for (int i = 0; i < RM_FILES; i++) if (!g_rf[i].used) { slot = i; break; }
    if (slot < 0) { g_resError = -42; return -1; }
    RMFile* f = &g_rf[slot]; rm_zero(f, sizeof *f);
    short ref = 0;
    if (HOpenRF(vRefNum, dirID, fileName, permission, &ref) != 0) { g_resError = resFNotFound; return -1; }
    f->used = 1; f->ref = ref; f->vref = vRefNum; f->dir = dirID; f->writable = permission != 1;
    for (int k = 0; k <= fileName[0] && k < 32; k++) f->name[k] = fileName[k];
    if (!rm_load_map(f)) { FSClose(ref); f->used = 0; g_resError = mapReadErr; return -1; }
    for (int k = g_rfCount; k > 0; k--) g_rfOrder[k] = g_rfOrder[k - 1];
    g_rfOrder[0] = slot; g_rfCount++; g_rfCur = slot; g_resError = 0;
    return (short)(slot + 1);
}
static inline short OpenResFile(ConstStr255Param fileName) { return HOpenResFile(LZGetBootVRef(), 2, fileName, 3); }
#ifndef LZ_HAVE_HCREATE
extern short HCreate(short vRefNum, long dirID, ConstStr255Param name, unsigned long creator, unsigned long type);   /* UserAPI.h has it when that came first */
#endif
static inline void HCreateResFile(short vRefNum, long dirID, ConstStr255Param fileName) {
    g_resError = HCreate(vRefNum, dirID, fileName, 0x3F3F3F3F, 0x3F3F3F3F) == 0 ? 0 : -48;
}

static inline short rm_find(int fileIdx, RMType type, short id) { RMFile* f = &g_rf[fileIdx]; for (int i = 0; i < f->n; i++) if (f->e[i].type == type && f->e[i].id == id) return (short)i; return -1; }
static inline char** rm_getent(int fi, int ei) {                              /* the resource's handle, read from the fork on first use */
    RMFile* f = &g_rf[fi]; RMEnt* e = &f->e[ei];
    if (e->h) return rm_hptr(e->h);
    short h = rm_newhandle(e->size > 0 ? e->size : 1); if (!h) { g_resError = -108; return 0; }
    long n = e->size;
    if (n > 0 && (SetFPos(f->ref, 1, e->off) != 0 || FSRead(f->ref, &n, g_rmMaster[h - 1]) != 0)) { rm_freehandle(h); g_resError = -39; return 0; }
    e->h = h; g_resError = 0; return rm_hptr(h);
}
static inline char** Get1Resource(RMType type, short id) {
    if (g_rfCur < 0) { g_resError = resFNotFound; return 0; }
    short i = rm_find(g_rfCur, type, id); if (i < 0) { g_resError = resNotFound; return 0; }
    return rm_getent(g_rfCur, i);
}
static inline char** GetResource(RMType type, short id) {
    for (int k = 0; k < g_rfCount; k++) { int fi = g_rfOrder[k]; if (!g_rf[fi].used) continue; short i = rm_find(fi, type, id); if (i >= 0) return rm_getent(fi, i); }
    g_resError = resNotFound; return 0;
}
static inline char** GetNamedResource(RMType type, ConstStr255Param name) {
    for (int k = 0; k < g_rfCount; k++) { int fi = g_rfOrder[k]; RMFile* f = &g_rf[fi]; if (!f->used) continue;
        for (int i = 0; i < f->n; i++) if (f->e[i].type == type && f->e[i].name[0] == name[0]) { int same = 1; for (int c = 1; c <= name[0]; c++) if (f->e[i].name[c] != name[c]) same = 0; if (same) return rm_getent(fi, i); } }
    g_resError = resNotFound; return 0;
}
static inline short Count1Resources(RMType type) { int n = 0; if (g_rfCur >= 0) for (int i = 0; i < g_rf[g_rfCur].n; i++) if (g_rf[g_rfCur].e[i].type == type) n++; return (short)n; }
static inline short CountResources(RMType type) { int n = 0; for (int k = 0; k < g_rfCount; k++) { RMFile* f = &g_rf[g_rfOrder[k]]; if (!f->used) continue; for (int i = 0; i < f->n; i++) if (f->e[i].type == type) n++; } return (short)n; }
static inline char** Get1IndResource(RMType type, short index) {
    if (g_rfCur < 0 || index < 1) { g_resError = resNotFound; return 0; }
    RMFile* f = &g_rf[g_rfCur]; int c = 0;
    for (int i = 0; i < f->n; i++) if (f->e[i].type == type && ++c == index) return rm_getent(g_rfCur, i);
    g_resError = resNotFound; return 0;
}
static inline char** GetIndResource(RMType type, short index) {
    int c = 0;
    for (int k = 0; k < g_rfCount; k++) { int fi = g_rfOrder[k]; RMFile* f = &g_rf[fi]; if (!f->used) continue;
        for (int i = 0; i < f->n; i++) if (f->e[i].type == type && ++c == index) return rm_getent(fi, i); }
    g_resError = resNotFound; return 0;
}
static inline int rm_owner(char** h, int* fi, int* ei) {                       /* which file and entry a handle belongs to */
    short s = rm_slot(h); if (!s) return 0;
    for (int f = 0; f < RM_FILES; f++) if (g_rf[f].used) for (int i = 0; i < g_rf[f].n; i++) if (g_rf[f].e[i].h == s) { *fi = f; *ei = i; return 1; }
    return 0;
}
static inline void GetResInfo(char** h, short* id, RMType* type, unsigned char* name) {
    int fi, ei; if (!rm_owner(h, &fi, &ei)) { g_resError = resNotFound; return; }
    RMEnt* e = &g_rf[fi].e[ei]; if (id) *id = e->id; if (type) *type = e->type; if (name) for (int k = 0; k <= e->name[0]; k++) name[k] = e->name[k]; g_resError = 0;
}
static inline short GetResAttrs(char** h) { int fi, ei; if (!rm_owner(h, &fi, &ei)) { g_resError = resNotFound; return 0; } g_resError = 0; return g_rf[fi].e[ei].attrs; }
static inline long GetResourceSizeOnDisk(char** h) { int fi, ei; if (!rm_owner(h, &fi, &ei)) { g_resError = resNotFound; return -1; } return g_rf[fi].e[ei].size; }
static inline long SizeResource(char** h) { return GetResourceSizeOnDisk(h); }
static inline void ChangedResource(char** h) { int fi, ei; if (!rm_owner(h, &fi, &ei)) { g_resError = resNotFound; return; } g_rf[fi].e[ei].changed = 1; g_resError = 0; }
static inline void ReleaseResource(char** h) { int fi, ei; if (!rm_owner(h, &fi, &ei)) { g_resError = resNotFound; return; } RMEnt* e = &g_rf[fi].e[ei]; if (!e->changed) { rm_freehandle(e->h); e->h = 0; } g_resError = 0; }
static inline void AddResource(char** data, RMType type, short id, ConstStr255Param name) {
    if (g_rfCur < 0) { g_resError = resFNotFound; return; }
    RMFile* f = &g_rf[g_rfCur]; short s = rm_slot(data);
    if (!s || f->n >= RM_ENTS || rm_find(g_rfCur, type, id) >= 0) { g_resError = addResFailed; return; }
    RMEnt* e = &f->e[f->n++]; e->type = type; e->id = id; e->attrs = 0; e->h = s; e->changed = 1; e->off = 0; e->size = g_rmSize[s - 1]; e->name[0] = 0;
    if (name) { int len = name[0] > 31 ? 31 : name[0]; e->name[0] = (unsigned char)len; for (int k = 1; k <= len; k++) e->name[k] = name[k]; }
    g_resError = 0;
}
static inline void RemoveResource(char** h) {
    int fi, ei; if (!rm_owner(h, &fi, &ei)) { g_resError = rmvResFailed; return; }
    RMFile* f = &g_rf[fi]; f->e[ei].h = 0;
    for (int i = ei; i < f->n - 1; i++) f->e[i] = f->e[i + 1];
    f->n--; f->e[f->n].changed = 0; g_rf[fi].writable = g_rf[fi].writable;
    g_resError = 0;
}
static inline void SetResInfo(char** h, short id, ConstStr255Param name) {
    int fi, ei; if (!rm_owner(h, &fi, &ei)) { g_resError = resNotFound; return; }
    RMEnt* e = &g_rf[fi].e[ei]; e->id = id; e->changed = 1;
    if (name) { int len = name[0] > 31 ? 31 : name[0]; e->name[0] = (unsigned char)len; for (int k = 1; k <= len; k++) e->name[k] = name[k]; }
    g_resError = 0;
}
static inline void WriteResource(char** h) { int fi, ei; if (!rm_owner(h, &fi, &ei)) { g_resError = resNotFound; return; } g_rf[fi].e[ei].changed = 1; g_resError = 0; }   /* the fork is rewritten as a whole, by UpdateResFile */

static inline void UpdateResFile(short refNum) {                               /* rewrite the fork: every resource's data, then the map */
    if (refNum < 1 || refNum > RM_FILES || !g_rf[refNum - 1].used) { g_resError = -193; return; }
    RMFile* f = &g_rf[refNum - 1]; if (!f->writable) { g_resError = -44; return; }
    for (int i = 0; i < f->n; i++) if (!f->e[i].h && !rm_getent(refNum - 1, i)) return;       /* all data in memory first: the fork is about to be overwritten */
    /* the map */
    RMType types[RM_ENTS]; int nt = 0;
    for (int i = 0; i < f->n; i++) { int seen = 0; for (int t = 0; t < nt; t++) if (types[t] == f->e[i].type) seen = 1; if (!seen) types[nt++] = f->e[i].type; }
    unsigned tlOff = 28, refsOff = 2 + 8 * nt, namesOff = tlOff + refsOff + 12 * f->n;
    unsigned char* m = g_rmMap; rm_zero(m, namesOff + 32 * RM_ENTS < sizeof g_rmMap ? namesOff + 32 * RM_ENTS : sizeof g_rmMap);
    rm_put16(m + 24, tlOff); rm_put16(m + 28, nt ? (unsigned)(nt - 1) : 0xFFFF);
    unsigned nameLen = 0, refAt = 0; unsigned long dataPos = 0;
    for (int t = 0; t < nt; t++) {
        int cnt = 0; for (int i = 0; i < f->n; i++) if (f->e[i].type == types[t]) cnt++;
        unsigned char* te = m + tlOff + 2 + 8 * t; rm_put32(te, types[t]); rm_put16(te + 4, (unsigned)(cnt - 1)); rm_put16(te + 6, refsOff + refAt * 12);
        for (int i = 0; i < f->n; i++) if (f->e[i].type == types[t]) {
            RMEnt* e = &f->e[i]; unsigned char* r = m + tlOff + refsOff + 12 * refAt++;
            rm_put16(r, (unsigned short)e->id);
            if (e->name[0]) { rm_put16(r + 2, nameLen); m[namesOff + nameLen] = e->name[0]; rm_copy(m + namesOff + nameLen + 1, e->name + 1, e->name[0]); nameLen += 1 + e->name[0]; } else rm_put16(r + 2, 0xFFFF);
            r[4] = e->attrs; r[5] = (unsigned char)(dataPos >> 16); r[6] = (unsigned char)(dataPos >> 8); r[7] = (unsigned char)dataPos;
            dataPos += 4 + (unsigned long)g_rmSize[e->h - 1];
        }
    }
    rm_put16(m + 26, tlOff + refsOff + 12 * f->n);                      /* the name list's offset */
    unsigned long mapLen = namesOff + nameLen;
    /* the fork: header, 256-byte start, data, map */
    unsigned char hd[256]; rm_zero(hd, sizeof hd); rm_put32(hd, 256); rm_put32(hd + 4, 256 + dataPos); rm_put32(hd + 8, dataPos); rm_put32(hd + 12, mapLen);
    rm_copy(m, hd, 16);
    SetEOF(f->ref, 0); SetFPos(f->ref, 1, 0);
    long n = 256; FSWrite(f->ref, &n, hd);
    unsigned long where = 256;                                          /* where each resource's data now is: a released one is read back from here */
    for (int t = 0; t < nt; t++) for (int i = 0; i < f->n; i++) if (f->e[i].type == types[t]) {
        RMEnt* e = &f->e[i]; unsigned char lb[4]; rm_put32(lb, (unsigned long)g_rmSize[e->h - 1]);
        e->off = (long)(where + 4); e->size = g_rmSize[e->h - 1]; where += 4 + (unsigned long)g_rmSize[e->h - 1];
        n = 4; FSWrite(f->ref, &n, lb);
        n = g_rmSize[e->h - 1]; if (n > 0) FSWrite(f->ref, &n, g_rmMaster[e->h - 1]);
    }
    n = (long)mapLen; short er = FSWrite(f->ref, &n, m);
    for (int i = 0; i < f->n; i++) f->e[i].changed = 0;
    g_resError = er == 0 ? 0 : -36;
}
static inline void CloseResFile(short refNum) {
    if (refNum < 1 || refNum > RM_FILES || !g_rf[refNum - 1].used) { g_resError = -193; return; }
    int fi = refNum - 1; RMFile* f = &g_rf[fi];
    int dirty = 0; for (int i = 0; i < f->n; i++) if (f->e[i].changed) dirty = 1;
    if (dirty && f->writable) UpdateResFile(refNum);
    for (int i = 0; i < f->n; i++) { rm_freehandle(f->e[i].h); f->e[i].h = 0; }
    FSClose(f->ref); f->used = 0;
    int k = 0; for (int j = 0; j < g_rfCount; j++) if (g_rfOrder[j] != fi) g_rfOrder[k++] = g_rfOrder[j]; g_rfCount = k;
    if (g_rfCur == fi) g_rfCur = g_rfCount ? g_rfOrder[0] : -1;
}
static inline char** NewHandle(long size) { short h = rm_newhandle(size); return h ? rm_hptr(h) : 0; }
static inline void DisposeHandle(char** h) { rm_freehandle(rm_slot(h)); }
static inline long GetHandleSize(char** h) { short s = rm_slot(h); return s ? g_rmSize[s - 1] : 0; }
#endif
