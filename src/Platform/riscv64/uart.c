#include "uart.h"

#define UART_BASE 0x10000000UL
#define REG(off) (*(volatile uint8_t *)(UART_BASE + (off)))
#define THR 0           /* transmit holding (DLAB 0) / divisor low (DLAB 1) */
#define IER 1           /* interrupt enable / divisor high */
#define FCR 2
#define LCR 3
#define LSR 5
#define LSR_THRE 0x20   /* the transmit holding register is empty */

void uart_init(void) {
    REG(IER) = 0;                   /* polled output */
    REG(LCR) = 0x80;                /* DLAB: set the divisor (QEMU ignores the rate, but real parts need it) */
    REG(THR) = 3;
    REG(IER) = 0;
    REG(LCR) = 0x03;                /* 8N1 */
    REG(FCR) = 0x07;                /* enable and clear the FIFOs */
}

void uart_putc(char c) {
    if (c == '\n') uart_putc('\r');
    while (!(REG(LSR) & LSR_THRE)) {}
    REG(THR) = (uint8_t)c;
}

void uart_puts(const char *s) {
    while (*s) uart_putc(*s++);
}

void uart_put_hex(uint64_t v) {
    uart_puts("0x");
    for (int shift = 60; shift >= 0; shift -= 4) uart_putc("0123456789abcdef"[(v >> shift) & 15]);
}
