/*
 * Platform/Halt.h
 * Architecture-specific CPU halt helper used by cross-platform code.
 *
 * Provides a single function that stops execution in a platform-appropriate
 * way without relying on x86-specific instructions when building for ARM.
 */
#ifndef PLATFORM_HALT_H
#define PLATFORM_HALT_H

#if defined(__x86_64__)
static inline void platform_halt(void) {
    __asm__ volatile("cli; hlt");
}
#elif defined(__aarch64__)
static inline void platform_halt(void) {
    /* Busy loop for ARM architectures */
    for (;;) {
        __asm__ volatile("nop");
    }
}
#else
static inline void platform_halt(void) {
    /* Fallback busy loop for unknown architectures */
    for (;;) {
        __asm__ volatile("nop");
    }
}
#endif

#endif /* PLATFORM_HALT_H */
