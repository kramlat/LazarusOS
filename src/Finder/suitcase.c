/* suitcase.c - what a suitcase holds and what may go into one (see Finder/suitcase.h). Listing reads only the fork's header and map. */
#include <string.h>
#include "Finder/suitcase.h"
#include "Finder/suitcase_ops.h"
#include "FS/vfs_ops.h"
#include "MemoryMgr/MemoryManager.h"
#include "ResourceMgr/ResourceMgr.h"

#define kResProtected 0x08

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }

SuitcaseClass Suitcase_ClassOf(uint32_t t, int16_t id, uint8_t attrs, const char* name) {
    switch (t) {
        case 0x736E6420: /* 'snd ' - a protected one (Simple Beep) is the system's own */
            return attrs & kResProtected ? kClassSystem : kClassOther;
        case 0x4B434852: /* 'KCHR' */ case 0x6B637323: /* 'kcs#' */ case 0x6B637334: /* 'kcs4' */ case 0x6B637338: /* 'kcs8' */
            return kClassOther;
        case 0x464F4E44: /* 'FOND' */ case 0x4E464E54: /* 'NFNT' */ case 0x464F4E54: /* 'FONT' */ case 0x73666E74: /* 'sfnt' */
            return kClassFont;
        case 0x44525652: /* 'DRVR' */
            return !(attrs & kResProtected) && name[0] != '.' && id >= 12 && id <= 31 ? kClassDA : kClassSystem;
        default: return kClassSystem;
    }
}

SuitcaseDest Suitcase_DestOfFileType(uint32_t t) {
    switch (t) {
        case 0x7A737973: case 0x5A535953: return kDestSystem;      /* 'zsys', 'ZSYS' */
        case 0x4646494C: return kDestFont;                         /* 'FFIL' */
        case 0x6466696C: case 0x4446494C: return kDestDA;          /* 'dfil', 'DFIL' */
        case 0x73756974: return kDestSuit;                         /* 'suit' */
        default: return kDestNone;
    }
}

bool Suitcase_Lists(SuitcaseDest d, SuitcaseClass c) {
    switch (d) {
        case kDestSystem: return c == kClassOther || c == kClassDA;
        case kDestFont:   return c == kClassFont;
        case kDestDA:     return c == kClassDA;
        case kDestSuit:   return c == kClassOther;
        default:          return false;
    }
}

SuitcaseDecision Suitcase_Decide(SuitcaseDest d, SuitcaseClass c, bool idTaken, const char** message) {
    static const char kSystem[] = "That is part of the system and cannot be moved.";
    static const char kFont[]   = "Fonts belong in a font suitcase. Put it in the Fonts folder instead.";
    static const char kDA[]     = "Desk accessories can't be installed in the System file. Put it in the Apple Menu Items folder instead.";
    static const char kOnlyFont[] = "A font suitcase holds only fonts.";
    static const char kOnlyDA[]   = "A desk accessory suitcase holds only desk accessories.";
    const char* why = NULL;
    switch (d) {
        case kDestSystem: case kDestSuit:
            if (c == kClassFont) why = d == kDestSystem ? kFont : "Fonts belong in a font suitcase.";
            else if (c == kClassDA) why = d == kDestSystem ? kDA : "Desk accessories belong in a desk accessory suitcase.";
            else if (c == kClassSystem) why = kSystem;
            break;
        case kDestFont: if (c != kClassFont) why = c == kClassSystem ? kSystem : kOnlyFont; break;
        case kDestDA:   if (c != kClassDA)   why = c == kClassSystem ? kSystem : kOnlyDA; break;
        default: why = kSystem; break;
    }
    if (why) { if (message) *message = why; return kDropRefuse; }
    return idTaken ? kDropRenumber : kDropAccept;
}

bool Suitcase_IsBlessed(VRefNum vref, FileID file) {
    CatEntry sys, f;
    VRefNum b = VFS_GetBootVRef();
    return vref == b && VFS_Lookup(b, 2, "System Folder", &sys) && VFS_Lookup(b, sys.id, "System", &f) && f.id == file;
}

int Suitcase_List(VRefNum vref, FileID file, SuitcaseDest dest, SuitcaseItem* out, int max) {
    if (Suitcase_IsBlessed(vref, file)) UpdateResFile(0);      /* the file is read as it is on the volume: its pending changes go out first */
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
                    if (!Suitcase_Lists(dest, Suitcase_ClassOf(type, it->id, it->attrs, it->name))) continue;      /* not for this kind of suitcase */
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
