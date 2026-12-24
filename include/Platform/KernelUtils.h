/* Platform/KernelUtils.h - small helpers the kernel's own code shares: byte swapping, min and max, P2UL, 64-bit division.
 * None of it is Carbon or POSIX. (Moved out of System71StdLib.h.) */
#ifndef PLATFORM_KERNELUTILS_H
#define PLATFORM_KERNELUTILS_H
#include <stdint.h>

uint16_t SwapInt16(uint16_t value);
uint32_t SwapInt32(uint32_t value);

int min(int a, int b);
int max(int a, int b);
long lmin(long a, long b);
long lmax(long a, long b);
int clamp(int value, int min_val, int max_val);

/* Pointer-to-unsigned-long helper to avoid %p format pitfalls */
#define P2UL(p) ((unsigned long)(uintptr_t)(p))

/*
 * udiv64 - 64-bit unsigned division.
 *
 * The 32-bit freestanding build has no libgcc __udivdi3, so 64-bit division is
 * done by hand. This used to be copy-pasted into four files, each carrying a
 * comment asking the reader to keep it in sync with the others; the original
 * version forgot to shift the divisor left to align it and so saturated instead
 * of dividing (100/3 gave 3, 1000000/16667 gave 32767), which meant TickCount
 * stopped counting. Keep one copy, and keep it covered by make test-stdlib.
 */
uint64_t udiv64(uint64_t num, uint64_t den);

#endif /* PLATFORM_KERNELUTILS_H */
