/* crash.h - the Sad Sun crash screen */
#ifndef PLATFORM_X86_64_CRASH_H
#define PLATFORM_X86_64_CRASH_H
#include <stdint.h>

/* Black screen, a sad sun and two rows of hex digits (code1 above code2); halts.
 * Self-contained: safe to call from any fault or panic path. */
void SadSun_Crash(uint32_t code1, uint32_t code2) __attribute__((noreturn));

#endif
