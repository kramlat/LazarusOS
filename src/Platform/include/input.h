#ifndef HAL_INPUT_H
#define HAL_INPUT_H

#include <stdint.h>
#include "MacTypes.h"

/* Mouse input source selection */
typedef enum {
    kMouseSourcePS2,
    kMouseSourceUSBTablet
} MouseSource;

void hal_input_set_mouse_source(MouseSource src);
Boolean hal_input_ps2_mouse_active(void);
Boolean hal_input_available(void);              /* a keyboard or a pointer is there to answer the system: PS/2 or USB */

void hal_input_poll(void);
void hal_input_get_mouse(Point* mouse_loc);
Boolean hal_input_get_keyboard_state(KeyMap key_map);

#endif /* HAL_INPUT_H */
