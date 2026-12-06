/* ImageMem.c - the picture arena: a first-fit allocator with coalescing (see ImageMem.h) */
#include "Image/ImageMem.h"
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#ifdef IMAGE_HOST
void  Img_ArenaInit(void* b, size_t s) { (void)b; (void)s; }
int   Img_ArenaReady(void) { return 0; }
void* Img_Malloc(size_t n) { return malloc(n); }
void* Img_Calloc(size_t c, size_t s) { return calloc(c, s); }
void* Img_Realloc(void* p, size_t n) { return realloc(p, n); }
void  Img_Free(void* p) { free(p); }
size_t Img_ArenaFree(void) { return 0; }
#else

/* Every block, free or used, starts with a header; blocks follow one another from the arena's start to its end. */
typedef struct Blk { size_t size; size_t prevSize; uint32_t used, magic; } Blk;   /* size includes the header; 32 bytes keeps 16-byte alignment */
#define BLK_MAGIC 0x494D4742u
#define HDR sizeof(Blk)
#define ALIGN16(n) (((n) + 15) & ~(size_t)15)

static uint8_t* gBase; static size_t gSize;

void Img_ArenaInit(void* base, size_t size) {
    uintptr_t a = ((uintptr_t)base + 15) & ~(uintptr_t)15;
    size -= (size_t)(a - (uintptr_t)base); size &= ~(size_t)15;
    if (size < 4 * HDR) return;
    gBase = (uint8_t*)a; gSize = size;
    Blk* b = (Blk*)gBase; b->size = gSize; b->prevSize = 0; b->used = 0; b->magic = BLK_MAGIC;
}
int Img_ArenaReady(void) { return gBase != 0; }

static Blk* Next(Blk* b) { uint8_t* n = (uint8_t*)b + b->size; return n < gBase + gSize ? (Blk*)n : 0; }

void* Img_Malloc(size_t n) {
    if (!gBase) return malloc(n);
    if (!n) n = 1;
    if (n > gSize) return 0;
    size_t need = ALIGN16(n) + HDR;
    for (Blk* b = (Blk*)gBase; b; b = Next(b)) {
        if (b->used || b->size < need) continue;
        if (b->size - need >= HDR + 16) {                          /* split */
            Blk* r = (Blk*)((uint8_t*)b + need);
            r->size = b->size - need; r->prevSize = need; r->used = 0; r->magic = BLK_MAGIC;
            Blk* after = Next(r); if (after) after->prevSize = r->size;
            b->size = need;
        }
        b->used = 1;
        return (uint8_t*)b + HDR;
    }
    return 0;
}

void* Img_Calloc(size_t c, size_t s) {
    if (s && c > (size_t)-1 / s) return 0;
    void* p = Img_Malloc(c * s);
    if (p) memset(p, 0, c * s);
    return p;
}

static int InArena(void* p) { return gBase && (uint8_t*)p >= gBase + HDR && (uint8_t*)p < gBase + gSize; }

void Img_Free(void* p) {
    if (!p) return;
    if (!InArena(p)) { if (!gBase) free(p); return; }
    Blk* b = (Blk*)((uint8_t*)p - HDR);
    if (b->magic != BLK_MAGIC || !b->used) return;
    b->used = 0;
    Blk* n = Next(b);
    if (n && !n->used) { b->size += n->size; n = Next(b); }
    if (n) n->prevSize = b->size;
    if (b->prevSize) {
        Blk* pr = (Blk*)((uint8_t*)b - b->prevSize);
        if (!pr->used) { pr->size += b->size; if (n) n->prevSize = pr->size; }
    }
}

void* Img_Realloc(void* p, size_t n) {
    if (!p) return Img_Malloc(n);
    if (!InArena(p)) return gBase ? 0 : realloc(p, n);
    Blk* b = (Blk*)((uint8_t*)p - HDR);
    size_t have = b->size - HDR;
    if (n <= have) return p;
    void* q = Img_Malloc(n);
    if (!q) return 0;
    memcpy(q, p, have); Img_Free(p);
    return q;
}

size_t Img_ArenaFree(void) {
    size_t f = 0;
    for (Blk* b = (Blk*)gBase; gBase && b; b = Next(b)) if (!b->used) f += b->size - HDR;
    return f;
}
#endif
