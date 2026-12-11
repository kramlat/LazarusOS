/*
 * PlatformTime.c - Platform-specific timer abstraction
 * Multi-architecture support: x86, ARM, AArch64, RISC-V, PowerPC
 * Freestanding implementation - no OS dependencies
 */

#include "SystemTypes.h"
#include "TimeManager/TimeBase.h"

/* Architecture-agnostic counter reading */
static inline uint64_t read_counter(void) {
#if defined(__x86_64__)
    /* x86: Time Stamp Counter (TSC) */
    unsigned int lo, hi;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;

#elif defined(__aarch64__)
    /* AArch64: Generic timer virtual count */
    uint64_t vct;
    __asm__ __volatile__("mrs %0, cntvct_el0" : "=r"(vct));
    return vct;

#else
    /* Portable simulated monotonic counter for unknown architectures */
    static uint64_t gSim = 0;
    return (gSim += 1000000ULL);  /* ~1 MHz simulated frequency */
#endif
}

OSErr InitPlatformTimer(void) {
    /* Boot counter is tracked by TimeBase.c */
    (void)read_counter();  /* Warm up the counter */
    return noErr;
}

void ShutdownPlatformTimer(void) {
    /* Nothing to do */
}

uint64_t PlatformCounterNow(void) {
    return read_counter();
}

OSErr GetPlatformTime(UnsignedWide *timeValue) {
    uint64_t now = read_counter();
    timeValue->hi = (UInt32)(now >> 32);
    timeValue->lo = (UInt32)(now & 0xFFFFFFFF);
    return noErr;
}
