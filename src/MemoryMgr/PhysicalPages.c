/*
 * PhysicalPages.c - the Memory Manager's physical page pool (see include/MemoryMgr/PhysicalPages.h)
 *
 * A bitmap, first fit. The pool's memory is below 4 GiB, which the kernel identity-maps, so the allocator
 * can clear a page through its own physical address.
 */
#include "MemoryMgr/PhysicalPages.h"
#include <string.h>

#define MAX_PAGES (1u << 18)            /* up to 1 GiB of pool */

static uint8_t  gBitmap[MAX_PAGES / 8]; /* 1 = in use */
static uint64_t gBase;
static size_t   gPages, gFree;

static int  bit(size_t i)        { return (gBitmap[i >> 3] >> (i & 7)) & 1; }
static void set(size_t i, int v) { if (v) gBitmap[i >> 3] |= (uint8_t)(1u << (i & 7)); else gBitmap[i >> 3] &= (uint8_t)~(1u << (i & 7)); }

void PhysPages_Init(uint64_t base, uint64_t bytes) {
    gBase = base; gPages = (size_t)(bytes / PHYS_PAGE_SIZE);
    if (gPages > MAX_PAGES) gPages = MAX_PAGES;
    memset(gBitmap, 0, sizeof gBitmap);
    gFree = gPages;
}

int PhysPages_IsReady(void) { return gPages != 0; }
size_t PhysPages_FreeCount(void) { return gFree; }

static uint64_t Alloc(size_t pages, int zero) {
    if (!pages || pages > gFree) return 0;
    size_t run = 0;
    for (size_t i = 0; i < gPages; i++) {
        run = bit(i) ? 0 : run + 1;
        if (run == pages) {
            size_t first = i + 1 - pages;
            for (size_t k = first; k <= i; k++) set(k, 1);
            gFree -= pages;
            uint64_t pa = gBase + (uint64_t)first * PHYS_PAGE_SIZE;
            if (zero) memset((void*)(uintptr_t)pa, 0, pages * PHYS_PAGE_SIZE);
            return pa;
        }
    }
    return 0;
}

uint64_t PhysPages_Alloc(size_t pages)    { return Alloc(pages, 1); }
uint64_t PhysPages_AllocRaw(size_t pages) { return Alloc(pages, 0); }      /* not cleared: for memory about to be overwritten whole */

void PhysPages_Free(uint64_t addr, size_t pages) {
    if (addr < gBase) return;
    size_t first = (size_t)((addr - gBase) / PHYS_PAGE_SIZE);
    for (size_t k = first; k < first + pages && k < gPages; k++) if (bit(k)) { set(k, 0); gFree++; }
}
