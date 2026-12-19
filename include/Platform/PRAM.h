/* PRAM.h - parameter RAM, emulated: 256 bytes that survive restarts, kept in the firmware's NVRAM as the
 * EFI variable "PRAM" (through the EFI loader's resident routines; see LoaderServices.h). The classic
 * ReadXPRam/WriteXPRam/InitUtil model: the system reads it at startup and writes a setting through when
 * it changes. Offsets below are LazarusOS's own layout; unused bytes stay zero and may be claimed later. */
#ifndef LZ_PRAM_H
#define LZ_PRAM_H
#include <stdint.h>

#define PRAM_SIZE 256
enum {
    kPramMagic       = 0,    /* 'L' 'Z' 'P' 'R' */
    kPramVersion     = 4,    /* u8, 1 */
    kPramChecksum    = 5,    /* u8: sum of every other byte, negated */
    kPramMonitor2W   = 8,    /* u16 LE: the second monitor's width  (0 = never set) */
    kPramMonitor2H   = 10,   /* u16 LE: its height */
    kPramMirror      = 12,   /* u8: 1 = video mirroring on */
    kPramVolume      = 13,   /* u8: 0..7, 0xFF = never set */
    kPramMainW       = 16,   /* u16 LE: the main screen's width, read by the EFI loader to pick the GOP mode (0 = default) */
    kPramMainH       = 18,   /* u16 LE: its height */
    kPramAlertSnd    = 20,   /* u16 LE: the ID of the System file's 'snd ' resource that is the alert sound (0 = never set, Simple Beep) */
    kPramSelection   = 32,   /* u32 LE: the Appearance variation (selection colour, 0xAARRGGBB); 0 = never set, the default purple */
    kPramHighlight   = 36,   /* u32 LE: the Appearance highlight colour; 0 = never set */
    kPramScrollArrows = 40,  /* u8: 0 one at each end, 1 together at the bottom / right end */
    kPramCompositing = 41,   /* u8: what the Compositing Extension draws - bit 0 set: XOR drag outlines, not translucent; bit 1 set: no
                                shadows; bit 2 set: opaque menu bar and menus. 0 (never set): all on */
    kPramThemeName   = 44,   /* 32 bytes: the Appearance theme's name, NUL-terminated; empty = Zinc */
    kPramWallMode    = 80,   /* u8: 0 = no wallpaper, else the Wallpaper mode + 1 */
    kPramWallName    = 81,   /* 32 bytes: the picture's file name in System Folder:Appearance:Desktop Pictures, NUL-terminated */
    kPramFirstFree   = 120
};

void PRAM_Init(void);                                         /* load from NVRAM; defaults if there is none or it is damaged */
int  PRAM_IsValid(void);                                      /* 1 if what is held came from NVRAM (a previous run's settings) */
void PRAM_Read(unsigned offset, void* buf, unsigned length);  /* ReadXPRam */
void PRAM_Write(unsigned offset, const void* buf, unsigned length);   /* WriteXPRam: updates and writes through to NVRAM */
uint8_t  PRAM_GetByte(unsigned offset);
void     PRAM_SetByte(unsigned offset, uint8_t v);
uint16_t PRAM_GetWord(unsigned offset);
void     PRAM_SetWord(unsigned offset, uint16_t v);
#endif
