/*
 * ResourceLib.c - the Resource Manager for ring-3 programs, as a shared library (System Folder:Extensions:ResourceLib).
 *
 * Built on the fork calls of the File Manager (HOpenRF, FSRead, FSWrite, SetEOF...) and on MemoryLib's handles, so a resource is a
 * Handle as it always was. Each process has its own instance: its own chain of open resource files. The System file is always at
 * the bottom of the chain (opened on first use), so GetResource finds the system's own resources after the program's.
 *
 * A resource file is the original format: a 16-byte header (data offset, map offset, data length, map length), the data (each
 * resource a length and its bytes), and the map (types, references, names). A file's map is read when it is opened; a resource's
 * data, and its length, when it is first asked for.
 */
#include "UserLib/MemoryLib.h"
#include "UserLib/ResourceLib.h"
#include "UserLib/SystemCalls.h"

typedef struct { OSType type; short id; unsigned char attrs; unsigned char name[32]; long off, size; Handle h; unsigned char changed; } Ent;   /* size < 0: not read yet */
typedef struct { int used; short ref; short vref; long dir; unsigned char name[32]; int n, cap; int writable; Ent* e; } RFile;

#define MAX_FILES 32
static RFile g_rf[MAX_FILES];
static int g_order[MAX_FILES], g_count;               /* the chain, most recently opened first */
static int g_cur = -1;
static short g_resError;
static int g_systemTried;

/* NewPtr's blocks are 16-aligned; the compiler cannot see that through a Ptr */
static void* vp(void* p) { return p; }
static unsigned long be32(const unsigned char* p) { return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3]; }
static unsigned be16(const unsigned char* p) { return ((unsigned)p[0] << 8) | p[1]; }
static void put32(unsigned char* p, unsigned long v) { p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v; }
static void put16(unsigned char* p, unsigned v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
static void zero(void* p, long n) { unsigned char* b = p; while (n-- > 0) *b++ = 0; }
static void copy(void* d, const void* s, long n) { unsigned char* a = d; const unsigned char* b = s; while (n-- > 0) *a++ = *b++; }

static int add_ent(RFile* f) {                                        /* room for one more entry; its index, or -1 */
    if (f->n == f->cap) {
        int cap = f->cap ? f->cap * 2 : 64;
        Ent* e = (Ent*)vp(NewPtr((Size)(cap * (int)sizeof(Ent)))); if (!e) return -1;
        if (f->e) { copy(e, f->e, f->n * (long)sizeof(Ent)); DisposePtr((Ptr)f->e); }
        f->e = e; f->cap = cap;
    }
    zero(&f->e[f->n], sizeof(Ent));
    return f->n++;
}

static int load_map(RFile* f) {                                       /* parse the fork's map into the entry table */
    unsigned char hd[16]; long n = 16, eof = 0;
    if (GetEOF(f->ref, &eof) != 0) return 0;
    if (eof == 0) return 1;                                           /* a new, empty resource fork */
    if (SetFPos(f->ref, 1, 0) != 0 || FSRead(f->ref, &n, hd) != 0 || n != 16) return 0;
    unsigned long dataOff = be32(hd), mapOff = be32(hd + 4), mapLen = be32(hd + 12);
    if (mapLen < 30 || mapOff + mapLen > (unsigned long)eof) return 0;
    unsigned char* map = (unsigned char*)NewPtr((Size)mapLen); if (!map) return 0;
    n = (long)mapLen;
    if (SetFPos(f->ref, 1, (long)mapOff) != 0 || FSRead(f->ref, &n, map) != 0 || n != (long)mapLen) { DisposePtr((Ptr)map); return 0; }
    unsigned tl = be16(map + 24), nl = be16(map + 26);
    int ntypes = (int)be16(map + tl) + 1;
    for (int t = 0; t < ntypes; t++) {
        const unsigned char* te = map + tl + 2 + 8 * t;
        OSType type = (OSType)be32(te); int cnt = (int)be16(te + 4) + 1; unsigned ro = be16(te + 6);
        for (int k = 0; k < cnt; k++) {
            const unsigned char* r = map + tl + ro + 12 * k;
            int i = add_ent(f); if (i < 0) { DisposePtr((Ptr)map); return 0; }
            Ent* e = &f->e[i];
            e->type = type; e->id = (short)be16(r); e->attrs = r[4]; e->size = -1;
            unsigned no = be16(r + 2);
            if (no != 0xFFFF) { const unsigned char* nm = map + nl + no; int len = nm[0] > 31 ? 31 : nm[0]; e->name[0] = (unsigned char)len; copy(e->name + 1, nm + 1, len); }
            e->off = (long)dataOff + (long)(((unsigned long)r[5] << 16) | ((unsigned long)r[6] << 8) | r[7]);   /* at the length word until the size is read */
        }
    }
    DisposePtr((Ptr)map);
    return 1;
}

static long ent_size(RFile* f, Ent* e) {                              /* a resource's length, read from its data on first need */
    if (e->size >= 0) return e->size;
    unsigned char lb[4]; long ln = 4;
    if (SetFPos(f->ref, 1, e->off) != 0 || FSRead(f->ref, &ln, lb) != 0 || ln != 4) return -1;
    e->size = (long)be32(lb); e->off += 4;
    return e->size;
}

static short open_file(short vRefNum, long dirID, ConstStr255Param fileName, char permission, int chain) {
    int slot = -1; for (int i = 0; i < MAX_FILES; i++) if (!g_rf[i].used) { slot = i; break; }
    if (slot < 0) { g_resError = -42; return -1; }                    /* tmfoErr */
    RFile* f = &g_rf[slot]; zero(f, sizeof *f);
    short ref = 0;
    if (HOpenRF(vRefNum, dirID, fileName, permission, &ref) != 0) { g_resError = resFNotFound; return -1; }
    f->used = 1; f->ref = ref; f->vref = vRefNum; f->dir = dirID; f->writable = permission != 1;
    for (int k = 0; k <= fileName[0] && k < 32; k++) f->name[k] = fileName[k];
    if (!load_map(f)) { FSClose(ref); if (f->e) DisposePtr((Ptr)f->e); f->used = 0; g_resError = mapReadErr; return -1; }
    if (chain) { for (int k = g_count; k > 0; k--) g_order[k] = g_order[k - 1]; g_order[0] = slot; g_count++; g_cur = slot; }
    else g_order[g_count++] = slot;                                   /* the system file: the bottom of the chain */
    g_resError = 0;
    return (short)(slot + 1);
}

static void need_system(void) {                                       /* the System file is always in the chain, below everything else */
    if (g_systemTried) return;
    g_systemTried = 1;
    short v = 0; long d = 0;
    if (LZGetSystemFolder(&v, &d) == 0) open_file(v, d, (ConstStr255Param)"\006System", 1, 0);     /* chain 0: at the bottom, and not the current file */
}

/* ---- files ---- */
short ResError(void) { return g_resError; }
short CurResFile(void) { return g_cur >= 0 ? (short)(g_cur + 1) : 0; }
void UseResFile(short refNum) { if (refNum >= 1 && refNum <= MAX_FILES && g_rf[refNum - 1].used) g_cur = refNum - 1; }
short HOpenResFile(short vRefNum, long dirID, ConstStr255Param fileName, char permission) { return open_file(vRefNum, dirID, fileName, permission, 1); }
short OpenResFile(ConstStr255Param fileName) { return open_file(LZGetBootVRef(), 2, fileName, 3, 1); }
void HCreateResFile(short vRefNum, long dirID, ConstStr255Param fileName) {
    g_resError = HCreate(vRefNum, dirID, fileName, 0x3F3F3F3F, 0x3F3F3F3F) == 0 ? 0 : -48;
}
short FSpOpenResFile(const FSSpec* spec, char permission) { return spec ? open_file(spec->vRefNum, spec->parID, spec->name, permission, 1) : -1; }
void FSpCreateResFile(const FSSpec* spec, OSType creator, OSType fileType, short scriptTag) {
    (void)scriptTag; g_resError = spec && HCreate(spec->vRefNum, spec->parID, spec->name, creator, fileType) == 0 ? 0 : -48;
}

/* ---- lookup ---- */
static short find(int fi, OSType type, short id) { RFile* f = &g_rf[fi]; for (int i = 0; i < f->n; i++) if (f->e[i].type == type && f->e[i].id == id) return (short)i; return -1; }
static Handle get_ent(int fi, int ei) {                               /* the resource's handle, read from the fork on first use */
    RFile* f = &g_rf[fi]; Ent* e = &f->e[ei];
    if (e->h) return e->h;
    long size = ent_size(f, e); if (size < 0) { g_resError = -39; return NULL; }
    Handle h = NewHandle((Size)size); if (!h) { g_resError = -108; return NULL; }
    long n = size;
    if (n > 0 && (SetFPos(f->ref, 1, e->off) != 0 || FSRead(f->ref, &n, *h) != 0)) { DisposeHandle(h); g_resError = -39; return NULL; }
    e->h = h; g_resError = 0; return h;
}
Handle Get1Resource(OSType type, short id) {
    if (g_cur < 0) { g_resError = resFNotFound; return NULL; }
    short i = find(g_cur, type, id); if (i < 0) { g_resError = resNotFound; return NULL; }
    return get_ent(g_cur, i);
}
Handle GetResource(OSType type, short id) {
    need_system();
    for (int k = 0; k < g_count; k++) { int fi = g_order[k]; if (!g_rf[fi].used) continue; short i = find(fi, type, id); if (i >= 0) return get_ent(fi, i); }
    g_resError = resNotFound; return NULL;
}
Handle GetNamedResource(OSType type, ConstStr255Param name) {
    need_system();
    for (int k = 0; k < g_count; k++) {
        int fi = g_order[k]; RFile* f = &g_rf[fi]; if (!f->used) continue;
        for (int i = 0; i < f->n; i++) if (f->e[i].type == type && f->e[i].name[0] == name[0]) {
            int same = 1; for (int c = 1; c <= name[0]; c++) if (f->e[i].name[c] != name[c]) same = 0;
            if (same) return get_ent(fi, i);
        }
    }
    g_resError = resNotFound; return NULL;
}
short Count1Resources(OSType type) { int n = 0; if (g_cur >= 0) for (int i = 0; i < g_rf[g_cur].n; i++) if (g_rf[g_cur].e[i].type == type) n++; return (short)n; }
short CountResources(OSType type) {
    need_system();
    int n = 0; for (int k = 0; k < g_count; k++) { RFile* f = &g_rf[g_order[k]]; if (!f->used) continue; for (int i = 0; i < f->n; i++) if (f->e[i].type == type) n++; }
    return (short)n;
}
Handle Get1IndResource(OSType type, short index) {
    if (g_cur < 0 || index < 1) { g_resError = resNotFound; return NULL; }
    RFile* f = &g_rf[g_cur]; int c = 0;
    for (int i = 0; i < f->n; i++) if (f->e[i].type == type && ++c == index) return get_ent(g_cur, i);
    g_resError = resNotFound; return NULL;
}
Handle GetIndResource(OSType type, short index) {
    need_system();
    int c = 0;
    for (int k = 0; k < g_count; k++) {
        int fi = g_order[k]; RFile* f = &g_rf[fi]; if (!f->used) continue;
        for (int i = 0; i < f->n; i++) if (f->e[i].type == type && ++c == index) return get_ent(fi, i);
    }
    g_resError = resNotFound; return NULL;
}
/* One entry of an open file's map, without loading its data: index is 0-based. 0 past the last entry. */
int GetResEntry(short refNum, int index, OSType* type, short* id, unsigned char* name, long* size) {
    if (refNum < 1 || refNum > MAX_FILES || !g_rf[refNum - 1].used || index < 0 || index >= g_rf[refNum - 1].n) return 0;
    RFile* f = &g_rf[refNum - 1]; Ent* e = &f->e[index];
    if (type) *type = e->type;
    if (id) *id = e->id;
    if (name) for (int k = 0; k <= e->name[0]; k++) name[k] = e->name[k];
    if (size) *size = ent_size(f, e);
    return 1;
}

static int owner(Handle h, int* fi, int* ei) {                        /* which file and entry a handle belongs to */
    if (!h) return 0;
    for (int f = 0; f < MAX_FILES; f++) if (g_rf[f].used) for (int i = 0; i < g_rf[f].n; i++) if (g_rf[f].e[i].h == h) { *fi = f; *ei = i; return 1; }
    return 0;
}
Handle LoadResource(Handle h) { int fi, ei; if (!owner(h, &fi, &ei)) { g_resError = resNotFound; return NULL; } g_resError = 0; return h; }   /* resources are read when asked for */
void GetResInfo(Handle h, short* id, OSType* type, unsigned char* name) {
    int fi, ei; if (!owner(h, &fi, &ei)) { g_resError = resNotFound; return; }
    Ent* e = &g_rf[fi].e[ei]; if (id) *id = e->id; if (type) *type = e->type; if (name) for (int k = 0; k <= e->name[0]; k++) name[k] = e->name[k]; g_resError = 0;
}
short GetResAttrs(Handle h) { int fi, ei; if (!owner(h, &fi, &ei)) { g_resError = resNotFound; return 0; } g_resError = 0; return g_rf[fi].e[ei].attrs; }
long GetResourceSizeOnDisk(Handle h) { int fi, ei; if (!owner(h, &fi, &ei)) { g_resError = resNotFound; return -1; } return ent_size(&g_rf[fi], &g_rf[fi].e[ei]); }
long SizeResource(Handle h) { return GetResourceSizeOnDisk(h); }
void ChangedResource(Handle h) { int fi, ei; if (!owner(h, &fi, &ei)) { g_resError = resNotFound; return; } g_rf[fi].e[ei].changed = 1; g_resError = 0; }
void WriteResource(Handle h) { ChangedResource(h); }                  /* the fork is rewritten as a whole, by UpdateResFile */
void ReleaseResource(Handle h) {
    int fi, ei; if (!owner(h, &fi, &ei)) { g_resError = resNotFound; return; }
    Ent* e = &g_rf[fi].e[ei]; if (!e->changed) { DisposeHandle(e->h); e->h = NULL; } g_resError = 0;
}
void AddResource(Handle data, OSType type, short id, ConstStr255Param name) {
    if (g_cur < 0) { g_resError = resFNotFound; return; }
    RFile* f = &g_rf[g_cur];
    if (!data || find(g_cur, type, id) >= 0) { g_resError = addResFailed; return; }
    int i = add_ent(f); if (i < 0) { g_resError = addResFailed; return; }
    Ent* e = &f->e[i]; e->type = type; e->id = id; e->h = data; e->changed = 1; e->size = GetHandleSize(data);
    if (name) { int len = name[0] > 31 ? 31 : name[0]; e->name[0] = (unsigned char)len; for (int k = 1; k <= len; k++) e->name[k] = name[k]; }
    g_resError = 0;
}
void RemoveResource(Handle h) {
    int fi, ei; if (!owner(h, &fi, &ei)) { g_resError = rmvResFailed; return; }
    RFile* f = &g_rf[fi]; f->e[ei].h = NULL;
    for (int i = ei; i < f->n - 1; i++) f->e[i] = f->e[i + 1];
    f->n--; g_resError = 0;
}
void SetResInfo(Handle h, short id, ConstStr255Param name) {
    int fi, ei; if (!owner(h, &fi, &ei)) { g_resError = resNotFound; return; }
    Ent* e = &g_rf[fi].e[ei]; e->id = id; e->changed = 1;
    if (name) { int len = name[0] > 31 ? 31 : name[0]; e->name[0] = (unsigned char)len; for (int k = 1; k <= len; k++) e->name[k] = name[k]; }
    g_resError = 0;
}

void UpdateResFile(short refNum) {                                    /* rewrite the fork: every resource's data, then the map */
    if (refNum < 1 || refNum > MAX_FILES || !g_rf[refNum - 1].used) { g_resError = -193; return; }
    RFile* f = &g_rf[refNum - 1]; if (!f->writable) { g_resError = -44; return; }
    for (int i = 0; i < f->n; i++) if (!f->e[i].h && !get_ent(refNum - 1, i)) return;      /* all data in memory first: the fork is about to be overwritten */
    OSType* types = (OSType*)vp(NewPtr((Size)((f->n + 1) * (int)sizeof(OSType)))); if (!types) { g_resError = -108; return; }
    int nt = 0;
    for (int i = 0; i < f->n; i++) { int seen = 0; for (int t = 0; t < nt; t++) if (types[t] == f->e[i].type) seen = 1; if (!seen) types[nt++] = f->e[i].type; }
    unsigned long namesLen = 0; for (int i = 0; i < f->n; i++) if (f->e[i].name[0]) namesLen += 1 + f->e[i].name[0];
    unsigned tlOff = 28, refsOff = 2 + 8 * nt, namesOff = tlOff + refsOff + 12 * f->n;
    unsigned long mapCap = namesOff + namesLen;
    unsigned char* m = (unsigned char*)NewPtr((Size)mapCap); if (!m) { DisposePtr((Ptr)types); g_resError = -108; return; }
    zero(m, (long)mapCap);
    put16(m + 24, tlOff); put16(m + 28, nt ? (unsigned)(nt - 1) : 0xFFFF);
    unsigned nameLen = 0, refAt = 0; unsigned long dataPos = 0;
    for (int t = 0; t < nt; t++) {
        int cnt = 0; for (int i = 0; i < f->n; i++) if (f->e[i].type == types[t]) cnt++;
        unsigned char* te = m + tlOff + 2 + 8 * t; put32(te, types[t]); put16(te + 4, (unsigned)(cnt - 1)); put16(te + 6, refsOff + refAt * 12);
        for (int i = 0; i < f->n; i++) if (f->e[i].type == types[t]) {
            Ent* e = &f->e[i]; unsigned char* r = m + tlOff + refsOff + 12 * refAt++;
            put16(r, (unsigned short)e->id);
            if (e->name[0]) { put16(r + 2, nameLen); m[namesOff + nameLen] = e->name[0]; copy(m + namesOff + nameLen + 1, e->name + 1, e->name[0]); nameLen += 1 + e->name[0]; } else put16(r + 2, 0xFFFF);
            r[4] = e->attrs; r[5] = (unsigned char)(dataPos >> 16); r[6] = (unsigned char)(dataPos >> 8); r[7] = (unsigned char)dataPos;
            dataPos += 4 + (unsigned long)GetHandleSize(e->h);
        }
    }
    put16(m + 26, tlOff + refsOff + 12 * f->n);                       /* the name list's offset */
    unsigned long mapLen = namesOff + nameLen;
    unsigned char hd[256]; zero(hd, sizeof hd); put32(hd, 256); put32(hd + 4, 256 + dataPos); put32(hd + 8, dataPos); put32(hd + 12, mapLen);
    copy(m, hd, 16);
    SetEOF(f->ref, 0); SetFPos(f->ref, 1, 0);
    long n = 256; FSWrite(f->ref, &n, hd);
    unsigned long wpos = 256;
    for (int t = 0; t < nt; t++) for (int i = 0; i < f->n; i++) if (f->e[i].type == types[t]) {
        Ent* e = &f->e[i]; unsigned char lb[4]; long sz = GetHandleSize(e->h); put32(lb, (unsigned long)sz);
        n = 4; FSWrite(f->ref, &n, lb);
        n = sz; if (n > 0) FSWrite(f->ref, &n, *e->h);
        e->size = sz; e->off = (long)(wpos + 4); wpos += 4 + (unsigned long)sz;       /* where its data now is, should it be released and read again */
    }
    n = (long)mapLen; short er = FSWrite(f->ref, &n, m);
    for (int i = 0; i < f->n; i++) f->e[i].changed = 0;
    DisposePtr((Ptr)m); DisposePtr((Ptr)types);
    g_resError = er == 0 ? 0 : -36;
}
void CloseResFile(short refNum) {
    if (refNum < 1 || refNum > MAX_FILES || !g_rf[refNum - 1].used) { g_resError = -193; return; }
    int fi = refNum - 1; RFile* f = &g_rf[fi];
    int dirty = 0; for (int i = 0; i < f->n; i++) if (f->e[i].changed) dirty = 1;
    if (dirty && f->writable) UpdateResFile(refNum);
    for (int i = 0; i < f->n; i++) if (f->e[i].h) { DisposeHandle(f->e[i].h); f->e[i].h = NULL; }
    FSClose(f->ref); if (f->e) DisposePtr((Ptr)f->e); f->e = NULL; f->n = f->cap = 0; f->used = 0;
    int k = 0; for (int j = 0; j < g_count; j++) if (g_order[j] != fi) g_order[k++] = g_order[j]; g_count = k;
    if (g_cur == fi) g_cur = g_count ? g_order[0] : -1;
    g_resError = 0;
}
