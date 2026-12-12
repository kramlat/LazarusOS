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


/* Shared with other source files (formerly extern copies) */
extern uint32_t desk_width;
extern uint32_t desk_height;
extern uint8_t fb_blue_pos;
extern uint8_t fb_bpp;
extern uint8_t fb_red_pos;
extern uint8_t fb_red_size;
extern uint8_t fb_green_pos;
extern uint8_t fb_green_size;
extern uint8_t fb_blue_size;
extern uint32_t fb_height;
extern uint32_t fb_width;
extern uint32_t fb_pitch;
extern void* framebuffer;
extern uint32_t g_total_memory_kb;  /* Actual detected RAM from multiboot2 */
extern void kernel_main(uint32_t magic, uint32_t* mb2_info);
extern QDGlobals qd;


/* Shared with other source files (formerly extern copies) */
extern const char userhello_pef[];
extern const char userhello_pef_end[];
extern const char libtest_pef[];
extern const char libtest_pef_end[];

#endif /* INCLUDE_MAIN_H */
