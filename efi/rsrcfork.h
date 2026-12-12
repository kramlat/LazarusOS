/*
 * rsrcfork.h - reading a classic resource fork (the System file's) in memory, for the loaders.
 */
#ifndef LZ_RSRCFORK_H
#define LZ_RSRCFORK_H

#include <stdint.h>

static uint32_t rf32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t rf16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

/* Finds resource (type, id) in a resource fork; returns its data and length, or 0. */
static const uint8_t *rf_find(const uint8_t *f, uint64_t n, uint32_t type, int16_t id, uint32_t *len) {
    if (n < 256) return 0;
    uint32_t dOff = rf32(f), mOff = rf32(f + 4), mLen = rf32(f + 12);
    if ((uint64_t)mOff + mLen > n || mLen < 30) return 0;
    const uint8_t *m = f + mOff, *t = m + rf16(m + 24);
    int nt = (int16_t)rf16(t) + 1;
    for (int i = 0; i < nt; i++) {
        const uint8_t *te = t + 2 + 8 * i;
        if (rf32(te) != type) continue;
        int cnt = rf16(te + 4) + 1;
        for (int j = 0; j < cnt; j++) {
            const uint8_t *re = t + rf16(te + 6) + 12 * j;
            if ((int16_t)rf16(re) != id) continue;
            uint32_t off = rf32(re + 4) & 0xFFFFFF;
            if ((uint64_t)dOff + off + 4 > n) return 0;
            *len = rf32(f + dOff + off);
            return f + dOff + off + 4;
        }
    }
    return 0;
}

#endif /* LZ_RSRCFORK_H */
