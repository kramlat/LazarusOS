/* Declarations for functions defined in src/Toolbox/rom_client.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_TOOLBOX_ROM_CLIENT_H
#define INCLUDE_TOOLBOX_ROM_CLIENT_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

void rom_client_sync_display(void);
void rom_client_boot(uint32_t magic, uint32_t *mb2_info);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_TOOLBOX_ROM_CLIENT_H */
