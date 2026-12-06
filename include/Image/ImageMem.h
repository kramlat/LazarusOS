/*
 * ImageMem.h - memory for pictures
 *
 * A wallpaper is megabytes - the decoded picture, the working buffers of the decoder, the screen-sized result - and the
 * Memory Manager's heap is a few. The loader therefore reserves an arena for pictures (see ToolboxROM_BootExt.h) and the
 * decoders take their memory from it through these calls: a first-fit allocator with coalescing, nothing clever.
 * Without an arena (or in the host test) they fall back to malloc/free.
 */
#ifndef IMAGE_MEM_H
#define IMAGE_MEM_H
#include <stddef.h>

void  Img_ArenaInit(void* base, size_t size);       /* the loader's reservation; called once at boot */
int   Img_ArenaReady(void);
void* Img_Malloc(size_t n);
void* Img_Calloc(size_t count, size_t size);
void* Img_Realloc(void* p, size_t n);
void  Img_Free(void* p);
size_t Img_ArenaFree(void);                           /* bytes still free (diagnostics) */
#endif
