/* Platform/Serial.h - the serial console: output for the kernel's log, and input where the platform has it.
 * (Moved out of System71StdLib.h.) */
#ifndef PLATFORM_SERIAL_H
#define PLATFORM_SERIAL_H
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

/* Serial output functions */
void serial_init(void);
void serial_putchar(char c);
void serial_puts(const char* str);
void serial_printf(const char* fmt, ...);
int serial_data_ready(void);
char serial_getchar(void);
void serial_print_hex(uint32_t value);
#if defined(__aarch64__)
void serial_set_pl011_base(uintptr_t base);
#endif

/* Compatibility aliases used by some platform ports */
#define Serial_WriteString(...) serial_printf(__VA_ARGS__)
#define Serial_Printf(...)      serial_printf(__VA_ARGS__)

#endif /* PLATFORM_SERIAL_H */
