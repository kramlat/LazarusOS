/* Declarations for functions defined in src/Platform/x86_64/ps2.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_PLATFORM_X86_64_PS2_H
#define INCLUDE_PLATFORM_X86_64_PS2_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

Boolean MouseRightHeld(void);
Boolean PS2_InputPresent(void);          /* a PS/2 keyboard answered its reset, or the mouse did */

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */
extern uint8_t GetMouseButtons(void);
extern UInt16 GetPS2Modifiers(void);

#endif /* INCLUDE_PLATFORM_X86_64_PS2_H */
