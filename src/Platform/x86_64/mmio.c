/* mmio.c - mapping device memory the boot page tables do not cover.
 *
 * The boot tables identity-map the first 4 GiB and map the kernel at 0xFFFFFFFF80000000. A 64-bit PCI BAR
 * can sit far above that (QEMU puts virtio-gpu's at 0xC000000000), so devices get windows in the last GiB of
 * the address space: pdpt_hi[511] gets a page directory of its own, and each Mmio_Map claims 2 MiB pages in
 * it, uncached (PCD|PWT) and no-execute. The high PDPT is shared by every process's PML4, so the windows
 * are the same everywhere (supervisor-only). */
#include <stdint.h>
#include "Platform/x86_64/mmio.h"

#define MMIO_BASE 0xFFFFFFFFC0000000ull
#define PG2M      0x200000ull

static uint64_t  g_pdPage[512] __attribute__((aligned(4096)));   /* in the kernel image: no page pool needed this early */
static uint64_t* g_pd;                        /* the page directory for pdpt_hi[511] */
static uint64_t  g_phys[512];                 /* the 2 MiB physical base mapped in each slot (0 = free) */

static inline uint64_t rdmsr64(uint32_t m) { uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(m)); return ((uint64_t)hi << 32) | lo; }

/* Map [phys, phys+size) and return its virtual address; 0 on failure. Windows are never unmapped. */
void* Mmio_Map(uint64_t phys, uint64_t size) {
    if (!size) return 0;
    uint64_t base = phys & ~(PG2M - 1), end = (phys + size + PG2M - 1) & ~(PG2M - 1);
    if (!g_pd) {
        uint64_t cr3; __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
        uint64_t* pml4 = (uint64_t*)(cr3 & ~0xFFFull);                    /* identity-mapped: physical == pointer */
        uint64_t* pdpt = (uint64_t*)(pml4[511] & ~0xFFFull);
        if (!(pdpt[511] & 1)) {
            pdpt[511] = ((uint64_t)(uintptr_t)g_pdPage - 0xFFFFFFFF80000000ull) | 3;   /* the page's physical address */
        }
        g_pd = (uint64_t*)(pdpt[511] & ~0xFFFull);
    }
    uint64_t nx = (rdmsr64(0xC0000080) & (1ull << 11)) ? (1ull << 63) : 0;
    uint64_t need = (end - base) / PG2M;
    /* reuse a run that already maps this range */
    for (int i = 0; i + (int)need <= 512; i++) {
        int ok = 1; for (uint64_t k = 0; k < need && ok; k++) if (g_phys[i + k] != base + k * PG2M) ok = 0;
        if (ok) return (void*)(MMIO_BASE + (uint64_t)i * PG2M + (phys - base));
    }
    for (int i = 0; i + (int)need <= 512; i++) {
        int free = 1; for (uint64_t k = 0; k < need && free; k++) if (g_phys[i + k]) free = 0;
        if (!free) continue;
        for (uint64_t k = 0; k < need; k++) {
            g_phys[i + k] = base + k * PG2M;
            g_pd[i + k] = (base + k * PG2M) | 0x9B /* P|RW|PWT|PCD|PS */ | nx;
            __asm__ volatile("invlpg (%0)" :: "r"(MMIO_BASE + (uint64_t)(i + k) * PG2M) : "memory");
        }
        return (void*)(MMIO_BASE + (uint64_t)i * PG2M + (phys - base));
    }
    return 0;
}
