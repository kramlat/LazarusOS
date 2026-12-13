/* SystemFileWriter.c - stores the System file's new resource fork on the boot volume. The data fork (the kernel) is not touched. */
#include "ResourceMgr/SystemFileWriter.h"
#include "ResourceMgr/ResourceMgr.h"
#include "FileManagerTypes.h"
#include "FS/vfs.h"
#include "FS/vfs_ops.h"
#include "MemoryMgr/MemoryManager.h"
#include "ResourceMgr/SystemPreferences.h"
#include <string.h>

static OSErr write_fork(const void* image, UInt32 size) {
    VRefNum v = VFS_GetBootVRef(); CatEntry sys, f;
    if (!VFS_Lookup(v, 2, "System Folder", &sys) || !VFS_Lookup(v, sys.id, "System", &f)) return fnfErr;
    VFSFile* h = VFS_OpenFile(v, f.id, true);
    if (!h) return ioErr;
    uint32_t put = 0;
    bool ok = VFS_WriteFile(h, image, size, &put) && put == size && VFS_SetFileSize(h, size);
    VFS_CloseFile(h);
    return ok ? noErr : ioErr;
}


static void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void put16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

/* a direct-color ppat, as scripts/mkppat.pl lays it out: xRGB pixels, and an 8x8 1-bit fallback thresholded at mid-grey */
static Handle encode_ppat(const uint32_t* tile, int w, int h) {
    uint32_t n = 78 + (uint32_t)w * (uint32_t)h * 4;
    Handle hd = NewHandle(n);
    if (!hd) return NULL;
    HLock(hd);
    uint8_t* d = (uint8_t*)*hd;
    memset(d, 0, n);
    put16(d, 2); put32(d + 2, 28); put32(d + 6, 78);
    put16(d + 14, 0xFFFF);
    for (int y = 0; y < 8; y++) {
        uint8_t b = 0;
        for (int x = 0; x < 8; x++) {
            uint32_t c = tile[(size_t)(y * h / 8) * (size_t)w + (size_t)(x * w / 8)];
            unsigned lum = (((c >> 16) & 255) * 30 + ((c >> 8) & 255) * 59 + (c & 255) * 11) / 100;
            b = (uint8_t)((b << 1) | (lum < 128 ? 1 : 0));
        }
        d[20 + y] = b;
    }
    uint8_t* pm = d + 28;
    put16(pm + 4, 0x8000u | (uint32_t)(w * 4)); put16(pm + 10, (uint32_t)h); put16(pm + 12, (uint32_t)w);
    put32(pm + 22, 0x00480000u); put32(pm + 26, 0x00480000u);                  /* hRes, vRes: 72 dpi */
    put16(pm + 30, 16); put16(pm + 32, 32); put16(pm + 34, 3); put16(pm + 36, 8);   /* RGBDirect, 32 bits a pixel, 3 components of 8 bits */
    uint8_t* px = d + 78;
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) { px[4 * i] = 0; px[4 * i + 1] = (uint8_t)(tile[i] >> 16); px[4 * i + 2] = (uint8_t)(tile[i] >> 8); px[4 * i + 3] = (uint8_t)tile[i]; }
    HUnlock(hd);
    return hd;
}


bool SystemFile_SetDesktopPattern(const uint32_t* tile, int w, int h) {
    if (!tile || w < 1 || h < 1 || w > 512 || h > 512) return false;
    Handle nh = encode_ppat(tile, w, h);
    if (!nh) return false;
    bool ok = SetSystemResourceData(0x70706174u /* ppat */, kDesktopPatternID, *nh, (UInt32)GetHandleSize(nh));
    DisposeHandle(nh);
    if (!ok) return false;
    UpdateResFile(0);                                        /* now, not in a couple of seconds: the desktop reads it back from the file */
    return ResError() == noErr;
}

void SystemFile_Init(void) { ResMgr_SetSystemForkWriter(write_fork); }
void SystemFile_Flush(void) { UpdateResFile(0); }
