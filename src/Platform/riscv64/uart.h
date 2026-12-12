/* NS16550 console of the QEMU virt machine (the first serial port, at 0x10000000). */
#ifndef LZ_RISCV64_UART_H
#define LZ_RISCV64_UART_H

#include <stdint.h>

void uart_init(void);
void uart_putc(char c);
void uart_puts(const char *s);
void uart_put_hex(uint64_t v);

#endif /* LZ_RISCV64_UART_H */
