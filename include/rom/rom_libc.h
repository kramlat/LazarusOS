/* Declarations for functions defined in rom/rom_libc.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef ROM_ROM_LIBC_H
#define ROM_ROM_LIBC_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

uint64_t udiv64(uint64_t num, uint64_t den);
void c2pstrcpy(unsigned char *pstr, const char *cstr);

#ifdef __cplusplus
}
#endif

#endif /* ROM_ROM_LIBC_H */
