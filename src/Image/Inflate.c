/*
 * Inflate.c - the deflate decompressor (RFC 1951) for PNG's IDAT data
 *
 * Codes are decoded from canonical Huffman tables kept as "how many codes of each length" plus the symbols in code order;
 * a code is read one bit at a time and matched against the first code of each length. Small, with no big tables to build,
 * and fast enough for a wallpaper. Every read is bounds-checked.
 */
#include "Image/ImageDecode.h"

typedef struct { const uint8_t* in; size_t len, pos; uint32_t buf; int cnt; int bad; } Bits;

static uint32_t NeedBits(Bits* b, int n) {                         /* n <= 16 */
    while (b->cnt < n) {
        uint32_t next = 0;
        if (b->pos < b->len) next = b->in[b->pos]; else if (b->pos >= b->len + 4) b->bad = 1;   /* a few zero bytes past the end are tolerated, then it is an error */
        b->pos++;
        b->buf |= next << b->cnt; b->cnt += 8;
    }
    uint32_t v = b->buf & ((1u << n) - 1);
    b->buf >>= n; b->cnt -= n;
    return v;
}

typedef struct { uint16_t count[16]; uint16_t sym[320]; } Huff;

static int BuildHuff(Huff* h, const uint8_t* lengths, int n) {
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int i = 0; i < n; i++) h->count[lengths[i]]++;
    h->count[0] = 0;
    int left = 1;                                                   /* an over-subscribed set is an error; incomplete is allowed */
    for (int l = 1; l < 16; l++) { left <<= 1; left -= h->count[l]; if (left < 0) return -1; }
    uint16_t offs[16]; offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = (uint16_t)(offs[l] + h->count[l]);
    for (int i = 0; i < n; i++) if (lengths[i]) h->sym[offs[lengths[i]]++] = (uint16_t)i;
    return 0;
}

static int DecodeSym(Bits* b, const Huff* h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= (int)NeedBits(b, 1);
        if (b->bad) return -1;
        int count = h->count[len];
        if (code - count < first) return h->sym[index + (code - first)];
        index += count; first += count; first <<= 1; code <<= 1;
    }
    return -1;
}

static const uint16_t kLenBase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const uint8_t  kLenExtra[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const uint16_t kDistBase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const uint8_t  kDistExtra[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

static int Codes(Bits* b, uint8_t* out, size_t cap, size_t* o, const Huff* lit, const Huff* dist) {
    for (;;) {
        int s = DecodeSym(b, lit);
        if (s < 0) return -1;
        if (s < 256) { if (*o >= cap) return -1; out[(*o)++] = (uint8_t)s; }
        else if (s == 256) return 0;
        else {
            s -= 257;
            if (s >= 29) return -1;
            size_t len = (size_t)kLenBase[s] + NeedBits(b, kLenExtra[s]);
            int d = DecodeSym(b, dist);
            if (d < 0 || d >= 30) return -1;
            size_t off = (size_t)kDistBase[d] + NeedBits(b, kDistExtra[d]);
            if (b->bad || off > *o || *o + len > cap) return -1;
            for (size_t i = 0; i < len; i++) { out[*o] = out[*o - off]; (*o)++; }
        }
    }
}

long Inflate_Raw(const uint8_t* in, size_t inLen, uint8_t* out, size_t outCap) {
    Bits b = { in, inLen, 0, 0, 0, 0 };
    size_t o = 0;
    int last;
    do {
        last = (int)NeedBits(&b, 1);
        int type = (int)NeedBits(&b, 2);
        if (b.bad) return -1;
        if (type == 0) {                                            /* stored */
            b.buf = 0; b.cnt = 0;                                   /* to the byte boundary (the bit buffer holds < 8 spare bits) */
            if (b.pos + 4 > inLen) return -1;
            size_t len = (size_t)(in[b.pos] | (in[b.pos + 1] << 8)), nlen = (size_t)(in[b.pos + 2] | (in[b.pos + 3] << 8));
            b.pos += 4;
            if ((len ^ 0xFFFF) != nlen || b.pos + len > inLen || o + len > outCap) return -1;
            for (size_t i = 0; i < len; i++) out[o++] = in[b.pos++];
        } else if (type == 1 || type == 2) {
            Huff lit, dist; uint8_t lengths[320];
            if (type == 1) {
                int i = 0;
                for (; i < 144; i++) lengths[i] = 8;
                for (; i < 256; i++) lengths[i] = 9;
                for (; i < 280; i++) lengths[i] = 7;
                for (; i < 288; i++) lengths[i] = 8;
                BuildHuff(&lit, lengths, 288);
                for (i = 0; i < 30; i++) lengths[i] = 5;
                BuildHuff(&dist, lengths, 30);
            } else {
                int nlen = (int)NeedBits(&b, 5) + 257, ndist = (int)NeedBits(&b, 5) + 1, ncode = (int)NeedBits(&b, 4) + 4;
                if (nlen > 286 || ndist > 30) return -1;
                static const uint8_t order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
                uint8_t cl[19] = {0};
                for (int i = 0; i < ncode; i++) cl[order[i]] = (uint8_t)NeedBits(&b, 3);
                Huff clh; if (BuildHuff(&clh, cl, 19) < 0) return -1;
                int idx = 0;
                while (idx < nlen + ndist) {
                    int sym = DecodeSym(&b, &clh);
                    if (sym < 0) return -1;
                    if (sym < 16) lengths[idx++] = (uint8_t)sym;
                    else {
                        int rep, val = 0;
                        if (sym == 16) { if (idx == 0) return -1; val = lengths[idx - 1]; rep = 3 + (int)NeedBits(&b, 2); }
                        else if (sym == 17) rep = 3 + (int)NeedBits(&b, 3);
                        else rep = 11 + (int)NeedBits(&b, 7);
                        if (idx + rep > nlen + ndist) return -1;
                        while (rep--) lengths[idx++] = (uint8_t)val;
                    }
                    if (b.bad) return -1;
                }
                if (lengths[256] == 0) return -1;
                if (BuildHuff(&lit, lengths, nlen) < 0 || BuildHuff(&dist, lengths + nlen, ndist) < 0) return -1;
            }
            if (Codes(&b, out, outCap, &o, &lit, &dist) < 0) return -1;
        } else return -1;
        if (b.bad) return -1;
    } while (!last);
    return (long)o;
}
