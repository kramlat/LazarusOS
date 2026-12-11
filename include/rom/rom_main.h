/* Declarations for functions defined in rom/rom_main.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef ROM_ROM_MAIN_H
#define ROM_ROM_MAIN_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

UInt32 LMGetApplZone(void);
UInt32 LMGetMemTop(void);
UInt32 LMGetSysZone(void);
void   LMSetApplZone(UInt32 v);
void   LMSetMemTop(UInt32 v);
void   LMSetSysZone(UInt32 v);
void BlockMove(const void* src, void* dst, long n);
uint32_t pack_color(uint8_t r, uint8_t g, uint8_t b);
void InvalidateCursor(void);
Boolean IsMenuTrackingNew(void);
void uart_flush(void);
uint8_t hal_inb(uint16_t port);
void hal_outb(uint16_t port, uint8_t v);
const void *rom_boot_system_fork(uint32_t *size);

#ifdef __cplusplus
}
#endif

#endif /* ROM_ROM_MAIN_H */
