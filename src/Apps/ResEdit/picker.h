/* picker.h - ResEdit's pickers: what a 'PICK' resource says, and the icon decoders the icon LDEF draws with.
 *
 * A type's items are normally a list of IDs. A 'PICK' resource, named for the type, makes them a grid instead and says which
 * LDEF draws a cell. The LDEFs are built into ResEdit and found by name; the one for the icon types draws the icon itself.
 *
 *   PICK: type (OSType)  flags (16 bits: bit 0 = under each cell show its name, not its ID)
 *         cell width, cell height (16 bits each)  LDEF (OSType)                                  14 bytes
 *
 * Freestanding: no Toolbox, so the host tests build it too. */
#ifndef RESEDIT_PICKER_H
#define RESEDIT_PICKER_H

enum { PK_NAMES = 1 };

typedef struct Pick {
    unsigned long type, ldef;
    unsigned flags;
    int cw, ch;
} Pick;

/* 1 and *p filled when the record is a good one */
int pick_parse(const unsigned char* d, long n, Pick* p);

/* The picture an icon resource of this type holds: 32-bit 0xAARRGGBB pixels (alpha 0 or 255) in px (room for 32 x 32), its width and
 * height. Types: icns (the 32 x 32 or 16 x 16 colour entry, else a legacy entry), ICN# ICON ics# icm# kcs#, icl4 icl8 ics4 ics8 icm4 icm8
 * kcs4 kcs8. Returns 0 for a type that is not an icon, or for data too short or damaged. */
int icon_decode(unsigned long type, const unsigned char* d, long n, unsigned* px, int* w, int* h);

/* An 8 x 8 'PAT ' as 32 x 32 pixels (each of its pixels four across and four down). 0 when the data is not 8 bytes. */
int pat_decode(const unsigned char* d, long n, unsigned* px);

#endif
