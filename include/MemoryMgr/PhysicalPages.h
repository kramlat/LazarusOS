/*
 * PhysicalPages.h - the Memory Manager's physical page pool
 *
 * Page-granular memory for things the heap zones are the wrong tool for: a process's address space, its
 * page tables, its stack and code. One bit per 4 KiB page over a range the kernel reserves at startup.
 * Pages come back zeroed; freeing is by (address, count) and a process gives back everything it took.
 */
#ifndef PHYSICALPAGES_H
#define PHYSICALPAGES_H
#include <stdint.h>
#include <stddef.h>

#define PHYS_PAGE_SIZE 4096ull

void     PhysPages_Init(uint64_t base, uint64_t bytes);        /* the pool covers [base, base + bytes); both page-aligned */
uint64_t PhysPages_Alloc(size_t pages);                         /* `pages` contiguous zeroed pages: the physical address, 0 if none */
uint64_t PhysPages_AllocRaw(size_t pages);                      /* the same, but not cleared */
void     PhysPages_Free(uint64_t addr, size_t pages);
size_t   PhysPages_FreeCount(void);
int      PhysPages_IsReady(void);

#endif
