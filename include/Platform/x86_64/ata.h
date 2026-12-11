/* Declarations for functions defined in src/Platform/x86_64/ata.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_PLATFORM_X86_64_ATA_H
#define INCLUDE_PLATFORM_X86_64_ATA_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

bool hal_storage_usb_map(int drive_index, uint8_t* dev, uint8_t* lun);

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */
extern int hal_storage_get_drive_count(void);
extern OSErr hal_storage_init(void);

#endif /* INCLUDE_PLATFORM_X86_64_ATA_H */
