/* crash.c - SadSun_Crash: the kernel's way to the Sad Sun.
 *
 * The Sad Sun itself lives in the EFI loader, which stays resident as part of the toolkit (see
 * include/LoaderServices.h): the loader and the kernel show the very same screen, with the same chime.
 * The kernel only needs the pointer the loader handed over at boot. Self-contained: safe from any
 * fault or panic path. */
#include "crash.h"
#include "LoaderServices.h"
#include "Platform/include/serial.h"
#include <stdint.h>
#include "Platform/x86_64/crash.h"

const LoaderServices *g_loader_services;       /* set by rom_client_boot from the loader's boot-info tag */

void SadSun_Crash(uint32_t code1, uint32_t code2) {
    __asm__ volatile("cli");
    if (g_loader_services && g_loader_services->sad_sun) g_loader_services->sad_sun(code1, code2);   /* never returns */

    /* Not started by the LazarusOS loader (no resident routines): all that is left is the serial port. */
    serial_puts("\nSAD SUN: no loader services; halted ");
    static const char hex[] = "0123456789ABCDEF";
    char line[19];
    for (int i = 0; i < 8; i++) line[i] = hex[(code1 >> (28 - 4 * i)) & 0xF];
    line[8] = ' ';
    for (int i = 0; i < 8; i++) line[9 + i] = hex[(code2 >> (28 - 4 * i)) & 0xF];
    line[17] = '\n'; line[18] = '\0';
    serial_puts(line);
    for (;;) __asm__ volatile("hlt");
}

/* ---- System Error: a fatal fault while the system is running ---------------------------------
 * Shown through the loader's resident System Error dialog (a Jolly Roger, the error's name and its
 * classic ID, Restart). Before the system is up - or if a fault happens inside the dialog's own
 * path - it is the Sad Sun, which depends on even less. */
static int g_systemUp, g_inSystemError;

/* DSAT 2 (the System Error alert table) from the System file, copied into plain memory at startup: when
 * SysError runs, the heap and the Resource Manager may be what broke, so nothing is looked up then. */
static uint8_t g_dsat[8192];
static uint32_t g_dsatSize;
void SysError_SetDSAT(const void* data, uint32_t size) {
    if (!data || size < 2 || size > sizeof g_dsat) return;
    for (uint32_t i = 0; i < size; i++) g_dsat[i] = ((const uint8_t*)data)[i];
    g_dsatSize = size;
}

/* The freeze watchdog. The main loop pets it every pass; the timer interrupt counts milliseconds since the last pet, and if
 * the kernel stops getting round the loop (a driver spinning on hardware that never answers, a deadlock) it ends in the
 * Sad Sun instead of a frozen screen. It is armed once the system is up. Hangs with interrupts masked cannot be seen
 * by a timer interrupt; those need an NMI source (a later step). */
#define WATCHDOG_MS 30000u
static volatile uint32_t g_wdMs; static volatile int g_wdArmed;
void Watchdog_Pet(void) { g_wdMs = 0; }
void Watchdog_Tick(void) {
    if (g_wdArmed && ++g_wdMs >= WATCHDOG_MS) { g_wdArmed = 0; serial_puts("\nWATCHDOG: the kernel has stopped responding\n"); SadSun_Crash(0x48414E47u /* 'HANG' */, 0); }
}
void SysError_SystemUp(void) { g_systemUp = 1; g_wdMs = 0; g_wdArmed = 1; }

/* x86 exception vector -> the classic Mac OS system error ID and its name */
static int sys_error_for_vector(uint32_t v, const char** name) {
    switch (v) {
        case 0:  *name = "divide by zero";              return 4;
        case 1: case 3: *name = "trace exception";      return 8;
        case 4:  *name = "trap-on-overflow";            return 6;
        case 5:  *name = "check exception";             return 5;
        case 6:  *name = "illegal instruction";         return 3;
        case 8: case 12: *name = "stack overflow";      return 28;
        case 11: case 14: *name = "bus error";          return 1;
        case 13: *name = "privilege violation";         return 7;
        case 17: *name = "address error";               return 2;
        default: *name = "unimplemented core routine";  return 12;
    }
}

/* A CPU exception the kernel cannot recover from. Never returns. */
void SystemFault(uint32_t vector, uint32_t address) {
    if (g_systemUp && !g_inSystemError && g_loader_services && g_loader_services->size >= sizeof(LoaderServices) &&
        g_loader_services->system_error) {
        g_inSystemError = 1;
        const char* name; int id = sys_error_for_vector(vector, &name);
        serial_puts("\nSYSTEM ERROR: exception, address ");
        static const char hex[] = "0123456789ABCDEF";
        char line[10]; for (int i = 0; i < 8; i++) line[i] = hex[(address >> (28 - 4 * i)) & 0xF]; line[8] = '\n'; line[9] = 0;
        serial_puts(line);
        __asm__ volatile("cli");
        g_loader_services->system_error((uint32_t)id, name, g_dsatSize ? g_dsat : 0, g_dsatSize);
    }
    SadSun_Crash(vector, address);
}

/* The System Error dialog for a failure the Process Manager finds, not a CPU exception: the fault that ended the program (vector;
 * 0xFFFFFFFF when there was none) and a message under its name, lines split with '\n' (at most three of about 46 characters: the
 * dialog's own room). The loader puts them where it otherwise suggests turning off extensions. Never returns. */
void SystemFaultMessage(uint32_t vector, const char* message) {
    const char* name = "system error"; int id = 0;
    if (vector != 0xFFFFFFFFu) id = sys_error_for_vector(vector, &name);
    char text[200]; unsigned n = 0;
    for (const char* s = name; *s && n < sizeof text - 2; s++) text[n++] = *s;
    text[n++] = '\n';
    for (const char* s = message; s && *s && n < sizeof text - 1; s++) text[n++] = *s;
    text[n] = 0;
    if (g_systemUp && !g_inSystemError && g_loader_services && g_loader_services->size >= sizeof(LoaderServices) &&
        g_loader_services->system_error) {
        g_inSystemError = 1;
        __asm__ volatile("cli");
        g_loader_services->system_error((uint32_t)id, text, g_dsatSize ? g_dsat : 0, g_dsatSize);
    }
    SadSun_Crash((uint32_t)id, 0);
}

/* SysError(id): the Toolbox entry for fatal errors the system detects itself. */
void SysError(int16_t id) {
    static const struct { int16_t id; const char* name; } names[] = {
        {1,"bus error"},{2,"address error"},{3,"illegal instruction"},{4,"divide by zero"},{5,"check exception"},
        {6,"trap-on-overflow"},{7,"privilege violation"},{8,"trace exception"},{12,"unimplemented core routine"},
        {15,"segment loader error"},{25,"out of memory"},{28,"stack overflow"},{41,"Finder not found"},
    };
    const char* name = "system error";
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) if (names[i].id == id) name = names[i].name;
    if (g_systemUp && !g_inSystemError && g_loader_services && g_loader_services->size >= sizeof(LoaderServices) &&
        g_loader_services->system_error) {
        g_inSystemError = 1;
        __asm__ volatile("cli");
        g_loader_services->system_error((uint32_t)id, name, g_dsatSize ? g_dsat : 0, g_dsatSize);
    }
    SadSun_Crash((uint32_t)id, 0);
}
