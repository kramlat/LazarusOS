/* crash.h - the Sad Sun crash screen */
#ifndef PLATFORM_X86_64_CRASH_H
#define PLATFORM_X86_64_CRASH_H
#include <stdint.h>

/* Black screen, a sad sun and two rows of hex digits (code1 above code2); halts.
 * Self-contained: safe to call from any fault or panic path. */
void SadSun_Crash(uint32_t code1, uint32_t code2) __attribute__((noreturn));

/* A fatal CPU exception: the System Error dialog once the system is up, else the Sad Sun. */
void SystemFault(uint32_t vector, uint32_t address) __attribute__((noreturn));
/* The System Error dialog with a message of its own under the fault type (see crash.c). */
void SystemFaultMessage(uint32_t vector, const char* message) __attribute__((noreturn));
/* Called when the desktop is up: from here on faults show the System Error dialog. */
void SysError_SystemUp(void);
void Watchdog_Pet(void);                    /* the main loop is alive */
void Watchdog_Tick(void);                   /* from the 1 kHz timer: no pet for too long is a freeze, which ends in the Sad Sun */
/* Keeps a copy of DSAT 2 (from the System file) for the System Error dialog. */
void SysError_SetDSAT(const void* data, uint32_t size);
/* The classic SysError(id). */
void SysError(int16_t id);

#endif
