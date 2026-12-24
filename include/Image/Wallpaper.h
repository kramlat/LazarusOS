/*
 * Wallpaper.h - a picture laid on the desktop
 *
 * Wallpaper_Compose turns a decoded picture into a screen-sized 0xFFRRGGBB buffer the way the old Desktop Pictures panel's
 * Position menu laid it out. The rest (Wallpaper_Set and friends) finds the picture file, remembers the choice in
 * parameter RAM, and hands the result to the Pattern Manager, which the desktop and the startup screen paint from.
 */
#ifndef WALLPAPER_H
#define WALLPAPER_H
#include <stdint.h>
#include <stdbool.h>
#include "Image/ImageDecode.h"

typedef enum {
    WP_TILE = 0,        /* the picture at its own size, repeated */
    WP_CENTER,          /* its own size, in the middle, the rest the background colour */
    WP_SCALE,           /* stretched to the screen's shape */
    WP_FILL,            /* scaled to cover the screen keeping its shape, the overhang cropped */
    WP_FIT,             /* scaled to fit inside the screen keeping its shape, the rest the background colour */
    WP_MODES
} WallpaperMode;

/* out receives sw*sh pixels (0xFFRRGGBB). Pictures with transparency are laid over the background, which is the tile (tw*th pixels,
 * repeated by screen position - the desktop pattern) when one is given, else the colour `bg`; the edges a
 * Center or Fit picture leaves exposed show it. Returns false on a bad argument. */
bool Wallpaper_Compose(const ImageRGBA* img, int mode, int sw, int sh, uint32_t bg, const uint32_t* tile, int tw, int th, uint32_t* out);

/* ---- in the system (WallpaperState.c) ---- */
bool Wallpaper_Set(const char* fileName, int mode);   /* a file of System Folder:Appearance:Desktop Pictures; saves the choice; false if it cannot be shown */
void Wallpaper_Remove(void);                          /* back to the desktop pattern; saves */
bool Wallpaper_Refresh(void);                         /* lay the current picture out again, over the desktop pattern now in use (the pattern is applied after the boot-time restore) */
uint32_t* Wallpaper_LayoutOver(const uint32_t* tile, int tw, int th, int* w, int* h);   /* the current picture laid out over another pattern, screen-sized, for a preview; free with Wallpaper_LayoutDone; 0 if none */
void Wallpaper_LayoutDone(uint32_t* buf);
void Wallpaper_PreviewRelease(void);                  /* drop the decoded copy kept for previews (the Desktop tab closing) */
bool Wallpaper_CoversPattern(void);                   /* the picture hides the desktop pattern completely */
bool Wallpaper_Override(const char* fileName);        /* show a file of Desktop Pictures for a while, filling the screen, without making it the choice; false if it cannot be shown */
void Wallpaper_EndOverride(void);                      /* the user's own wallpaper (or the pattern) again */
bool Wallpaper_Restore(void);                         /* from parameter RAM, at boot; true if a wallpaper is now set */
bool Wallpaper_Current(char* name, int cap, int* mode);   /* the file and mode in use; false if none */
int  Wallpaper_Count(void);                           /* files in Desktop Pictures */
bool Wallpaper_NameAt(int index, char* name, int cap);
bool Wallpaper_SetFile(int vref, long dir, const char* fileName, int mode);   /* a file from anywhere (a Standard File choice); only the Desktop Pictures folder's files are remembered */
bool Wallpaper_PicturesFolder(int* vref, long* dir);  /* where Place Picture opens */
bool Wallpaper_SetMode(int mode);
bool Wallpaper_Relayout(void);                        /* the current picture laid out again for the present screen size (after a resolution change) */                     /* re-lays the current picture */
#endif
