/* hp_write.inc - the write half of the HFS+ driver; included at the end of hfsplus.c, which it shares its
 * helpers with. From Apple's TN1150 format description. See hfsplus.h for the contract.
 *
 * Layout of this file: byte helpers, the allocation bitmap, fork extents (load, store, resize), the generic
 * B-tree editor (insert with node splits, delete with node removal and root collapse), then the catalog
 * operations that the public calls are made of. Everything is single-threaded and not re-entrant: it uses the
 * volume's scratch nodes (node, enode, wa, wb, wc). */

static void put16(uint8_t* p, uint16_t x) { p[0] = (uint8_t)(x >> 8); p[1] = (uint8_t)x; }
static void put32(uint8_t* p, uint32_t x) { put16(p, (uint16_t)(x >> 16)); put16(p + 2, (uint16_t)x); }
static void put64(uint8_t* p, uint64_t x) { put32(p, (uint32_t)(x >> 32)); put32(p + 4, (uint32_t)x); }

static void hp_copy(void* d, const void* s, uint32_t n) { uint8_t* a = d; const uint8_t* b = s; while (n--) *a++ = *b++; }
static void hp_move(void* d, const void* s, uint32_t n) {
    uint8_t* a = d; const uint8_t* b = s;
    if (a < b) { while (n--) *a++ = *b++; }
    else { a += n; b += n; while (n--) *--a = *--b; }
}

static bool dev_write(HPVol* v, uint64_t off, const void* buf, uint32_t len) {
    return v->write && v->write(v->ctx, v->base + off, buf, len) == 0;
}

/* Where the volume header sits: 1024 bytes in, and (the backup) 1024 bytes before the end of the volume. */
static void vh_store(HPVol* v) {
    put32(v->vh + 4, v->attributes);
    put32(v->vh + 20, v->now);
    put32(v->vh + 32, v->fileCount); put32(v->vh + 36, v->folderCount);
    put32(v->vh + 48, v->freeBlocks); put32(v->vh + 52, v->nextAllocation);
    put32(v->vh + 64, v->nextCatalogID);
    put32(v->vh + 68, be32(v->vh + 68) + 1);                                    /* writeCount */
    for (int i = 0; i < 8; i++) put32(v->vh + 80 + 4 * i, v->finderInfo[i]);    /* the volume's Finder info: [0] the System Folder, [1] the first open window */
    static const int kForkAt[3] = { 112, 192, 272 };
    const HPFork* f[3] = { &v->alloc, &v->extents.fork, &v->catalog.fork };
    for (int i = 0; i < 3; i++) {
        uint8_t* p = v->vh + kForkAt[i];
        put64(p, f[i]->logicalSize); put32(p + 12, f[i]->totalBlocks);
        for (int k = 0; k < 8; k++) { put32(p + 16 + 8 * k, f[i]->ext[k].start); put32(p + 20 + 8 * k, f[i]->ext[k].count); }
    }
}

static int vh_write(HPVol* v) {
    vh_store(v);
    if (!dev_write(v, 1024, v->vh, 512)) return HP_E_IO;
    if (!dev_write(v, (uint64_t)v->totalBlocks * v->blockSize - 1024, v->vh, 512)) return HP_E_IO;
    return HP_OK;
}

/* The first change after a flush marks the volume "not cleanly unmounted" on the device, so a crash shows. */
static int touch(HPVol* v) {
    if (!v->write) return HP_E_READONLY;
    if (v->mutating) return HP_OK;
    v->attributes &= ~0x100u;
    v->mutating = true;
    return vh_write(v);
}

int HP_SetVolumeFinderWord(HPVol* v, int index, uint32_t value) {
    if (index < 0 || index > 7) return HP_E_IO;
    if (v->finderInfo[index] == value) return HP_OK;
    int e = touch(v);
    if (e != HP_OK) return e;
    v->finderInfo[index] = value;
    return HP_OK;
}

int HP_Flush(HPVol* v) {
    if (!v->write) return HP_E_READONLY;
    if (!v->mutating) return HP_OK;
    v->attributes |= 0x100u;
    int e = vh_write(v);
    if (e == HP_OK) v->mutating = false;
    return e;
}

/* ---------- writing a fork's bytes (within blocks it already owns) ---------- */

static bool fork_write(HPVol* v, const HPFork* f, uint32_t fileID, uint8_t forkType, uint64_t off, const void* buf, uint32_t len) {
    const uint8_t* src = buf;
    while (len) {
        uint32_t fb = (uint32_t)(off / v->blockSize), within = (uint32_t)(off % v->blockSize);
        uint32_t phys, run;
        if (!map_block(v, f, fileID, forkType, fb, &phys, &run)) return false;
        uint64_t avail = (uint64_t)run * v->blockSize - within;
        uint32_t n = len < avail ? len : (uint32_t)avail;
        if (!dev_write(v, (uint64_t)phys * v->blockSize + within, src, n)) return false;
        src += n; off += n; len -= n;
    }
    return true;
}

static bool fork_zero(HPVol* v, const HPFork* f, uint32_t fileID, uint8_t forkType, uint64_t from, uint64_t to) {
    uint8_t z[512]; hp_zero(z, sizeof z);
    while (from < to) {
        uint64_t n = to - from; if (n > sizeof z) n = sizeof z;
        if (!fork_write(v, f, fileID, forkType, from, z, (uint32_t)n)) return false;
        from += n;
    }
    return true;
}

/* ---------- the allocation bitmap ---------- */

/* Marks blocks [start, start+count) used or free in the bitmap file (bit i of byte i/8, most significant first). */
static bool bm_mark(HPVol* v, uint32_t start, uint32_t count, bool used) {
    uint8_t buf[512];
    while (count) {
        uint32_t byte = start / 8, chunk = byte & ~511u;                         /* the 512-byte piece of the bitmap holding it */
        if (!fork_read(v, &v->alloc, 6, 0, chunk, buf, 512)) return false;
        uint32_t base = chunk * 8;
        while (count && start < base + 4096) {
            uint32_t bit = start - base;
            if (used) buf[bit / 8] |= (uint8_t)(0x80 >> (bit % 8)); else buf[bit / 8] &= (uint8_t)~(0x80 >> (bit % 8));
            start++; count--;
        }
        if (!fork_write(v, &v->alloc, 6, 0, chunk, buf, 512)) return false;
    }
    return true;
}

static bool bm_is_free(HPVol* v, uint32_t block) {
    uint8_t b;
    if (block >= v->totalBlocks || !fork_read(v, &v->alloc, 6, 0, block / 8, &b, 1)) return false;
    return !(b & (0x80 >> (block % 8)));
}

/* Length of the run of free blocks starting at `block`, up to `limit`. */
static uint32_t bm_free_run(HPVol* v, uint32_t block, uint32_t limit) {
    uint8_t buf[512]; uint32_t n = 0, loaded = 0xFFFFFFFFu;
    while (n < limit && block < v->totalBlocks) {
        uint32_t chunk = (block / 8) & ~511u;
        if (chunk != loaded) { if (!fork_read(v, &v->alloc, 6, 0, chunk, buf, 512)) break; loaded = chunk; }
        uint32_t bit = block - chunk * 8;
        if (buf[bit / 8] & (0x80 >> (bit % 8))) break;
        block++; n++;
    }
    return n;
}

/* Finds free blocks: a run of `want` if there is one (first fit from the allocation pointer, wrapping), else the
 * first free run of any length. Marks what it returns used. */
static bool alloc_blocks(HPVol* v, uint32_t want, uint32_t* start, uint32_t* got) {
    uint32_t total = v->totalBlocks;
    for (int pass = 0; pass < 2; pass++) {
        uint32_t from = v->nextAllocation < total ? v->nextAllocation : 0, seen = 0;
        while (seen < total) {
            uint32_t b = from + seen; if (b >= total) b -= total;
            uint32_t run = bm_free_run(v, b, pass == 0 ? want : 1);
            if (run == 0) { seen++; continue; }
            if (pass == 0 && run < want) { seen += run; continue; }
            run = bm_free_run(v, b, want);
            if (b + run > total) run = total - b;
            if (!bm_mark(v, b, run, true)) return false;
            v->freeBlocks -= run;
            v->nextAllocation = b + run < total ? b + run : 0;
            *start = b; *got = run;
            return true;
        }
    }
    return false;
}

static bool free_blocks(HPVol* v, uint32_t start, uint32_t count) {
    if (!bm_mark(v, start, count, false)) return false;
    v->freeBlocks += count;
    return true;
}

/* ---------- a fork's extents: all of them in memory, written back after a change ---------- */

typedef struct { uint32_t n; HPExtent e[HP_MAX_EXTENTS]; } ExtList;

/* The extents-overflow record for (fork, fileID) whose first block is startBlock: its 8 extents. */
static bool ext_load(HPVol* v, const HPFork* f, uint32_t fileID, uint8_t ft, ExtList* L) {
    L->n = 0;
    uint32_t sum = 0; HPExtent grp[8];
    for (int i = 0; i < 8; i++) { if (!f->ext[i].count) break; L->e[L->n++] = f->ext[i]; sum += f->ext[i].count; }
    while (sum < f->totalBlocks) {
        if (!bt_search_extents(v, ft, fileID, sum, grp)) return false;
        uint32_t before = sum;
        for (int i = 0; i < 8 && grp[i].count; i++) {
            if (L->n >= HP_MAX_EXTENTS) return false;
            L->e[L->n++] = grp[i]; sum += grp[i].count;
        }
        if (sum == before) return false;
    }
    return true;
}

static int bt_insert_rec(HPVol* v, HPBTree* t, const uint8_t* rec, uint32_t rlen);
static int bt_delete_key(HPVol* v, HPBTree* t, const uint8_t* key);
static int bt_reserve(HPVol* v, HPBTree* t, uint32_t n);

static void ext_key(uint8_t* k, uint8_t ft, uint32_t fileID, uint32_t startBlock) {
    put16(k, 10); k[2] = ft; k[3] = 0; put32(k + 4, fileID); put32(k + 8, startBlock);
}

/* Writes the list back: the first 8 extents into the fork, the rest as overflow records (replacing any that were there). */
static int ext_store(HPVol* v, HPFork* f, uint32_t fileID, uint8_t ft, const ExtList* L) {
    if (L->n > 8 && v->extents.nodeSize) {                                      /* room for the overflow records first: nothing is changed if there is none */
        int e = bt_reserve(v, &v->extents, 2 * ((uint32_t)v->extents.depth + 2) + (L->n - 8) / 8);
        if (e != HP_OK) return e;
    }
    /* drop the overflow records the fork has now */
    HPExtent old[8]; uint32_t sum = 0;
    for (int i = 0; i < 8; i++) sum += f->ext[i].count;
    while (sum < f->totalBlocks) {
        if (!bt_search_extents(v, ft, fileID, sum, old)) break;
        uint8_t k[12]; ext_key(k, ft, fileID, sum);
        uint32_t add = 0; for (int i = 0; i < 8; i++) add += old[i].count;
        if (bt_delete_key(v, &v->extents, k) != HP_OK) return HP_E_IO;
        if (!add) break;
        sum += add;
    }
    for (int i = 0; i < 8; i++) { if (i < (int)L->n) f->ext[i] = L->e[i]; else { f->ext[i].start = 0; f->ext[i].count = 0; } }
    uint32_t pos = 0; for (uint32_t i = 0; i < L->n && i < 8; i++) pos += L->e[i].count;
    for (uint32_t i = 8; i < L->n; i += 8) {
        uint8_t rec[12 + 64]; ext_key(rec, ft, fileID, pos);
        uint32_t add = 0;
        for (uint32_t k = 0; k < 8; k++) {
            uint32_t s = 0, c = 0;
            if (i + k < L->n) { s = L->e[i + k].start; c = L->e[i + k].count; add += c; }
            put32(rec + 12 + 8 * k, s); put32(rec + 16 + 8 * k, c);
        }
        int e = bt_insert_rec(v, &v->extents, rec, sizeof rec);
        if (e != HP_OK) return e;
        pos += add;
    }
    return HP_OK;
}

/* Makes the fork exactly `blocks` allocation blocks long: extends the last extent when the blocks after it are
 * free, else takes new runs; or frees from the end. The caller stores the fork (record or volume header). */
static int fork_resize_in(HPVol* v, HPFork* f, uint32_t fileID, uint8_t ft, uint32_t blocks, ExtList* lp);
static int fork_resize(HPVol* v, HPFork* f, uint32_t fileID, uint8_t ft, uint32_t blocks) {
    if (blocks == f->totalBlocks) return HP_OK;
    /* Growing the extents B-tree resizes its own fork from inside ext_store: one list per nesting level. */
    static ExtList lists[2];
    static int level;
    if (level >= 2) return HP_E_NOSPACE;
    ExtList* lp = &lists[level];
    level++;
    int r = fork_resize_in(v, f, fileID, ft, blocks, lp);
    level--;
    return r;
}

static int fork_resize_in(HPVol* v, HPFork* f, uint32_t fileID, uint8_t ft, uint32_t blocks, ExtList* list) {
    if (!ext_load(v, f, fileID, ft, list)) return HP_E_IO;
    if (blocks > f->totalBlocks) {
        if (blocks - f->totalBlocks > v->freeBlocks) return HP_E_NOSPACE;
        uint32_t need = blocks - f->totalBlocks, origN = list->n, origLast = list->n ? list->e[list->n - 1].count : 0;
        int fail = HP_OK;
        while (need && fail == HP_OK) {
            uint32_t got = 0, start = 0;
            if (list->n) {                                        /* grow in place when the neighbour is free */
                HPExtent* last = &list->e[list->n - 1];
                uint32_t after = last->start + last->count;
                if (after < v->totalBlocks && bm_is_free(v, after)) {
                    got = bm_free_run(v, after, need);
                    if (got && bm_mark(v, after, got, true)) { v->freeBlocks -= got; last->count += got; need -= got; continue; }
                }
            }
            if (list->n >= HP_MAX_EXTENTS) { fail = HP_E_NOSPACE; break; }
            if (!alloc_blocks(v, need, &start, &got)) { fail = HP_E_NOSPACE; break; }
            list->e[list->n].start = start; list->e[list->n].count = got; list->n++;
            need -= got;
        }
        if (fail != HP_OK) {                                     /* give back what this call took */
            for (uint32_t i = origN; i < list->n; i++) free_blocks(v, list->e[i].start, list->e[i].count);
            if (origN && list->e[origN - 1].count > origLast) free_blocks(v, list->e[origN - 1].start + origLast, list->e[origN - 1].count - origLast);
            return fail;
        }
    } else {
        uint32_t drop = f->totalBlocks - blocks;
        while (drop && list->n) {
            HPExtent* last = &list->e[list->n - 1];
            uint32_t take = last->count < drop ? last->count : drop;
            if (!free_blocks(v, last->start + last->count - take, take)) return HP_E_IO;
            last->count -= take; drop -= take;
            if (last->count == 0) list->n--;
        }
    }
    int e = ext_store(v, f, fileID, ft, list);
    if (e != HP_OK) {
        if (blocks > f->totalBlocks) {                                           /* growth that could not be recorded is given back */
            uint32_t have = 0;
            for (uint32_t i = 0; i < list->n; i++) have += list->e[i].count;
            uint32_t surplus = have - f->totalBlocks;
            while (surplus && list->n) {
                HPExtent* last = &list->e[list->n - 1];
                uint32_t take = last->count < surplus ? last->count : surplus;
                free_blocks(v, last->start + last->count - take, take);
                last->count -= take; surplus -= take;
                if (last->count == 0) list->n--;
            }
        }
        return e;
    }
    f->totalBlocks = blocks;
    return HP_OK;
}

/* ---------- the B-tree editor ---------- */

static bool bt_write_node(HPVol* v, HPBTree* t, uint32_t n, const uint8_t* buf) {
    return fork_write(v, &t->fork, t->fileID, 0, (uint64_t)n * t->nodeSize, buf, t->nodeSize);
}

static uint32_t node_cnt(const uint8_t* n) { return be16(n + 10); }
static uint32_t node_off(const HPBTree* t, const uint8_t* n, uint32_t i) { return be16(n + t->nodeSize - 2 * (i + 1)); }
static void node_set_off(const HPBTree* t, uint8_t* n, uint32_t i, uint32_t x) { put16(n + t->nodeSize - 2 * (i + 1), (uint16_t)x); }
static uint32_t node_rec_len(const HPBTree* t, const uint8_t* n, uint32_t i) { return node_off(t, n, i + 1) - node_off(t, n, i); }
static uint32_t node_free(const HPBTree* t, const uint8_t* n) {
    uint32_t c = node_cnt(n);
    return t->nodeSize - 2 * (c + 1) - node_off(t, n, c);
}
static uint32_t key_total(const uint8_t* key) { return be16(key) + 2u; }                     /* length field + the key itself */
static uint32_t rec_data_off(const uint8_t* rec) { return (key_total(rec) + 1) & ~1u; }

static void node_insert(const HPBTree* t, uint8_t* n, uint32_t pos, const uint8_t* rec, uint32_t len) {
    uint32_t c = node_cnt(n), at = node_off(t, n, pos), end = node_off(t, n, c);
    hp_move(n + at + len, n + at, end - at);
    hp_copy(n + at, rec, len);
    for (uint32_t i = c + 1; i > pos; i--) node_set_off(t, n, i, node_off(t, n, i - 1) + len);
    node_set_off(t, n, pos, at);
    put16(n + 10, (uint16_t)(c + 1));
}

static void node_remove(const HPBTree* t, uint8_t* n, uint32_t idx) {
    uint32_t c = node_cnt(n), at = node_off(t, n, idx), next = node_off(t, n, idx + 1), len = next - at, end = node_off(t, n, c);
    hp_move(n + at, n + next, end - next);
    for (uint32_t i = idx; i < c; i++) node_set_off(t, n, i, node_off(t, n, i + 1) - len);
    put16(n + 10, (uint16_t)(c - 1));
}

/* Compares two on-disk keys of the tree. */
static int key_cmp(HPVol* v, const HPBTree* t, const uint8_t* a, const uint8_t* b) {
    if (t == &v->catalog) {
        uint32_t pa = be32(a + 2), pb = be32(b + 2);
        if (pa != pb) return pa < pb ? -1 : 1;
        uint16_t host[255]; int an = be16(a + 6); if (an > 255) an = 255;
        for (int i = 0; i < an; i++) host[i] = be16(a + 8 + 2 * i);
        return name_cmp(host, an, b + 8, be16(b + 6), v->caseSensitive);
    }
    ExtKey k = { a[2], be32(a + 4), be32(a + 8) };
    return ext_cmp(v, &k, b);
}

static int bt_sync_header(HPVol* v, HPBTree* t) {
    uint8_t* h = v->wc;
    if (!bt_node(v, t, 0, h)) return HP_E_IO;
    put16(h + 14, (uint16_t)t->depth); put32(h + 16, t->rootNode); put32(h + 20, t->leafRecords);
    put32(h + 24, t->firstLeaf); put32(h + 28, t->lastLeaf);
    put32(h + 36, t->totalNodes); put32(h + 40, t->freeNodes);
    return bt_write_node(v, t, 0, h) ? HP_OK : HP_E_IO;
}

/* The map record of the header node: which nodes are in use. */
static bool bt_map(const HPBTree* t, uint8_t* h, uint32_t* at, uint32_t* len) {
    if (node_cnt(h) < 3) return false;
    *at = node_off(t, h, 2); *len = node_off(t, h, 3) - *at;
    return true;
}

/* Gives the tree's file more nodes (a clump of 16). */
static int bt_grow(HPVol* v, HPBTree* t) {
    uint32_t bpn = t->nodeSize >= v->blockSize ? t->nodeSize / v->blockSize : 1;       /* blocks per node */
    uint32_t add = 16 * bpn;
    uint32_t newBlocks = t->fork.totalBlocks + add;
    uint32_t newNodes = (uint32_t)((uint64_t)newBlocks * v->blockSize / t->nodeSize);
    uint8_t* h = v->wc; uint32_t at, len;
    if (!bt_node(v, t, 0, h) || !bt_map(t, h, &at, &len)) return HP_E_IO;
    if (newNodes > len * 8) return HP_E_NOSPACE;                                          /* the header's map is full */
    int e = fork_resize(v, &t->fork, t->fileID, 0, newBlocks);
    if (e != HP_OK) return e;
    t->fork.logicalSize = (uint64_t)newBlocks * v->blockSize;
    if (!fork_zero(v, &t->fork, t->fileID, 0, (uint64_t)t->totalNodes * t->nodeSize, (uint64_t)newNodes * t->nodeSize)) return HP_E_IO;   /* the new nodes start erased */
    t->freeNodes += newNodes - t->totalNodes; t->totalNodes = newNodes;
    return HP_OK;
}

static int bt_alloc_node(HPVol* v, HPBTree* t, uint32_t* out) {
    for (int tries = 0; tries < 2; tries++) {
        uint8_t* h = v->wc; uint32_t at, len;
        if (!bt_node(v, t, 0, h) || !bt_map(t, h, &at, &len)) return HP_E_IO;
        for (uint32_t n = 0; n < t->totalNodes && n < len * 8; n++) {
            if (h[at + n / 8] & (0x80 >> (n % 8))) continue;
            h[at + n / 8] |= (uint8_t)(0x80 >> (n % 8));
            if (!bt_write_node(v, t, 0, h)) return HP_E_IO;
            t->freeNodes--; *out = n;
            return HP_OK;
        }
        int e = bt_grow(v, t);
        if (e != HP_OK) return e;
    }
    return HP_E_NOSPACE;
}

static int bt_free_node(HPVol* v, HPBTree* t, uint32_t n) {
    uint8_t* h = v->wc; uint32_t at, len;
    if (!bt_node(v, t, 0, h) || !bt_map(t, h, &at, &len) || n >= len * 8) return HP_E_IO;
    h[at + n / 8] &= (uint8_t)~(0x80 >> (n % 8));
    if (!bt_write_node(v, t, 0, h)) return HP_E_IO;
    hp_zero(h, t->nodeSize);                                                  /* an unused node is all zeros */
    if (!bt_write_node(v, t, n, h)) return HP_E_IO;
    t->freeNodes++;
    return HP_OK;
}

/* Makes sure the tree has `n` free nodes before a change that needs several (a record can split a node at every level):
 * a change that ran out part-way would leave a half-made item. */
static int bt_reserve(HPVol* v, HPBTree* t, uint32_t n) {
    while (t->freeNodes < n) {
        int e = bt_grow(v, t);
        if (e != HP_OK) return e;
    }
    return HP_OK;
}

typedef struct { uint32_t node; int idx; } PathEnt;
#define BT_MAX_DEPTH 10

/* Descends to the leaf for `key`. path[] gets the index node and the record taken at each level above the leaf;
 * the leaf lands in buf; *leaf is its number, *pos the index of the last record <= key (-1 if none). */
static int bt_descend(HPVol* v, HPBTree* t, const uint8_t* key, PathEnt* path, int* nlev, uint8_t* buf, uint32_t* leaf, int* pos, bool* exact) {
    uint32_t n = t->rootNode; *nlev = 0;
    for (int guard = 0; guard < BT_MAX_DEPTH; guard++) {
        if (!bt_node(v, t, n, buf)) return HP_E_IO;
        uint32_t cnt = node_cnt(buf);
        int best = -1; bool eq = false;
        for (uint32_t i = 0; i < cnt; i++) {
            int c = key_cmp(v, t, key, buf + node_off(t, buf, i));
            if (c >= 0) { best = (int)i; eq = (c == 0); } else break;
        }
        if (buf[8] == 0xFF) { *leaf = n; *pos = best; *exact = eq; return HP_OK; }
        if (buf[8] != 0 || cnt == 0) return HP_E_IO;
        if (best < 0) best = 0;
        path[(*nlev)++] = (PathEnt){ n, best };
        const uint8_t* r = buf + node_off(t, buf, (uint32_t)best);
        n = be32(r + rec_data_off(r));
    }
    return HP_E_IO;
}

static int bt_insert_into(HPVol* v, HPBTree* t, PathEnt* path, int nlev, uint32_t node, uint32_t pos, const uint8_t* rec, uint32_t rlen);

/* After the first record of a node changed to `key`, the index record that stands for the node in its parent must
 * carry that key (and so up the tree while the node is its parent's first child). Called when the edit is done, so the
 * path is found afresh: `level` is how many ancestors the node has. A key of another length is put in as a new index
 * record (which can split the parent). */
static int bt_fix_after(HPVol* v, HPBTree* t, int level, const uint8_t* key) {
    uint8_t nk[520]; uint32_t kl = key_total(key);
    if (kl > sizeof nk) return HP_E_INVAL;
    hp_copy(nk, key, kl);
    PathEnt path[BT_MAX_DEPTH]; int nlev, pos; uint32_t leaf; bool exact;
    int e = bt_descend(v, t, nk, path, &nlev, v->wb, &leaf, &pos, &exact);
    if (e != HP_OK) return e;
    if (level > nlev) level = nlev;
    for (int lev = level - 1; lev >= 0; lev--) {
        uint8_t* P = v->wa;
        if (!bt_node(v, t, path[lev].node, P)) return HP_E_IO;
        uint32_t idx = (uint32_t)path[lev].idx;
        uint8_t* r = P + node_off(t, P, idx);
        if (key_total(r) == kl) {
            bool same = true; for (uint32_t i = 0; i < kl; i++) if (r[i] != nk[i]) same = false;
            if (same) return HP_OK;
            hp_copy(r, nk, kl);
            if (!bt_write_node(v, t, path[lev].node, P)) return HP_E_IO;
        } else {
            uint32_t child = be32(r + rec_data_off(r)), pad = kl & 1, ilen = kl + pad + 4;
            node_remove(t, P, idx);
            hp_copy(v->ik, nk, kl); if (pad) v->ik[kl] = 0; put32(v->ik + kl + pad, child);
            if (node_free(t, P) >= ilen + 2) {
                node_insert(t, P, idx, v->ik, ilen);
                if (!bt_write_node(v, t, path[lev].node, P)) return HP_E_IO;
            } else {
                if (!bt_write_node(v, t, path[lev].node, P)) return HP_E_IO;
                e = bt_insert_into(v, t, path, lev, path[lev].node, idx, v->ik, ilen);
                if (e != HP_OK) return e;
            }
        }
        if (idx != 0) return HP_OK;
    }
    return HP_OK;
}

/* Record j of a node after a new record is put in at pos (the logical list a split divides). */
static const uint8_t* split_rec(const HPBTree* t, const uint8_t* A, uint32_t pos, const uint8_t* rec, uint32_t rlen, uint32_t j, uint32_t* len) {
    if (j == pos) { *len = rlen; return rec; }
    uint32_t o = j < pos ? j : j - 1;
    *len = node_rec_len(t, A, o);
    return A + node_off(t, A, o);
}

/* Puts a record into a node at pos. When the node is full it splits, and the new node's index record goes into the
 * parent the same way (so this loops upward, a new root at the top if need be). */
static int bt_insert_into(HPVol* v, HPBTree* t, PathEnt* path, int nlev, uint32_t node, uint32_t pos, const uint8_t* rec, uint32_t rlen) {
    uint8_t* A = v->wa; uint8_t* B = v->wb; uint8_t* C = v->wc;
    const uint8_t* cur = rec; uint32_t curlen = rlen;
    for (;;) {
        if (!bt_node(v, t, node, A)) return HP_E_IO;
        uint32_t cnt = node_cnt(A);
        if (node_free(t, A) >= curlen + 2) {
            node_insert(t, A, pos, cur, curlen);
            return bt_write_node(v, t, node, A) ? HP_OK : HP_E_IO;
        }
        /* split: the records, the new one in place, go half to this node and half to a new one */
        uint32_t total = cnt + 1, cap = t->nodeSize - 14 - 2, all = 0, len;
        for (uint32_t j = 0; j < total; j++) { split_rec(t, A, pos, cur, curlen, j, &len); all += len + 2; }
        uint32_t s = 1, acc; split_rec(t, A, pos, cur, curlen, 0, &len); acc = len + 2;
        while (s < total - 1 && acc < all / 2) { split_rec(t, A, pos, cur, curlen, s, &len); acc += len + 2; s++; }
        if (acc > cap || all - acc > cap) return HP_E_INVAL;
        uint32_t newNode; int e = bt_alloc_node(v, t, &newNode);
        if (e != HP_OK) return e;
        uint32_t oldF = be32(A), oldB = be32(A + 4); uint8_t kind = A[8], height = A[9];
        for (int side = 0; side < 2; side++) {                                  /* right half -> B, left half -> C */
            uint8_t* D = side ? B : C; uint32_t from = side ? s : 0, to = side ? total : s, o = 14;
            hp_zero(D, t->nodeSize);
            D[8] = kind; D[9] = height;
            for (uint32_t j = from, k = 0; j < to; j++, k++) {
                const uint8_t* r = split_rec(t, A, pos, cur, curlen, j, &len);
                hp_copy(D + o, r, len); node_set_off(t, D, k, o); o += len;
            }
            node_set_off(t, D, to - from, o);
            put16(D + 10, (uint16_t)(to - from));
        }
        put32(C, newNode); put32(C + 4, oldB);
        put32(B, oldF); put32(B + 4, node);
        if (!bt_write_node(v, t, node, C) || !bt_write_node(v, t, newNode, B)) return HP_E_IO;
        uint32_t kl = key_total(C + 14), kr = key_total(B + 14), padr = kr & 1;
        hp_copy(v->kk, C + 14, kl);                                              /* the left node's first key (for a new root) */
        hp_copy(v->ik, B + 14, kr); if (padr) v->ik[kr] = 0; put32(v->ik + kr + padr, newNode);   /* the index record for the new node */
        if (oldF) {
            if (!bt_node(v, t, oldF, A)) return HP_E_IO;
            put32(A + 4, newNode);
            if (!bt_write_node(v, t, oldF, A)) return HP_E_IO;
        } else if (kind == 0xFF) t->lastLeaf = newNode;
        cur = v->ik; curlen = kr + padr + 4;
        if (nlev > 0) { nlev--; node = path[nlev].node; pos = (uint32_t)path[nlev].idx + 1; continue; }
        uint32_t root; e = bt_alloc_node(v, t, &root);
        if (e != HP_OK) return e;
        uint8_t* R = v->wa; hp_zero(R, t->nodeSize);
        R[8] = 0; R[9] = (uint8_t)(height + 1);
        uint32_t lpad = kl & 1, o = 14;
        hp_copy(R + o, v->kk, kl); if (lpad) R[o + kl] = 0; put32(R + o + kl + lpad, node);
        node_set_off(t, R, 0, o); o += kl + lpad + 4;
        hp_copy(R + o, v->ik, curlen); node_set_off(t, R, 1, o); o += curlen;
        node_set_off(t, R, 2, o); put16(R + 10, 2);
        if (!bt_write_node(v, t, root, R)) return HP_E_IO;
        t->rootNode = root; t->depth++;
        return HP_OK;
    }
}

/* Inserts one record (key, padding, data) into a tree. */
static int bt_insert_rec(HPVol* v, HPBTree* t, const uint8_t* rec, uint32_t rlen) {
    if (t->rootNode == 0) {                                                   /* an empty tree: the first node is the root and the only leaf */
        uint32_t n; int e = bt_alloc_node(v, t, &n);
        if (e != HP_OK) return e;
        uint8_t* A = v->wa; hp_zero(A, t->nodeSize);
        A[8] = 0xFF; A[9] = 1;
        hp_copy(A + 14, rec, rlen); node_set_off(t, A, 0, 14); node_set_off(t, A, 1, 14 + rlen); put16(A + 10, 1);
        if (!bt_write_node(v, t, n, A)) return HP_E_IO;
        t->rootNode = t->firstLeaf = t->lastLeaf = n; t->depth = 1; t->leafRecords = 1;
        return bt_sync_header(v, t);
    }
    PathEnt path[BT_MAX_DEPTH]; int nlev, pos; uint32_t leaf; bool exact;
    int e = bt_descend(v, t, rec, path, &nlev, v->wa, &leaf, &pos, &exact);
    if (e != HP_OK) return e;
    if (exact) return HP_E_EXISTS;
    uint8_t key[520]; uint32_t kl = key_total(rec);
    if (kl > sizeof key) return HP_E_INVAL;
    hp_copy(key, rec, kl);
    e = bt_insert_into(v, t, path, nlev, leaf, (uint32_t)(pos + 1), rec, rlen);
    if (e != HP_OK) return e;
    t->leafRecords++;
    if (pos < 0 && nlev > 0) { e = bt_fix_after(v, t, nlev, key); if (e != HP_OK) return e; }     /* a new smallest key: the index keys above follow */
    return bt_sync_header(v, t);
}

/* Removes record idx of a node; an emptied node leaves the tree (and so on up), and a root left with one child gives way to it. */
static int bt_remove_at(HPVol* v, HPBTree* t, PathEnt* path, int nlev, uint32_t node, uint32_t idx) {
    uint8_t* A = v->wa;
    if (!bt_node(v, t, node, A)) return HP_E_IO;
    node_remove(t, A, idx);
    uint32_t cnt = node_cnt(A);
    if (cnt > 0) {
        if (!bt_write_node(v, t, node, A)) return HP_E_IO;
        if (idx == 0 && nlev > 0) {
            hp_copy(v->kk, A + node_off(t, A, 0), key_total(A + node_off(t, A, 0)));
            int e = bt_fix_after(v, t, nlev, v->kk);
            if (e != HP_OK) return e;
        }
        while (nlev == 0) {                                                   /* the root: an index node with one child is not needed */
            if (!bt_node(v, t, t->rootNode, A)) return HP_E_IO;
            if (A[8] != 0 || node_cnt(A) != 1) break;
            const uint8_t* r = A + node_off(t, A, 0);
            uint32_t child = be32(r + rec_data_off(r)), old = t->rootNode;
            t->rootNode = child; t->depth--;
            int e = bt_free_node(v, t, old);
            if (e != HP_OK) return e;
        }
        return HP_OK;
    }
    if (nlev == 0) {                                                          /* the tree is empty */
        int e = bt_free_node(v, t, node);
        t->rootNode = t->firstLeaf = t->lastLeaf = 0; t->depth = 0;
        return e;
    }
    uint32_t f = be32(A), b = be32(A + 4); uint8_t kind = A[8];
    if (b) { if (!bt_node(v, t, b, A)) return HP_E_IO; put32(A, f); if (!bt_write_node(v, t, b, A)) return HP_E_IO; }
    if (f) { if (!bt_node(v, t, f, A)) return HP_E_IO; put32(A + 4, b); if (!bt_write_node(v, t, f, A)) return HP_E_IO; }
    if (kind == 0xFF) { if (t->firstLeaf == node) t->firstLeaf = f; if (t->lastLeaf == node) t->lastLeaf = b; }
    int e = bt_free_node(v, t, node);
    if (e != HP_OK) return e;
    return bt_remove_at(v, t, path, nlev - 1, path[nlev - 1].node, (uint32_t)path[nlev - 1].idx);
}

static int bt_delete_key(HPVol* v, HPBTree* t, const uint8_t* key) {
    if (t->rootNode == 0) return HP_E_NOTFOUND;
    PathEnt path[BT_MAX_DEPTH]; int nlev, pos; uint32_t leaf; bool exact;
    int e = bt_descend(v, t, key, path, &nlev, v->wa, &leaf, &pos, &exact);
    if (e != HP_OK) return e;
    if (!exact) return HP_E_NOTFOUND;
    e = bt_remove_at(v, t, path, nlev, leaf, (uint32_t)pos);
    if (e != HP_OK) return e;
    t->leafRecords--;
    return bt_sync_header(v, t);
}

/* ---------- the catalog ---------- */

/* A catalog key for (parent, name): length field, parent, name length, UTF-16BE name. Returns its size. */
static uint32_t cat_key(uint8_t* k, uint32_t parent, const uint16_t* name, int n) {
    put16(k, (uint16_t)(6 + 2 * n)); put32(k + 2, parent); put16(k + 6, (uint16_t)n);
    for (int i = 0; i < n; i++) put16(k + 8 + 2 * i, name[i]);
    return 8u + 2u * (uint32_t)n;
}

/* The catalog record of an item by ID: its key (parent, name) from the thread record, and the leaf holding it. */
typedef struct { uint32_t parent; uint16_t name[255]; int n; bool isFolder; } CatLoc;

static int cat_loc(HPVol* v, uint32_t id, CatLoc* L) {
    uint8_t k[8]; put16(k, 6); put32(k + 2, id); put16(k + 6, 0);
    PathEnt path[BT_MAX_DEPTH]; int nlev, pos; uint32_t leaf; bool exact;
    int e = bt_descend(v, &v->catalog, k, path, &nlev, v->node, &leaf, &pos, &exact);
    if (e != HP_OK) return e;
    if (!exact) return HP_E_NOTFOUND;
    const uint8_t* d = v->node + node_off(&v->catalog, v->node, (uint32_t)pos);
    d += rec_data_off(d);
    uint16_t type = be16(d);
    if (type != 3 && type != 4) return HP_E_NOTFOUND;
    L->parent = be32(d + 4); L->n = be16(d + 8); if (L->n > 255) return HP_E_IO;
    for (int i = 0; i < L->n; i++) L->name[i] = be16(d + 10 + 2 * i);
    L->isFolder = (type == 3);
    return HP_OK;
}

/* Finds the item's own record; v->node holds its leaf, *rec the index, *data points at the record's data. */
static int cat_find(HPVol* v, const CatLoc* L, uint32_t* leaf, int* rec) {
    uint8_t k[520]; cat_key(k, L->parent, L->name, L->n);
    PathEnt path[BT_MAX_DEPTH]; int nlev; bool exact;
    int e = bt_descend(v, &v->catalog, k, path, &nlev, v->node, leaf, rec, &exact);
    if (e != HP_OK) return e;
    return exact ? HP_OK : HP_E_NOTFOUND;
}

typedef int (*CatEdit)(HPVol* v, uint8_t* data, void* arg);

/* Applies a change in place to an item's catalog record and writes its leaf. */
static int cat_edit(HPVol* v, uint32_t id, CatEdit fn, void* arg) {
    CatLoc L; int e = cat_loc(v, id, &L);
    if (e != HP_OK) return e;
    uint32_t leaf; int rec;
    e = cat_find(v, &L, &leaf, &rec);
    if (e != HP_OK) return e;
    uint8_t* r = v->node + node_off(&v->catalog, v->node, (uint32_t)rec);
    e = fn(v, r + rec_data_off(r), arg);
    if (e != HP_OK) return e;
    return bt_write_node(v, &v->catalog, leaf, v->node) ? HP_OK : HP_E_IO;
}

static int ed_valence(HPVol* v, uint8_t* d, void* arg) {
    int delta = *(int*)arg;
    if (be16(d) != 1) return HP_E_INVAL;
    put32(d + 4, be32(d + 4) + (uint32_t)delta);
    put32(d + 16, v->now);                                                    /* contentModDate */
    return HP_OK;
}

static int adjust_valence(HPVol* v, uint32_t folder, int delta) {
    if (folder == HP_ROOT_PARENT) return HP_OK;                               /* the root's "parent" has no record */
    return cat_edit(v, folder, ed_valence, &delta);
}

static int name_to_utf16(const char* utf8, uint16_t* out, int* n) {
    int len = utf8_to_utf16(utf8, out, 255);
    if (len <= 0) return HP_E_INVAL;
    for (int i = 0; i < len; i++) if (out[i] == ':' ) return HP_E_INVAL;     /* a colon is the path separator in the Mac OS */
    *n = len;
    return HP_OK;
}

static int cat_exists(HPVol* v, uint32_t parent, const uint16_t* name, int n, uint32_t* idOut) {
    uint8_t k[520]; cat_key(k, parent, name, n);
    PathEnt path[BT_MAX_DEPTH]; int nlev, pos; uint32_t leaf; bool exact;
    int e = bt_descend(v, &v->catalog, k, path, &nlev, v->node, &leaf, &pos, &exact);
    if (e != HP_OK) return e;
    if (!exact) return HP_E_NOTFOUND;
    if (idOut) { const uint8_t* r = v->node + node_off(&v->catalog, v->node, (uint32_t)pos); *idOut = be32(r + rec_data_off(r) + 8); }
    return HP_OK;
}

static int cat_insert_pair(HPVol* v, uint32_t parent, const uint16_t* name, int n, uint32_t id, bool folder, const uint8_t* data, uint32_t dlen) {
    uint8_t rec[520 + 248];
    uint32_t kl = cat_key(rec, parent, name, n), pad = kl & 1;
    if (pad) rec[kl] = 0;
    hp_copy(rec + kl + pad, data, dlen);
    int e = bt_insert_rec(v, &v->catalog, rec, kl + pad + dlen);
    if (e != HP_OK) return e;
    uint8_t th[8 + 1 + 10 + 510];
    uint32_t tk = cat_key(th, id, name, 0);                                   /* thread key: (id, "") */
    uint32_t tpad = tk & 1; if (tpad) th[tk] = 0;
    uint8_t* td = th + tk + tpad;
    put16(td, folder ? 3 : 4); put16(td + 2, 0); put32(td + 4, parent); put16(td + 8, (uint16_t)n);
    for (int i = 0; i < n; i++) put16(td + 10 + 2 * i, name[i]);
    e = bt_insert_rec(v, &v->catalog, th, tk + tpad + 10 + 2 * (uint32_t)n);
    if (e != HP_OK) { uint8_t k[520]; cat_key(k, parent, name, n); bt_delete_key(v, &v->catalog, k); }
    return e;
}

static int create_item(HPVol* v, uint32_t parent, const char* utf8, bool folder, uint32_t type, uint32_t creator, uint32_t* newID) {
    int e = touch(v);
    if (e != HP_OK) return e;
    uint16_t name[255]; int n;
    e = name_to_utf16(utf8, name, &n);
    if (e != HP_OK) return e;
    e = bt_reserve(v, &v->catalog, 2 * ((uint32_t)v->catalog.depth + 2));      /* the file/folder record and its thread may each split nodes */
    if (e != HP_OK) return e;
    CatLoc pl;
    if (parent != HP_ROOT_FOLDER) { e = cat_loc(v, parent, &pl); if (e != HP_OK) return e; if (!pl.isFolder) return HP_E_INVAL; }
    if (cat_exists(v, parent, name, n, 0) == HP_OK) return HP_E_EXISTS;
    uint32_t id = v->nextCatalogID;
    uint8_t d[248]; hp_zero(d, sizeof d);
    uint32_t dlen;
    put32(d + 8, id); put32(d + 12, v->now); put32(d + 16, v->now); put32(d + 20, v->now); put32(d + 24, v->now);
    if (folder) {
        put16(d, 1); dlen = 88;
        put32(d + 32 + 8, 0); put16(d + 32 + 10, 0x41ED);                     /* permissions: drwxr-xr-x */
    } else {
        put16(d, 2); put16(d + 2, 0x0002);                                    /* the file has a thread record */
        put16(d + 32 + 10, 0x81A4);                                           /* -rw-r--r-- */
        put32(d + 48, type); put32(d + 52, creator);
        dlen = 248;
    }
    e = cat_insert_pair(v, parent, name, n, id, folder, d, dlen);
    if (e != HP_OK) return e;
    v->nextCatalogID++;
    if (folder) v->folderCount++; else v->fileCount++;
    e = adjust_valence(v, parent, 1);
    if (e != HP_OK) return e;
    if (newID) *newID = id;
    return HP_OK;
}

int HP_CreateFolder(HPVol* v, uint32_t parent, const char* name, uint32_t* newID) { return create_item(v, parent, name, true, 0, 0, newID); }
int HP_CreateFile(HPVol* v, uint32_t parent, const char* name, uint32_t type, uint32_t creator, uint32_t* newID) {
    return create_item(v, parent, name, false, type, creator, newID);
}

/* The item's record data, copied out (the leaf scratch is reused by everything else). */
static int cat_read(HPVol* v, uint32_t id, CatLoc* L, uint8_t* data, uint32_t* dlen) {
    int e = cat_loc(v, id, L);
    if (e != HP_OK) return e;
    uint32_t leaf; int rec;
    e = cat_find(v, L, &leaf, &rec);
    if (e != HP_OK) return e;
    const uint8_t* r = v->node + node_off(&v->catalog, v->node, (uint32_t)rec);
    uint32_t len = node_rec_len(&v->catalog, v->node, (uint32_t)rec) - rec_data_off(r);
    hp_copy(data, r + rec_data_off(r), len);
    *dlen = len;
    return HP_OK;
}

static int remove_pair(HPVol* v, const CatLoc* L, uint32_t id) {
    uint8_t k[520]; cat_key(k, L->parent, L->name, L->n);
    int e = bt_delete_key(v, &v->catalog, k);
    if (e != HP_OK) return e;
    uint8_t tk[8]; put16(tk, 6); put32(tk + 2, id); put16(tk + 6, 0);
    return bt_delete_key(v, &v->catalog, tk);
}

int HP_Delete(HPVol* v, uint32_t id) {
    if (id <= HP_ROOT_FOLDER) return HP_E_INVAL;
    int e = touch(v);
    if (e != HP_OK) return e;
    CatLoc L; uint8_t d[248]; uint32_t dlen;
    e = cat_read(v, id, &L, d, &dlen);
    if (e != HP_OK) return e;
    uint16_t type = be16(d);
    if (type == 1) {
        if (be32(d + 4) != 0) return HP_E_NOTEMPTY;
    } else {
        for (int fk = 0; fk < 2; fk++) {
            HPFork f; parse_fork(d + 88 + 80 * fk, &f);
            e = fork_resize(v, &f, id, fk ? 0xFF : 0x00, 0);
            if (e != HP_OK) return e;
        }
    }
    e = remove_pair(v, &L, id);
    if (e != HP_OK) return e;
    if (type == 1) v->folderCount--; else v->fileCount--;
    return adjust_valence(v, L.parent, -1);
}

int HP_Move(HPVol* v, uint32_t id, uint32_t newParent, const char* utf8) {
    int e = touch(v);
    if (e != HP_OK) return e;
    uint16_t name[255]; int n;
    e = name_to_utf16(utf8, name, &n);
    if (e != HP_OK) return e;
    CatLoc L; uint8_t d[248]; uint32_t dlen;
    e = cat_read(v, id, &L, d, &dlen);
    if (e != HP_OK) return e;
    if (id == HP_ROOT_FOLDER && newParent != HP_ROOT_PARENT) return HP_E_INVAL;
    if (id != HP_ROOT_FOLDER && newParent == HP_ROOT_PARENT) return HP_E_INVAL;
    if (L.isFolder && newParent != L.parent && id != HP_ROOT_FOLDER) {          /* a folder cannot go inside itself */
        for (uint32_t up = newParent; up > HP_ROOT_FOLDER; ) {
            if (up == id) return HP_E_INVAL;
            CatLoc U; if (cat_loc(v, up, &U) != HP_OK) return HP_E_IO;
            up = U.parent;
        }
        if (newParent == id) return HP_E_INVAL;
    }
    if (newParent != HP_ROOT_FOLDER && newParent != HP_ROOT_PARENT) {
        CatLoc pl; e = cat_loc(v, newParent, &pl);
        if (e != HP_OK) return e;
        if (!pl.isFolder) return HP_E_INVAL;
    }
    uint32_t other;
    if (cat_exists(v, newParent, name, n, &other) == HP_OK && other != id) return HP_E_EXISTS;
    e = bt_reserve(v, &v->catalog, 2 * ((uint32_t)v->catalog.depth + 2));
    if (e != HP_OK) return e;
    e = remove_pair(v, &L, id);
    if (e != HP_OK) return e;
    e = cat_insert_pair(v, newParent, name, n, id, L.isFolder, d, dlen);
    if (e != HP_OK) return e;
    if (newParent != L.parent) {
        e = adjust_valence(v, L.parent, -1);
        if (e == HP_OK) e = adjust_valence(v, newParent, 1);
    }
    return e;
}

/* The fork part of a file record, replaced in place after a write or a resize. */
typedef struct { bool rsrc; HPFork fork; uint64_t size; } ForkEdit;
static int ed_fork(HPVol* v, uint8_t* d, void* arg) {
    ForkEdit* fe = arg;
    (void)v;
    if (be16(d) != 2) return HP_E_INVAL;
    uint8_t* p = d + 88 + (fe->rsrc ? 80 : 0);
    put64(p, fe->size); put32(p + 12, fe->fork.totalBlocks);
    for (int k = 0; k < 8; k++) { put32(p + 16 + 8 * k, fe->fork.ext[k].start); put32(p + 20 + 8 * k, fe->fork.ext[k].count); }
    put32(d + 16, v->now);
    return HP_OK;
}

static int file_fork(HPVol* v, uint32_t id, bool rsrc, HPFork* f) {
    CatLoc L; uint8_t d[248]; uint32_t dlen;
    int e = cat_read(v, id, &L, d, &dlen);
    if (e != HP_OK) return e;
    if (be16(d) != 2) return HP_E_INVAL;
    parse_fork(d + 88 + (rsrc ? 80 : 0), f);
    return HP_OK;
}

int HP_SetForkSize(HPVol* v, uint32_t id, bool rsrc, uint64_t size) {
    int e = touch(v);
    if (e != HP_OK) return e;
    HPFork f; e = file_fork(v, id, rsrc, &f);
    if (e != HP_OK) return e;
    uint8_t ft = rsrc ? 0xFF : 0x00;
    uint64_t old = f.logicalSize;
    uint32_t blocks = (uint32_t)((size + v->blockSize - 1) / v->blockSize);
    if (size > ((uint64_t)1 << 40)) return HP_E_INVAL;
    e = fork_resize(v, &f, id, ft, blocks);
    if (e != HP_OK) return e;
    if (size > old && !fork_zero(v, &f, id, ft, old, size)) return HP_E_IO;
    ForkEdit fe = { rsrc, f, size };
    return cat_edit(v, id, ed_fork, &fe);
}

int HP_WriteFork(HPVol* v, uint32_t id, bool rsrc, uint64_t off, const void* buf, uint64_t len) {
    int e = touch(v);
    if (e != HP_OK) return e;
    HPFork f; e = file_fork(v, id, rsrc, &f);
    if (e != HP_OK) return e;
    uint8_t ft = rsrc ? 0xFF : 0x00;
    uint64_t end = off + len, size = f.logicalSize;
    if (end < off || end > ((uint64_t)1 << 40)) return HP_E_INVAL;
    uint32_t blocks = (uint32_t)((end + v->blockSize - 1) / v->blockSize);
    if (blocks > f.totalBlocks) { e = fork_resize(v, &f, id, ft, blocks); if (e != HP_OK) return e; }
    if (off > size && !fork_zero(v, &f, id, ft, size, off)) return HP_E_IO;
    const uint8_t* src = buf; uint64_t done = 0;
    while (done < len) {
        uint32_t chunk = (len - done) > 0x40000000u ? 0x40000000u : (uint32_t)(len - done);
        if (!fork_write(v, &f, id, ft, off + done, src + done, chunk)) return HP_E_IO;
        done += chunk;
    }
    if (end > size) size = end;
    ForkEdit fe = { rsrc, f, size };
    return cat_edit(v, id, ed_fork, &fe);
}

static int ed_info(HPVol* v, uint8_t* d, void* arg) {
    const uint32_t* w = arg;
    (void)v;
    for (int i = 0; i < 8; i++) put32(d + 48 + 4 * i, w[i]);
    return HP_OK;
}
int HP_SetFinderInfo(HPVol* v, uint32_t id, const uint32_t words[8]) {
    int e = touch(v);
    if (e != HP_OK) return e;
    return cat_edit(v, id, ed_info, (void*)(uintptr_t)words);
}

typedef struct { uint32_t create, mod; } DateEdit;
static int ed_dates(HPVol* v, uint8_t* d, void* arg) {
    const DateEdit* de = arg;
    (void)v;
    put32(d + 12, de->create); put32(d + 16, de->mod);
    return HP_OK;
}
int HP_SetDates(HPVol* v, uint32_t id, uint32_t createDate, uint32_t modDate) {
    int e = touch(v);
    if (e != HP_OK) return e;
    DateEdit de = { createDate, modDate };
    return cat_edit(v, id, ed_dates, &de);
}
