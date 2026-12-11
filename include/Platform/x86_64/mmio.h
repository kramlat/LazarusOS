/* Declarations for functions defined in src/Platform/x86_64/mmio.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_PLATFORM_X86_64_MMIO_H
#define INCLUDE_PLATFORM_X86_64_MMIO_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

void* Mmio_Map(uint64_t phys, uint64_t size);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_PLATFORM_X86_64_MMIO_H */
