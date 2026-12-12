/* hfsplus.c - read-only HFS+ driver, from Apple's TN1150 format description. See hfsplus.h. */
#include "FS/hfsplus.h"
#include "hp_casefold.inc"

static uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t be64(const uint8_t* p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }

static void hp_zero(void* d, uint32_t n) { uint8_t* a = d; while (n--) *a++ = 0; }

/* ---------- names ---------- */

static uint16_t fold(uint16_t c) {
    uint32_t lo = 0, hi = HP_CASEFOLD_COUNT;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (kHPCaseFold[mid][0] == c) return kHPCaseFold[mid][1];
        if (kHPCaseFold[mid][0] < c) lo = mid + 1; else hi = mid;
    }
    return c;
}

/* UTF-8 -> UTF-16 (host order). Returns the unit count, or -1 if it does not fit / is malformed. */
static int utf8_to_utf16(const char* s, uint16_t* out, int max) {
    int n = 0;
    const uint8_t* p = (const uint8_t*)s;
    while (*p) {
        uint32_t cp; int len;
        if (*p < 0x80) { cp = *p; len = 1; }
        else if ((*p & 0xE0) == 0xC0) { cp = *p & 0x1F; len = 2; }
        else if ((*p & 0xF0) == 0xE0) { cp = *p & 0x0F; len = 3; }
        else if ((*p & 0xF8) == 0xF0) { cp = *p & 0x07; len = 4; }
        else return -1;
        for (int i = 1; i < len; i++) { if ((p[i] & 0xC0) != 0x80) return -1; cp = (cp << 6) | (p[i] & 0x3F); }
        p += len;
        if (cp >= 0x10000) {
            if (n + 2 > max) return -1;
            cp -= 0x10000; out[n++] = (uint16_t)(0xD800 | (cp >> 10)); out[n++] = (uint16_t)(0xDC00 | (cp & 0x3FF));
        } else {
            if (n + 1 > max) return -1;
            out[n++] = (uint16_t)cp;
        }
    }
    return n;
}

/* UTF-16BE (on disk) -> UTF-8. */
static void utf16be_to_utf8(const uint8_t* in, int units, char* out, int max) {
    int o = 0;
    for (int i = 0; i < units; i++) {
        uint32_t c = be16(in + 2 * i);
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < units) {
            uint32_t d = be16(in + 2 * (i + 1));
            if (d >= 0xDC00 && d < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00); i++; }
        }
        if (c < 0x80)       { if (o + 1 >= max) break; out[o++] = (char)c; }
        else if (c < 0x800) { if (o + 2 >= max) break; out[o++] = (char)(0xC0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000){ if (o + 3 >= max) break; out[o++] = (char)(0xE0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 0x3F)); out[o++] = (char)(0x80 | (c & 0x3F)); }
        else                { if (o + 4 >= max) break; out[o++] = (char)(0xF0 | (c >> 18)); out[o++] = (char)(0x80 | ((c >> 12) & 0x3F)); out[o++] = (char)(0x80 | ((c >> 6) & 0x3F)); out[o++] = (char)(0x80 | (c & 0x3F)); }
    }
    out[o] = 0;
}

/* Compares a UTF-16 (host order) name with an on-disk UTF-16BE name. */
static int name_cmp(const uint16_t* a, int an, const uint8_t* b, int bn, bool binary) {
    int i = 0, j = 0;
    for (;;) {
        uint16_t ca = 0, cb = 0;
        while (i < an) { ca = binary ? a[i] : fold(a[i]); i++; if (binary || ca) break; ca = 0; }
        while (j < bn) { uint16_t r = be16(b + 2 * j); cb = binary ? r : fold(r); j++; if (binary || cb) break; cb = 0; }
        if (ca != cb) return ca < cb ? -1 : 1;
        if (i >= an && j >= bn) return 0;
        if (i >= an && ca == 0 && cb == 0) { /* a exhausted; b may only have ignorables left */
            int k = j; while (k < bn && !fold(be16(b + 2 * k))) k++;
            if (k >= bn) return 0;
        }
    }
}

/* ---------- forks ---------- */

static bool dev_read(HPVol* v, uint64_t off, void* buf, uint32_t len) { return v->read(v->ctx, v->base + off, buf, len) == 0; }

static void parse_fork(const uint8_t* p, HPFork* f) {
    f->logicalSize = be64(p);
    f->totalBlocks = be32(p + 12);
    for (int i = 0; i < 8; i++) { f->ext[i].start = be32(p + 16 + 8 * i); f->ext[i].count = be32(p + 20 + 8 * i); }
}

static bool bt_search_extents(HPVol* v, uint8_t forkType, uint32_t fileID, uint32_t startBlock, HPExtent out[8]);

/* Maps a block index within a fork to the volume's allocation block, and how many contiguous
 * blocks follow in the same extent. */
static bool map_block(HPVol* v, const HPFork* f, uint32_t fileID, uint8_t forkType, uint32_t fileBlock,
                      uint32_t* phys, uint32_t* run) {
    uint32_t pos = 0;
    const HPExtent* ext = f->ext;
    HPExtent more[8];
    for (int round = 0; round < 64; round++) {
        for (int i = 0; i < 8; i++) {
            if (ext[i].count == 0) break;
            if (fileBlock < pos + ext[i].count) {
                *phys = ext[i].start + (fileBlock - pos);
                *run = ext[i].count - (fileBlock - pos);
                return true;
            }
            pos += ext[i].count;
        }
        if (pos >= f->totalBlocks) return false;
        if (!bt_search_extents(v, forkType, fileID, pos, more)) return false;   /* next 8 extents */
        ext = more;
    }
    return false;
}

static bool fork_read(HPVol* v, const HPFork* f, uint32_t fileID, uint8_t forkType, uint64_t off, void* buf, uint32_t len) {
    uint8_t* dst = buf;
    while (len) {
        uint32_t fb = (uint32_t)(off / v->blockSize), within = (uint32_t)(off % v->blockSize);
        uint32_t phys, run;
        if (!map_block(v, f, fileID, forkType, fb, &phys, &run)) return false;
        uint64_t avail = (uint64_t)run * v->blockSize - within;
        uint32_t n = len < avail ? len : (uint32_t)avail;
        if (!dev_read(v, (uint64_t)phys * v->blockSize + within, dst, n)) return false;
        dst += n; off += n; len -= n;
    }
    return true;
}

/* ---------- B-trees ---------- */

typedef int (*KeyCmp)(HPVol* v, const void* want, const uint8_t* key);

static bool bt_node(HPVol* v, HPBTree* t, uint32_t n, uint8_t* buf) {
    if (n >= t->totalNodes) return false;
    return fork_read(v, &t->fork, t->fileID, 0, (uint64_t)n * t->nodeSize, buf, t->nodeSize);
}

static uint16_t rec_off(const HPBTree* t, const uint8_t* node, uint32_t i) { return be16(node + t->nodeSize - 2 * (i + 1)); }

static bool bt_init(HPVol* v, HPBTree* t) {
    uint8_t head[512];
    if (!fork_read(v, &t->fork, t->fileID, 0, 0, head, 512)) return false;
    t->depth = be16(head + 14); t->rootNode = be32(head + 16);
    t->firstLeaf = be32(head + 24); t->lastLeaf = be32(head + 28);
    t->nodeSize = be16(head + 32); t->totalNodes = be32(head + 36);
    t->leafRecords = be32(head + 20); t->freeNodes = be32(head + 40);
    t->keyCompare = head[14 + 37];
    return t->nodeSize >= 512 && t->nodeSize <= HP_MAX_NODE && (t->nodeSize & (t->nodeSize - 1)) == 0;
}

/* Finds the leaf record with the greatest key <= want. On success the leaf is in buf and *rec is
 * its index (-1 if every key in that leaf is greater, i.e. want sorts before the whole tree).
 * *exact tells whether the key matched. */
static bool bt_find(HPVol* v, HPBTree* t, uint8_t* buf, KeyCmp cmp, const void* want,
                    uint32_t* leaf, int* rec, bool* exact) {
    uint32_t n = t->rootNode;
    if (n == 0) { *leaf = 0; *rec = -1; *exact = false; return true; }   /* empty tree */
    for (int depth = 0; depth < 16; depth++) {
        if (!bt_node(v, t, n, buf)) return false;
        int kind = buf[8];
        uint32_t count = be16(buf + 10);
        int best = -1; bool eq = false;
        for (uint32_t i = 0; i < count; i++) {
            const uint8_t* key = buf + rec_off(t, buf, i);
            int c = cmp(v, want, key);
            if (c >= 0) { best = (int)i; eq = (c == 0); } else break;
        }
        if (kind == 0xFF /* -1 leaf */) { *leaf = n; *rec = best; *exact = eq; return true; }
        if (kind != 0 /* index */) return false;
        if (best < 0) best = 0;
        const uint8_t* key = buf + rec_off(t, buf, (uint32_t)best);
        uint16_t klen = be16(key);
        n = be32(key + 2 + klen);
    }
    return false;
}

/* extents-overflow key: u16 keyLength(10), u8 forkType, u8 pad, u32 fileID, u32 startBlock */
typedef struct { uint8_t forkType; uint32_t fileID, startBlock; } ExtKey;
static int ext_cmp(HPVol* v, const void* w, const uint8_t* key) {
    (void)v; const ExtKey* k = w;
    uint32_t id = be32(key + 4), sb = be32(key + 8); uint8_t ft = key[2];
    if (k->fileID != id) return k->fileID < id ? -1 : 1;
    if (k->forkType != ft) return k->forkType < ft ? -1 : 1;
    if (k->startBlock != sb) return k->startBlock < sb ? -1 : 1;
    return 0;
}

static bool bt_search_extents(HPVol* v, uint8_t forkType, uint32_t fileID, uint32_t startBlock, HPExtent out[8]) {
    ExtKey k = { forkType, fileID, startBlock };
    uint32_t leaf; int rec; bool exact;
    if (v->extents.nodeSize == 0) return false;
    if (!bt_find(v, &v->extents, v->enode, ext_cmp, &k, &leaf, &rec, &exact) || !exact || rec < 0) return false;
    const uint8_t* r = v->enode + rec_off(&v->extents, v->enode, (uint32_t)rec) + 2 + 10;
    for (int i = 0; i < 8; i++) { out[i].start = be32(r + 8 * i); out[i].count = be32(r + 8 * i + 4); }
    return true;
}

/* catalog key: u16 keyLength, u32 parentID, u16 nameLength, UniChar name[] */
typedef struct { uint32_t parent; const uint16_t* name; int len; } CatKey;
static int cat_cmp(HPVol* v, const void* w, const uint8_t* key) {
    const CatKey* k = w;
    uint32_t p = be32(key + 2);
    if (k->parent != p) return k->parent < p ? -1 : 1;
    return name_cmp(k->name, k->len, key + 8, be16(key + 6), v->caseSensitive);
}

/* ---------- catalog records ---------- */

static void parse_record(const uint8_t* key, const uint8_t* data, HPEntry* e) {
    hp_zero(e, sizeof *e);
    e->parent = be32(key + 2);
    utf16be_to_utf8(key + 8, be16(key + 6), e->name, HP_NAME_MAX);
    uint16_t type = be16(data);
    e->ownerID = be32(data + 32); e->groupID = be32(data + 36); e->mode = be16(data + 42);
    if (type == 1) {
        e->isFolder = true;
        e->valence = be32(data + 4); e->id = be32(data + 8);
        e->createDate = be32(data + 12); e->modDate = be32(data + 16);
        for (int i = 0; i < 8; i++) e->finderInfo[i] = be32(data + 48 + 4 * i);
    } else {
        e->isFolder = false;
        e->id = be32(data + 8);
        e->createDate = be32(data + 12); e->modDate = be32(data + 16);
        e->type = be32(data + 48); e->creator = be32(data + 52);
        for (int i = 0; i < 8; i++) e->finderInfo[i] = be32(data + 48 + 4 * i);
        parse_fork(data + 88, &e->dataFork);
        parse_fork(data + 168, &e->rsrcFork);
    }
}

static const uint8_t* rec_data(const HPBTree* t, const uint8_t* node, uint32_t i) {
    const uint8_t* key = node + rec_off(t, node, i);
    uint32_t klen = be16(key) + 2;
    return key + ((klen + 1) & ~1u);
}

/* ---------- public API ---------- */

bool HP_Mount(HPVol* v, HPReadFn read, void* ctx, uint64_t baseOffset) {
    hp_zero(v, sizeof *v);
    v->read = read; v->ctx = ctx; v->base = baseOffset;
    uint8_t vh[512];
    if (!dev_read(v, 1024, vh, 512)) return false;
    uint16_t sig = be16(vh), ver = be16(vh + 2);
    if (!((sig == 0x482B && ver == 4) || (sig == 0x4858 && ver == 5))) return false;   /* 'H+' v4, 'HX' v5 */
    v->caseSensitive = (sig == 0x4858);
    v->blockSize = be32(vh + 40); v->totalBlocks = be32(vh + 44);
    v->freeBlocks = be32(vh + 48); v->nextAllocation = be32(vh + 52); v->nextCatalogID = be32(vh + 64);
    v->fileCount = be32(vh + 32); v->folderCount = be32(vh + 36); v->attributes = be32(vh + 4);
    for (int i = 0; i < 512; i++) v->vh[i] = vh[i];
    parse_fork(vh + 112, &v->alloc);
    if (v->blockSize < 512 || (v->blockSize & (v->blockSize - 1))) return false;
    for (int i = 0; i < 8; i++) v->finderInfo[i] = be32(vh + 80 + 4 * i);
    parse_fork(vh + 192, &v->extents.fork); v->extents.fileID = 3;    /* extents overflow file */
    parse_fork(vh + 272, &v->catalog.fork); v->catalog.fileID = 4;    /* catalog file */
    if (v->extents.fork.logicalSize && !bt_init(v, &v->extents)) return false;
    if (!bt_init(v, &v->catalog)) return false;
    /* HFSX: the catalog header says whether names compare binary (0xBC) or folded (0xCF) */
    if (sig == 0x4858) v->caseSensitive = (v->catalog.keyCompare == 0xBC);
    return true;
}

bool HP_MountRW(HPVol* v, HPReadFn read, HPWriteFn write, void* ctx, uint64_t baseOffset) {
    if (!HP_Mount(v, read, ctx, baseOffset)) return false;
    v->write = write;
    return true;
}

uint32_t HP_BlessedFolderID(const HPVol* v) { return v->finderInfo[0]; }

bool HP_LookupChild(HPVol* v, uint32_t parent, const char* name, HPEntry* out) {
    uint16_t u[255];
    int n = utf8_to_utf16(name, u, 255);
    if (n < 0) return false;
    CatKey k = { parent, u, n };
    uint32_t leaf; int rec; bool exact;
    if (!bt_find(v, &v->catalog, v->node, cat_cmp, &k, &leaf, &rec, &exact) || !exact || rec < 0) return false;
    const uint8_t* key = v->node + rec_off(&v->catalog, v->node, (uint32_t)rec);
    uint16_t type = be16(rec_data(&v->catalog, v->node, (uint32_t)rec));
    if (type != 1 && type != 2) return false;
    parse_record(key, rec_data(&v->catalog, v->node, (uint32_t)rec), out);
    return true;
}

bool HP_GetByID(HPVol* v, uint32_t id, HPEntry* out) {
    uint16_t empty[1] = { 0 };
    CatKey k = { id, empty, 0 };
    uint32_t leaf; int rec; bool exact;
    if (!bt_find(v, &v->catalog, v->node, cat_cmp, &k, &leaf, &rec, &exact) || !exact || rec < 0) return false;
    const uint8_t* d = rec_data(&v->catalog, v->node, (uint32_t)rec);
    uint16_t type = be16(d);
    if (type != 3 && type != 4) return false;                     /* thread record: parentID + name of the item */
    uint32_t parent = be32(d + 4);
    char name[HP_NAME_MAX];
    utf16be_to_utf8(d + 10, be16(d + 8), name, HP_NAME_MAX);
    return HP_LookupChild(v, parent, name, out);
}

bool HP_LookupPath(HPVol* v, const char* path, HPEntry* out) {
    uint32_t cur = HP_ROOT_FOLDER;
    HPEntry e; hp_zero(&e, sizeof e); e.isFolder = true; e.id = HP_ROOT_FOLDER;
    while (*path) {
        while (*path == '/') path++;
        if (!*path) break;
        char comp[HP_NAME_MAX]; int n = 0;
        while (*path && *path != '/' && n < HP_NAME_MAX - 1) comp[n++] = *path++;
        comp[n] = 0;
        if (!e.isFolder) return false;
        if (!HP_LookupChild(v, cur, comp, &e)) return false;
        cur = e.id;
    }
    if (cur == HP_ROOT_FOLDER && e.name[0] == 0) HP_GetByID(v, HP_ROOT_FOLDER, &e);
    *out = e;
    return true;
}

bool HP_Enumerate(HPVol* v, uint32_t folderID, HPEnumFn fn, void* user) {
    uint16_t empty[1] = { 0 };
    CatKey k = { folderID, empty, 0 };
    uint32_t leaf; int rec; bool exact;
    if (!bt_find(v, &v->catalog, v->node, cat_cmp, &k, &leaf, &rec, &exact)) return false;
    int i = exact ? rec : rec + 1;      /* first record >= (folderID, "") */
    for (;;) {
        uint32_t count = be16(v->node + 10);
        for (; (uint32_t)i < count; i++) {
            const uint8_t* key = v->node + rec_off(&v->catalog, v->node, (uint32_t)i);
            uint32_t parent = be32(key + 2);
            if (parent > folderID) return true;
            if (parent < folderID) continue;
            const uint8_t* d = rec_data(&v->catalog, v->node, (uint32_t)i);
            uint16_t type = be16(d);
            if (type != 1 && type != 2) continue;              /* skip thread records */
            HPEntry e; parse_record(key, d, &e);
            if (!fn(user, &e)) return true;
        }
        uint32_t next = be32(v->node);                          /* fLink */
        if (next == 0) return true;
        if (!bt_node(v, &v->catalog, next, v->node)) return false;
        i = 0;
    }
}

int64_t HP_ReadFork(HPVol* v, const HPEntry* e, bool resource, uint64_t off, void* buf, uint64_t len) {
    if (e->isFolder) return -1;
    const HPFork* f = resource ? &e->rsrcFork : &e->dataFork;
    if (off >= f->logicalSize) return 0;
    if (len > f->logicalSize - off) len = f->logicalSize - off;
    uint8_t* dst = buf; uint64_t done = 0;
    while (done < len) {
        uint32_t chunk = (len - done) > 0x40000000u ? 0x40000000u : (uint32_t)(len - done);
        if (!fork_read(v, f, e->id, resource ? 0xFF : 0x00, off + done, dst + done, chunk)) return -1;
        done += chunk;
    }
    return (int64_t)done;
}

#include "hp_write.inc"
