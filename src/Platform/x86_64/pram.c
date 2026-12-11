/* pram.c - PRAM emulation on EFI variables. See include/Platform/PRAM.h. */
#include <stdint.h>
#include <string.h>
#include "Platform/PRAM.h"
#include "LoaderServices.h"
#include "Platform/include/serial.h"

extern const LoaderServices *g_loader_services;
static uint8_t g_pram[PRAM_SIZE];
static int g_valid, g_ready;

static uint8_t checksum(const uint8_t* p) { uint8_t s = 0; for (int i = 0; i < PRAM_SIZE; i++) if (i != kPramChecksum) s = (uint8_t)(s + p[i]); return (uint8_t)(0 - s); }
static int have_nvram(void) { return g_loader_services && g_loader_services->size >= sizeof(LoaderServices) && g_loader_services->version >= 4 && g_loader_services->pram_load; }

static void defaults(void) {
    memset(g_pram, 0, sizeof g_pram);
    g_pram[0] = 'L'; g_pram[1] = 'Z'; g_pram[2] = 'P'; g_pram[3] = 'R';
    g_pram[kPramVersion] = 1; g_pram[kPramVolume] = 0xFF;
}
static void flush(void) {
    g_pram[kPramChecksum] = checksum(g_pram);
    if (have_nvram() && g_loader_services->pram_store) g_loader_services->pram_store(g_pram);
}

void PRAM_Init(void) {
    uint8_t buf[PRAM_SIZE];
    g_valid = 0;
    if (have_nvram() && g_loader_services->pram_load(buf) && buf[0] == 'L' && buf[1] == 'Z' && buf[2] == 'P' && buf[3] == 'R' && buf[kPramChecksum] == checksum(buf)) {
        memcpy(g_pram, buf, PRAM_SIZE); g_valid = 1;
        serial_puts("PRAM: loaded from NVRAM\n");
    } else {
        defaults();
        serial_puts(have_nvram() ? "PRAM: none or damaged in NVRAM, defaults\n" : "PRAM: no NVRAM access, defaults (not saved)\n");
    }
    g_ready = 1;
}
int PRAM_IsValid(void) { return g_valid; }
void PRAM_Read(unsigned o, void* b, unsigned n) { if (!g_ready) PRAM_Init(); if (o >= PRAM_SIZE) return; if (o + n > PRAM_SIZE) n = PRAM_SIZE - o; memcpy(b, g_pram + o, n); }
void PRAM_Write(unsigned o, const void* b, unsigned n) {
    if (!g_ready) PRAM_Init();
    if (o >= PRAM_SIZE) return;
    if (o + n > PRAM_SIZE) n = PRAM_SIZE - o;
    if (memcmp(g_pram + o, b, n) == 0) return;                 /* unchanged: no NVRAM write */
    memcpy(g_pram + o, b, n); flush();
}
uint8_t PRAM_GetByte(unsigned o) { uint8_t v = 0; PRAM_Read(o, &v, 1); return v; }
void PRAM_SetByte(unsigned o, uint8_t v) { PRAM_Write(o, &v, 1); }
uint16_t PRAM_GetWord(unsigned o) { uint8_t b[2] = {0, 0}; PRAM_Read(o, b, 2); return (uint16_t)(b[0] | (b[1] << 8)); }
void PRAM_SetWord(unsigned o, uint16_t v) { uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) }; PRAM_Write(o, b, 2); }
