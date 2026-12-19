/* polaris.h - AMD Polaris (RX 460-590, RX 540-560): the driver behind the Polaris Graphics Extension. See polaris.c, polaris_dce.c. */
#ifndef POLARIS_H
#define POLARIS_H
#include <stdint.h>
#include <stdbool.h>
#include "pci.h"

/* Finds the card, reports it (PCI, registers, VBIOS) and, when the firmware's framebuffer is on it, takes over its display engine:
 * a ladder of checks, each run only when the one before it checked out, stopping (the firmware framebuffer stays) at the first
 * that does not. */
void Polaris_Probe(void);

/* ---- the display (polaris_dce.c), once the ladder got that far; the Display Manager drives it ---- */
bool     Polaris_DisplayStart(const pci_device_t* d, volatile uint32_t* regs, uint32_t regBytes, const uint8_t* rom, uint32_t romLen);
int      Polaris_ModeCount(void);
bool     Polaris_GetMode(int i, int* w, int* h);
uint8_t* Polaris_BackBuffer(uint32_t* pitch);     /* where the next frame goes (the buffer not on screen); waits for a flip still due */
void     Polaris_Flip(void);                      /* shows that buffer from the next vertical blank */
bool     Polaris_SetMode(int w, int h);           /* a mode from the list: the display is reprogrammed for it */

/* ---- stage 3: the engines (polaris_gfx.c), started by the display ladder once it is done ---- */
typedef struct {
    volatile uint32_t* regs; uint32_t regBytes;
    int chip;                                  /* 10, 11 or 12 */
    uint64_t fbBase;                           /* VRAM's address as the card's memory controller sees it */
    uint64_t vramBytes, barBytes;              /* the VRAM, and how much of it the CPU can reach through BAR 0 */
    uint64_t freeOff;                          /* the first VRAM offset nothing of the display's uses */
} PolarisCard;
bool     Polaris_GfxStart(const PolarisCard* card);
uint8_t* Polaris_MapVram(uint64_t off, uint64_t bytes);      /* VRAM offset -> a CPU address (polaris_dce.c) */
void     Polaris_UDelay(uint32_t us);
uint64_t Polaris_NowUs(void);

#endif
