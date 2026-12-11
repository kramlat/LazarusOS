/* Declarations for functions defined in src/main.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_MAIN_H
#define INCLUDE_MAIN_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

void CursorLift(void);
void CursorDrop(void);
void Pointer_Composite(uint32_t* dst, uint32_t pitchDwords, uint32_t w, uint32_t h);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_MAIN_H */
