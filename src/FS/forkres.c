/* forkres.c - see forkres.h. */
#include "FS/forkres.h"
#include "MemoryMgr/MemoryManager.h"

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }

int ForkRes_Read(VFSFile* f, uint32_t type, int32_t id, uint8_t** out, uint32_t* size) {
    uint32_t fsz = VFS_GetFileSize(f), got = 0; uint8_t h[16];
    if (fsz < 30 || !VFS_SeekFile(f, 0) || !VFS_ReadFile(f, h, 16, &got) || got != 16) return FORKRES_NOTFOUND;
    uint32_t dataOff = be32(h), mapOff = be32(h + 4), dataLen = be32(h + 8), mapLen = be32(h + 12);
    if (mapLen < 30 || (uint64_t)mapOff + mapLen > fsz || (uint64_t)dataOff + dataLen > fsz) return FORKRES_NOTFOUND;
    uint8_t* m = (uint8_t*)NewPtr(mapLen);
    if (!m) return FORKRES_NOMEM;
    if (!VFS_SeekFile(f, mapOff) || !VFS_ReadFile(f, m, mapLen, &got) || got != mapLen) { DisposePtr((Ptr)m); return FORKRES_NOTFOUND; }
    uint32_t typeList = be16(m + 24), rel = 0; int found = 0;
    if (typeList + 2 <= mapLen) {
        uint32_t nTypes = (uint32_t)be16(m + typeList) + 1;
        for (uint32_t i = 0; i < nTypes && !found; i++) {
            const uint8_t* t = m + typeList + 2 + 8 * i;
            if ((uint64_t)typeList + 2 + 8 * (i + 1) > mapLen) break;
            if (be32(t) != type) continue;
            uint32_t count = (uint32_t)be16(t + 4) + 1, refOff = be16(t + 6);
            for (uint32_t j = 0; j < count; j++) {
                const uint8_t* r = m + typeList + refOff + 12 * j;
                if ((uint64_t)typeList + refOff + 12 * (j + 1) > mapLen) break;
                if (id != FORKRES_FIRST && (int16_t)be16(r) != id) continue;
                rel = (uint32_t)r[5] << 16 | (uint32_t)r[6] << 8 | r[7]; found = 1; break;
            }
        }
    }
    DisposePtr((Ptr)m);
    if (!found || (uint64_t)dataOff + rel + 4 > fsz) return FORKRES_NOTFOUND;
    uint8_t lb[4];
    if (!VFS_SeekFile(f, dataOff + rel) || !VFS_ReadFile(f, lb, 4, &got) || got != 4) return FORKRES_NOTFOUND;
    uint32_t len = be32(lb);
    if ((uint64_t)dataOff + rel + 4 + len > fsz) return FORKRES_NOTFOUND;
    uint8_t* b = (uint8_t*)NewPtr(len ? len : 1);
    if (!b) return FORKRES_NOMEM;
    if (len && (!VFS_ReadFile(f, b, len, &got) || got != len)) { DisposePtr((Ptr)b); return FORKRES_NOTFOUND; }
    *out = b; *size = len;
    return 0;
}
