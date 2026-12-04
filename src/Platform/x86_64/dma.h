/*
 * dma.h - the address a device must be given for a kernel buffer
 *
 * The kernel and ROM run in the higher half (virtual = physical + KERNEL_VBASE), so the address of a static
 * buffer or ring is not the physical address a DMA engine needs. Memory below 4 GiB is identity mapped and
 * stays as it is. Every place a driver turns a pointer into a number for hardware goes through DMA().
 */
#ifndef PLATFORM_X86_64_DMA_H
#define PLATFORM_X86_64_DMA_H
#include <stdint.h>

#define KERNEL_VBASE 0xFFFFFFFF80000000ull

static inline uintptr_t dma_phys(uintptr_t v) { return v >= KERNEL_VBASE ? v - KERNEL_VBASE : v; }
#define DMA(x) dma_phys((uintptr_t)(x))

#endif
