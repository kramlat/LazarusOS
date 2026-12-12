/* Declarations for functions defined in src/Toolbox/rom_client.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_TOOLBOX_ROM_CLIENT_H
#define INCLUDE_TOOLBOX_ROM_CLIENT_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"
#include "ToolboxROM_BootExt.h"

#ifdef __cplusplus
extern "C" {
#endif

void rom_client_sync_display(void);
void rom_client_boot(uint32_t magic, uint32_t *mb2_info);

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */
extern const BootExtension* g_boot_extensions;
const void* rom_client_system_fork(uint32_t* size);      /* the System file's resource fork the loader read (NULL: none) */
extern uint32_t g_boot_extension_count;

#endif /* INCLUDE_TOOLBOX_ROM_CLIENT_H */
