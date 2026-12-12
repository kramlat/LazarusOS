/* suitcase.c - lists the safe resources in a suitcase file's resource fork (see Finder/suitcase.h). Only the fork's header and map are read. */
#include <string.h>
#include "Finder/suitcase.h"
#include "FS/vfs_ops.h"
#include "MemoryMgr/MemoryManager.h"

#define kResProtected 0x08

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }

bool Suitcase_TypeIsSafe(uint32_t t) {
    switch (t) {
        case 0x736E6420: /* 'snd ' */
        case 0x4B434852: /* 'KCHR' */ case 0x6B637323: /* 'kcs#' */ case 0x6B637334: /* 'kcs4' */ case 0x6B637338: /* 'kcs8' */
        case 0x464F4E44: /* 'FOND' */ case 0x4E464E54: /* 'NFNT' */ case 0x464F4E54: /* 'FONT' */ case 0x73666E74: /* 'sfnt' */
            return true;
        default: return false;
    }
}

bool Suitcase_IsDeskAccessory(int16_t id, uint8_t attrs, const char* name) {
    return !(attrs & kResProtected) && name[0] != '.' && id >= 12 && id <= 31;
}

int Suitcase_List(VRefNum vref, FileID file, SuitcaseItem* out, int max) {
    VFSFile* f = VFS_OpenFile(vref, file, true);
    if (!f) return 0;
    uint8_t hdr[16]; uint32_t got = 0;
    int n = 0;
    if (!VFS_ReadFile(f, hdr, sizeof hdr, &got) || got != sizeof hdr) { VFS_CloseFile(f); return 0; }
    uint32_t mapOff = be32(hdr + 4), mapLen = be32(hdr + 12), size = VFS_GetFileSize(f);
    if (mapLen < 30 || mapLen > 0x100000u || mapOff > size || mapLen > size - mapOff) { VFS_CloseFile(f); return 0; }   /* no map, or not a resource fork */
    Handle h = NewHandle((Size)mapLen);
    if (!h) { VFS_CloseFile(f); return 0; }
    HLock(h);
    uint8_t* m = (uint8_t*)*h;
    if (VFS_SeekFile(f, mapOff) && VFS_ReadFile(f, m, mapLen, &got) && got == mapLen) {
        uint32_t tl = be16(m + 24), nl = be16(m + 26);
        if (tl + 2 <= mapLen) {
            uint32_t types = (uint32_t)be16(m + tl) + 1;
            for (uint32_t t = 0; t < types && tl + 2 + (t + 1) * 8 <= mapLen; t++) {
                const uint8_t* te = m + tl + 2 + t * 8;
                uint32_t type = be32(te), count = (uint32_t)be16(te + 4) + 1, rl = tl + be16(te + 6);
                if (type != 0x44525652 && !Suitcase_TypeIsSafe(type)) continue;
                for (uint32_t i = 0; i < count && n < max && rl + (i + 1) * 12 <= mapLen; i++) {
                    const uint8_t* r = m + rl + i * 12;
                    SuitcaseItem* it = &out[n];
                    it->type = type; it->id = (int16_t)be16(r); it->attrs = r[4]; it->name[0] = 0;
                    uint16_t no = be16(r + 2);
                    if (no != 0xFFFF && nl + no < mapLen) {
                        uint32_t len = m[nl + no];
                        if (len >= sizeof it->name) len = sizeof it->name - 1;
                        if (nl + no + 1 + len <= mapLen) { memcpy(it->name, m + nl + no + 1, len); it->name[len] = 0; }
                    }
                    if (type == 0x44525652 && !Suitcase_IsDeskAccessory(it->id, it->attrs, it->name)) continue;
                    if (!it->name[0]) {                                      /* "snd 128": the type without its padding, then the ID */
                        char ty[5] = { (char)(type >> 24), (char)(type >> 16), (char)(type >> 8), (char)type, 0 };
                        for (int k = 3; k > 0 && ty[k] == ' '; k--) ty[k] = 0;
                        int v = it->id, neg = v < 0, k = 0; char dig[8];
                        if (neg) v = -v;
                        do { dig[k++] = (char)('0' + v % 10); v /= 10; } while (v && k < 7);
                        int o = 0; for (int q = 0; ty[q] && o < 20; q++) it->name[o++] = ty[q];
                        it->name[o++] = ' '; if (neg) it->name[o++] = '-';
                        while (k) it->name[o++] = dig[--k];
                        it->name[o] = 0;
                    }
                    n++;
                }
            }
        }
    }
    DisposeHandle(h);
    VFS_CloseFile(f);
    return n;
}
