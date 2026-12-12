/*
 * MemoryLib.c - the Memory Manager for ring-3 programs, as a shared library (System Folder:Extensions:MemoryLib).
 *
 * Every process that imports from it gets its own instance, in its own address space (the Code Fragment Manager loads it there on the
 * first import). The heap grows by asking the system for more pages (LZAllocPages) and is never smaller than what is in use. Pointers
 * and handles do not move: a handle is the address of a master pointer, as it always was, so **h works.
 *
 *   NewPtr / DisposePtr / GetPtrSize
 *   NewHandle / NewHandleClear / DisposeHandle / GetHandleSize / SetHandleSize / HLock / HUnlock
 *   BlockMove / BlockMoveData / MemError / FreeMem / MaxMem
 */
#include "UserLib/MemoryLib.h"
#include "UserLib/SystemCalls.h"

#define ML_CHUNK      (256ul * 1024)                              /* the heap grows in pieces of at least this */
#define ML_ALIGN      16ul
#define ML_MASTERS    1024                                        /* master pointers per block */

typedef struct Blk { unsigned long size; unsigned long prev; } Blk;   /* size: the whole block, low bit = in use; prev: the block before it (0 = first) */
#define HDR           (sizeof(Blk))
#define USED          1ul
#define BSIZE(b)      ((b)->size & ~USED)

typedef struct Free { Blk b; struct Free* next; struct Free* prevFree; } Free;

typedef struct { char* p; long size; } Master;                    /* what a handle points at: the data pointer, then its size */
typedef struct MasterBlock { struct MasterBlock* next; Master m[ML_MASTERS]; } MasterBlock;

static Free* g_free;                                              /* the free blocks */
static unsigned long g_heapBytes, g_usedBytes;
static MasterBlock* g_masters;
static Master* g_freeMaster;                                      /* free masters are chained through their data pointer */
static short g_memError;

/* every block and master table here is 16-aligned by construction; the compiler cannot see that through a char* */
static inline void* vp(void* p) { return p; }
static inline unsigned long round_up(unsigned long n) { return (n + ML_ALIGN - 1) & ~(ML_ALIGN - 1); }

static void list_remove(Free* f) {
    if (f->prevFree) f->prevFree->next = f->next; else g_free = f->next;
    if (f->next) f->next->prevFree = f->prevFree;
}
static void list_add(Free* f) { f->next = g_free; f->prevFree = NULL; if (g_free) g_free->prevFree = f; g_free = f; }

static int grow(unsigned long need) {
    unsigned long bytes = need + 2 * HDR; if (bytes < ML_CHUNK) bytes = ML_CHUNK;
    bytes = (bytes + 4095) & ~4095ul;
    unsigned long a = LZAllocPages(bytes); if (!a) return 0;
    Blk* first = (Blk*)a; first->size = bytes - HDR; first->prev = 0;            /* one free block, with a used end marker after it */
    Blk* end = (Blk*)(a + bytes - HDR); end->size = USED; end->prev = first->size;
    list_add((Free*)first);
    g_heapBytes += bytes;
    return 1;
}

static void* alloc(unsigned long n) {
    unsigned long need = round_up(n + HDR); if (need < sizeof(Free)) need = round_up(sizeof(Free));
    for (int pass = 0; pass < 2; pass++) {
        for (Free* f = g_free; f; f = f->next) {
            unsigned long sz = BSIZE(&f->b); if (sz < need) continue;
            list_remove(f);
            if (sz - need >= round_up(sizeof(Free)) + ML_ALIGN) {                  /* split: the rest stays free */
                Blk* rest = (Blk*)vp((char*)f + need); rest->size = sz - need; rest->prev = need;
                Blk* after = (Blk*)vp((char*)rest + rest->size); after->prev = rest->size;
                f->b.size = need | USED;
                list_add((Free*)rest);
            } else {
                f->b.size = sz | USED;
            }
            g_usedBytes += BSIZE(&f->b);
            return (char*)f + HDR;
        }
        if (pass == 0 && !grow(need)) break;
    }
    return NULL;
}

static void release(void* p) {
    Blk* b = (Blk*)vp((char*)p - HDR);
    unsigned long sz = BSIZE(b); g_usedBytes -= sz;
    Blk* next = (Blk*)vp((char*)b + sz);
    if (!(next->size & USED)) { list_remove((Free*)next); sz += BSIZE(next); }       /* merge with the block after it ... */
    if (b->prev) {
        Blk* prev = (Blk*)vp((char*)b - b->prev);
        if (!(prev->size & USED)) { list_remove((Free*)prev); sz += BSIZE(prev); b = prev; }   /* ... and the one before */
    }
    b->size = sz;
    Blk* after = (Blk*)vp((char*)b + sz); after->prev = sz;
    list_add((Free*)b);
}

/* ---- pointers ---- */
Ptr NewPtr(Size byteCount) {
    if (byteCount < 0) { g_memError = paramErr; return NULL; }
    void* p = alloc((unsigned long)byteCount);
    g_memError = p ? 0 : memFullErr;
    return (Ptr)p;
}
void DisposePtr(Ptr p) { if (p) release(p); g_memError = 0; }
Size GetPtrSize(Ptr p) { return p ? (Size)(BSIZE((Blk*)vp(p - HDR)) - HDR) : 0; }

/* ---- handles ---- */
static Master* master_of(Handle h) {
    for (MasterBlock* mb = g_masters; mb; mb = mb->next)
        if ((char*)h >= (char*)&mb->m[0] && (char*)h < (char*)&mb->m[ML_MASTERS]) return ((char*)h - (char*)&mb->m[0]) % sizeof(Master) == 0 ? (Master*)h : NULL;
    return NULL;
}
static Master* new_master(void) {
    if (!g_freeMaster) {
        MasterBlock* mb = (MasterBlock*)vp(alloc(sizeof(MasterBlock))); if (!mb) return NULL;
        mb->next = g_masters; g_masters = mb;
        for (int i = ML_MASTERS - 1; i >= 0; i--) { mb->m[i].p = (char*)g_freeMaster; mb->m[i].size = 0; g_freeMaster = &mb->m[i]; }
    }
    Master* m = g_freeMaster; g_freeMaster = (Master*)vp(m->p); m->p = NULL; m->size = 0;
    return m;
}

Handle NewHandle(Size byteCount) {
    if (byteCount < 0) { g_memError = paramErr; return NULL; }
    Master* m = new_master(); if (!m) { g_memError = memFullErr; return NULL; }
    char* p = (char*)alloc((unsigned long)(byteCount ? byteCount : 1));
    if (!p) { m->p = (char*)g_freeMaster; g_freeMaster = m; g_memError = memFullErr; return NULL; }
    m->p = p; m->size = byteCount; g_memError = 0;
    return (Handle)m;
}
Handle NewHandleClear(Size byteCount) {
    Handle h = NewHandle(byteCount);
    if (h) for (Size i = 0; i < byteCount; i++) (*h)[i] = 0;
    return h;
}
void DisposeHandle(Handle h) {
    Master* m = master_of(h); if (!m) { g_memError = nilHandleErr; return; }
    if (m->p) release(m->p);
    m->p = (char*)g_freeMaster; m->size = 0; g_freeMaster = m; g_memError = 0;
}
Size GetHandleSize(Handle h) { Master* m = master_of(h); if (!m || !m->p) { g_memError = nilHandleErr; return 0; } g_memError = 0; return m->size; }
void SetHandleSize(Handle h, Size newSize) {
    Master* m = master_of(h); if (!m || !m->p) { g_memError = nilHandleErr; return; }
    if (newSize < 0) { g_memError = paramErr; return; }
    unsigned long have = BSIZE((Blk*)vp(m->p - HDR)) - HDR;
    if ((unsigned long)newSize <= have) { m->size = newSize; g_memError = 0; return; }       /* it fits in the block it already has */
    char* q = (char*)alloc((unsigned long)newSize); if (!q) { g_memError = memFullErr; return; }
    for (Size i = 0; i < m->size; i++) q[i] = m->p[i];
    release(m->p); m->p = q; m->size = newSize; g_memError = 0;
}
void HLock(Handle h) { (void)h; }                                  /* nothing moves, so nothing needs holding still */
void HUnlock(Handle h) { (void)h; }

/* ---- the rest ---- */
void BlockMove(const void* src, void* dst, Size count) {
    const char* s = (const char*)src; char* d = (char*)dst;
    if (d < s || d >= s + count) { for (Size i = 0; i < count; i++) d[i] = s[i]; }
    else { for (Size i = count; i > 0; i--) d[i - 1] = s[i - 1]; }
}
void BlockMoveData(const void* src, void* dst, Size count) { BlockMove(src, dst, count); }
OSErr MemError(void) { return g_memError; }
Size FreeMem(void) { return (Size)(g_heapBytes - g_usedBytes); }
Size MaxMem(Size* grow_) { Size best = 0; for (Free* f = g_free; f; f = f->next) if ((Size)BSIZE(&f->b) > best) best = (Size)BSIZE(&f->b); if (grow_) *grow_ = 0; return best; }
