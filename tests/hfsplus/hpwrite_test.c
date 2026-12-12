/* Host test for the HFS+ writer: hpwrite_test IMAGE SEED OPS [MAXKB]. Mounts the image read-write and applies OPS random changes
 * (create, mkdir, write, truncate, rename, move, delete) while keeping a model of the volume in memory; flushes; remounts
 * read-only and compares every file's forks and every folder's valence with the model. fsck.hfsplus judges the image afterwards
 * (tests/hfsplus/run.pl). Builds with: cc -I include -I src/FS/hfsplus */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "FS/hfsplus.h"

static int rd(void* ctx, uint64_t off, void* buf, uint32_t len) {
    FILE* f = ctx;
    if (fseek(f, (long)off, SEEK_SET) != 0) return -1;
    return fread(buf, 1, len, f) == len ? 0 : -1;
}
static int wr(void* ctx, uint64_t off, const void* buf, uint32_t len) {
    FILE* f = ctx;
    if (fseek(f, (long)off, SEEK_SET) != 0) return -1;
    return fwrite(buf, 1, len, f) == len ? 0 : -1;
}

typedef struct { bool used, isDir; uint32_t id, parent; char name[40]; uint8_t* d; uint64_t dn; uint8_t* r; uint64_t rn; } Item;
#define MAXI 4000
static Item it[MAXI]; static int nit;
static HPVol vol;
static uint32_t rng = 1;
static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng >> 8; }
static int failures, nospace;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static int pick(bool dir, bool any) {
    if (nit == 0) return -1;
    for (int tries = 0; tries < 50; tries++) { int i = (int)(rnd() % (uint32_t)nit); if (it[i].used && (any || it[i].isDir == dir)) return i; }
    return -1;
}
static uint32_t dirOf(int i) { return i < 0 ? HP_ROOT_FOLDER : it[i].id; }
static int children(uint32_t id) { int n = 0; for (int i = 0; i < nit; i++) if (it[i].used && it[i].parent == id) n++; return n; }
static bool isUnder(uint32_t anc, uint32_t id) { for (uint32_t u = id; u > HP_ROOT_FOLDER; ) { if (u == anc) return true; int k = -1; for (int i = 0; i < nit; i++) if (it[i].used && it[i].id == u) k = i; if (k < 0) return false; u = it[k].parent; } return false; }
static void newname(char* out) { static int n; const char* pre[] = { "File", "caf\xc3\xa9", "\xe6\x97\xa5\xe6\x9c\xac", "Long name filling nodes" }; snprintf(out, 40, "%s %d", pre[rnd() % 4], n++); }
static bool nameTaken(uint32_t parent, const char* name) { for (int i = 0; i < nit; i++) if (it[i].used && it[i].parent == parent && strcmp(it[i].name, name) == 0) return true; return false; }

static void fill(uint8_t* p, uint64_t n) { for (uint64_t i = 0; i < n; i++) p[i] = (uint8_t)rnd(); }

static void op_write(Item* x, bool rsrc, uint64_t maxBytes) {
    uint8_t** pp = rsrc ? &x->r : &x->d; uint64_t* np = rsrc ? &x->rn : &x->dn;
    uint64_t off = *np ? (rnd() % 3 == 0 ? rnd() % (*np + 1) : *np) : 0;
    if (rnd() % 20 == 0) off += rnd() % 9000;                                   /* a hole */
    uint64_t len = rnd() % (maxBytes + 1);
    uint8_t* buf = malloc(len ? len : 1); fill(buf, len);
    int e = HP_WriteFork(&vol, x->id, rsrc, off, buf, len);
    CHECK(e == HP_OK || e == HP_E_NOSPACE, "write %s off=%llu len=%llu -> %d", x->name, (unsigned long long)off, (unsigned long long)len, e);
    if (e == HP_E_NOSPACE) nospace++;
    if (e == HP_OK) {
        uint64_t end = off + len; if (end < *np) end = *np;
        *pp = realloc(*pp, end ? end : 1);
        if (off > *np) memset(*pp + *np, 0, off - *np);
        memcpy(*pp + off, buf, len); *np = end;
    }
    free(buf);
}

static bool verify(HPVol* v, const char* when) {
    int bad = 0;
    for (int i = 0; i < nit; i++) {
        if (!it[i].used) continue;
        HPEntry e;
        if (!HP_GetByID(v, it[i].id, &e)) { printf("FAIL(%s): %s id %u missing\n", when, it[i].name, it[i].id); bad++; continue; }
        if (e.parent != it[i].parent || strcmp(e.name, it[i].name) != 0 || e.isFolder != it[i].isDir) { printf("FAIL(%s): %s parent/name/kind differ (%s, %u)\n", when, it[i].name, e.name, e.parent); bad++; continue; }
        if (e.isFolder) { if (e.valence != (uint32_t)children(it[i].id)) { printf("FAIL(%s): %s valence %u want %d\n", when, it[i].name, e.valence, children(it[i].id)); bad++; } continue; }
        for (int fk = 0; fk < 2; fk++) {
            uint64_t n = fk ? it[i].rn : it[i].dn; const uint8_t* want = fk ? it[i].r : it[i].d;
            uint64_t have = fk ? e.rsrcFork.logicalSize : e.dataFork.logicalSize;
            if (have != n) { printf("FAIL(%s): %s fork %d size %llu want %llu\n", when, it[i].name, fk, (unsigned long long)have, (unsigned long long)n); bad++; continue; }
            uint8_t* got = malloc(n ? n : 1);
            if (HP_ReadFork(v, &e, fk == 1, 0, got, n) != (int64_t)n || (n && memcmp(got, want, n) != 0)) { printf("FAIL(%s): %s fork %d content\n", when, it[i].name, fk); bad++; }
            free(got);
        }
    }
    return bad == 0;
}

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    FILE* f = fopen(argv[1], "r+b");
    if (!f) { perror(argv[1]); return 2; }
    rng = (uint32_t)atoi(argv[2]); int ops = atoi(argv[3]); uint64_t maxBytes = (argc > 4 ? (uint64_t)atoi(argv[4]) : 40) * 1024;
    if (!HP_MountRW(&vol, rd, wr, f, 0)) { printf("mount failed\n"); return 1; }
    vol.now = 3800000000u;
    uint32_t freeAtStart = vol.freeBlocks;
    for (int n = 0; n < ops && nit < MAXI - 1; n++) {
        vol.now++;
        uint32_t r = rnd() % 100;
        if (getenv("HPW_TRACE") && n >= atoi(getenv("HPW_TRACE"))) printf("op %d: r=%u free=%u\n", n, r, vol.freeBlocks);
        if (r < 12) {                                                            /* mkdir */
            int p = pick(true, false); uint32_t parent = dirOf(p); Item x = { .used = true, .isDir = true, .parent = parent };
            newname(x.name); uint32_t id = 0; int e = HP_CreateFolder(&vol, parent, x.name, &id);
            CHECK(e == HP_OK || e == HP_E_NOSPACE, "mkdir %s -> %d", x.name, e); if (e == HP_OK) { x.id = id; it[nit++] = x; }
        } else if (r < 38) {                                                     /* create + write */
            int p = pick(true, false); uint32_t parent = dirOf(p); Item x = { .used = true, .parent = parent };
            newname(x.name); uint32_t id = 0; int e = HP_CreateFile(&vol, parent, x.name, 0x54455854, 0x74747874, &id);
            CHECK(e == HP_OK || e == HP_E_NOSPACE, "create %s -> %d", x.name, e);
            if (e == HP_OK) { x.id = id; it[nit] = x; op_write(&it[nit], false, maxBytes); if (rnd() % 4 == 0) op_write(&it[nit], true, maxBytes / 4); nit++; }
        } else if (r < 60) {                                                     /* write more */
            int i = pick(false, false); if (i >= 0) op_write(&it[i], rnd() % 5 == 0, maxBytes);
        } else if (r < 68) {                                                     /* truncate / extend */
            int i = pick(false, false); if (i < 0) continue;
            bool rs = rnd() % 4 == 0; uint64_t* np = rs ? &it[i].rn : &it[i].dn; uint8_t** pp = rs ? &it[i].r : &it[i].d;
            uint64_t ns = *np ? rnd() % (*np + 4000) : rnd() % 3000;
            int e = HP_SetForkSize(&vol, it[i].id, rs, ns); CHECK(e == HP_OK || e == HP_E_NOSPACE, "setsize %s %llu -> %d", it[i].name, (unsigned long long)ns, e);
            if (e == HP_OK) { *pp = realloc(*pp, ns ? ns : 1); if (ns > *np) memset(*pp + *np, 0, ns - *np); *np = ns; }
        } else if (r < 80) {                                                     /* delete */
            int i = pick(false, true); if (i < 0) continue;
            int e = HP_Delete(&vol, it[i].id);
            if (it[i].isDir && children(it[i].id)) CHECK(e == HP_E_NOTEMPTY, "delete non-empty %s -> %d", it[i].name, e);
            else { CHECK(e == HP_OK, "delete %s -> %d", it[i].name, e); if (e == HP_OK) { it[i].used = false; free(it[i].d); free(it[i].r); } }
        } else if (r < 92) {                                                     /* rename / move */
            int i = pick(false, true); if (i < 0) continue;
            int p = pick(true, false); uint32_t np = (rnd() % 3 == 0) ? it[i].parent : dirOf(p);
            if (it[i].isDir && (np == it[i].id || isUnder(it[i].id, np))) { int e = HP_Move(&vol, it[i].id, np, "x"); CHECK(e == HP_E_INVAL, "move folder into itself -> %d", e); continue; }
            char nm[40]; if (rnd() % 2) strcpy(nm, it[i].name); else newname(nm);
            if (nameTaken(np, nm) && !(np == it[i].parent && strcmp(nm, it[i].name) == 0)) { int e = HP_Move(&vol, it[i].id, np, nm); CHECK(e == HP_E_EXISTS, "move onto an existing name -> %d", e); continue; }
            int e = HP_Move(&vol, it[i].id, np, nm); CHECK(e == HP_OK || e == HP_E_NOSPACE, "move %s -> %d", it[i].name, e);
            if (e == HP_OK) { it[i].parent = np; strcpy(it[i].name, nm); }
        } else {                                                                 /* finder info */
            int i = pick(false, true); if (i < 0) continue;
            uint32_t w[8] = { rnd(), rnd(), 0, 0, 0, 0, 0, 0 };
            int e = HP_SetFinderInfo(&vol, it[i].id, w); CHECK(e == HP_OK, "finderinfo -> %d", e);
        }
        if (failures > 10) break;
    }
    bool ok1 = verify(&vol, "live");
    int e = HP_Flush(&vol); CHECK(e == HP_OK, "flush -> %d", e);
    uint32_t freeNow = vol.freeBlocks;
    fclose(f);
    f = fopen(argv[1], "rb");
    static HPVol v2;
    if (!HP_Mount(&v2, rd, f, 0)) { printf("FAIL: remount\n"); return 1; }
    CHECK(v2.freeBlocks == freeNow, "freeBlocks after remount %u vs %u", v2.freeBlocks, freeNow);
    bool ok2 = verify(&v2, "remount");
    int live = 0, dirs = 0; for (int i = 0; i < nit; i++) if (it[i].used) { live++; dirs += it[i].isDir; }
    printf("%d ops: %d items (%d folders), free blocks %u -> %u, %d no-space, %d failures, live %s, remount %s\n", ops, live, dirs, freeAtStart, freeNow, nospace, failures, ok1 ? "ok" : "BAD", ok2 ? "ok" : "BAD");
    return failures || !ok1 || !ok2;
}
