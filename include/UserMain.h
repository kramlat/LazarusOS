/* Declarations for functions defined in src/Apps/MacPaintApp/macpaint_app.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_USERMAIN_H
#define INCLUDE_USERMAIN_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The entry point of a ring-3 fragment: found by name, called with the launch argument. */
int user_main(long arg);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_USERMAIN_H */
