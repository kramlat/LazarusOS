#include "Platform/include/boot.h"
#include "SystemInternal.h"
#include "System71StdLib.h"
#include <stdint.h>

#if defined(__x86_64__)
/* Attach the resident Toolbox ROM the EFI loader placed in memory. Must precede
 * anything that allocates: the Memory Manager lives in the ROM. */
extern void rom_client_boot(uint32_t magic, uint32_t* mb2_info);
#endif

/* Forward declaration of kernel main */
extern void kernel_main(uint32_t magic, uint32_t* mb2_info);

void boot_main(uint32_t magic, uint32_t* mb2_info) {
    /* Use serial_puts directly to bypass logging system during early boot */
    extern void serial_puts(const char* str);
#if defined(__aarch64__)
    extern void uart_puts(const char *s);
#endif

    /* Ensure PowerPC serial hardware is configured even if OF console is absent. */
    serial_init();

    serial_puts("BOOT:M\n");  /* Entry marker */

#if defined(__x86_64__)
    rom_client_boot(magic, mb2_info);
#endif

    hal_boot_init(mb2_info);

    serial_puts("BOOT:H\n");  /* After hal_boot_init */

    serial_puts("BOOT\n");
    serial_puts("BOOT:K\n");  /* Before kernel_main */

    /* Call the kernel main function */
    kernel_main(magic, mb2_info);

    serial_puts("BOOT:EXIT\n");  /* If kernel_main returns */
}
