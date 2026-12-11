/* Declarations for functions defined in src/Apps/SimpleText/SimpleText.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_APPS_SIMPLETEXT_SIMPLETEXT_H
#define INCLUDE_APPS_SIMPLETEXT_SIMPLETEXT_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

Boolean SimpleText_OwnsWindow(WindowPtr w);
void SimpleText_BringToFront(void);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_APPS_SIMPLETEXT_SIMPLETEXT_H */
