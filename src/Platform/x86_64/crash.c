/* crash.c - SadSun_Crash: the kernel's way to the Sad Sun.
 *
 * The Sad Sun itself lives in the EFI loader, which stays resident as part of the toolkit (see
 * include/LoaderServices.h): the loader and the kernel show the very same screen, with the same chime.
 * The kernel only needs the pointer the loader handed over at boot. Self-contained: safe from any
 * fault or panic path. */
#include "crash.h"
#include "LoaderServices.h"
#include "Platform/include/serial.h"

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
