/*
 * JpegDecode.c - JPEG (ITU T.81): baseline and progressive Huffman, 8-bit, 1/3/4 components, any sampling, restart markers
 *
 * All scans are decoded into per-component coefficient arrays first (that is what progressive needs), then each block is
 * dequantised and run through an integer inverse DCT, the chroma planes are upsampled and the colours converted to RGB.
 * No floating point is used, so the same code runs in the kernel. Arithmetic coding, lossless and 12-bit files are refused.
 */
#include "Image/ImageDecode.h"
#include "Image/ImageMem.h"
#include <string.h>

static const uint8_t kZigzag[64] = {
     0, 1, 8,16, 9, 2, 3,10,17,24,32,25,18,11, 4, 5,12,19,26,33,40,48,41,34,27,20,13, 6, 7,14,21,28,
    35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63 };

typedef struct { uint8_t bits[17]; uint8_t val[256]; int32_t maxcode[18]; int32_t valptr[17]; int32_t mincode[17]; int built; } Huff;
typedef struct {
    int id, h, v, tq;
    int bw, bh;                         /* storage size in blocks (padded to whole MCUs) */
    int cw, ch;                         /* the component's real size in samples */
    int16_t* coef;
    uint8_t* plane;                     /* bw*8 x bh*8 samples after the IDCT */
    int dcPred;
    int td, ta;
} Comp;

typedef struct {
    const uint8_t* d; size_t n, pos;
    uint32_t buf; int cnt; int marker;  /* marker: nonzero once a marker is reached inside entropy data */
    uint16_t qt[4][64];
    Huff dc[4], ac[4];
    int w, h, ncomp, progressive, hmax, vmax, ri, adobe, adobeTransform;
    Comp comp[4];
    int eobrun;
} Jpg;

static void BuildHuff(Huff* t) {
    int code = 0, k = 0;
    for (int l = 1; l <= 16; l++) {
        t->valptr[l] = k; t->mincode[l] = code;
        code += t->bits[l]; k += t->bits[l];
        t->maxcode[l] = t->bits[l] ? code - 1 : -1;
        code <<= 1;
    }
    t->maxcode[17] = 0x7FFFFFFF;
    t->built = 1;
}

/* ---- the entropy-coded bit stream -------------------------------------------------------------------------------- */
static void Fill(Jpg* j) {
    while (j->cnt <= 24) {
        uint32_t b = 0;
        if (!j->marker && j->pos < j->n) {
            b = j->d[j->pos];
            if (b == 0xFF) {
                uint8_t nx = j->pos + 1 < j->n ? j->d[j->pos + 1] : 0xD9;
                if (nx == 0) j->pos += 2;                             /* a stuffed 0xFF */
                else { j->marker = nx; b = 0; }                       /* a real marker: feed zeros, leave it for the caller */
            } else j->pos++;
        } else j->marker = j->marker ? j->marker : 0xD9;
        j->buf |= b << (24 - j->cnt); j->cnt += 8;
    }
}
static int GetBits(Jpg* j, int n) {
    if (n == 0) return 0;
    if (j->cnt < n) Fill(j);
    int v = (int)(j->buf >> (32 - n));
    j->buf <<= n; j->cnt -= n;
    return v;
}
static int GetBit(Jpg* j) { return GetBits(j, 1); }
static int Decode(Jpg* j, const Huff* t) {
    int code = 0;
    for (int l = 1; l <= 16; l++) {
        code = (code << 1) | GetBit(j);
        if (t->maxcode[l] >= 0 && code <= t->maxcode[l] && code >= t->mincode[l]) {
            int idx = t->valptr[l] + code - t->mincode[l];
            return idx < 256 ? t->val[idx] : -1;
        }
    }
    return -1;
}
static int Extend(int v, int t) { return v < (1 << (t - 1)) ? v - (1 << t) + 1 : v; }

static void ResetBits(Jpg* j) { j->buf = 0; j->cnt = 0; }

/* ---- one block -------------------------------------------------------------------------------------------------- */
static int BlockBaseline(Jpg* j, Comp* c, int16_t* co) {
    int s = Decode(j, &j->dc[c->td]);
    if (s < 0 || s > 15) return 0;
    int diff = s ? Extend(GetBits(j, s), s) : 0;
    c->dcPred += diff; co[0] = (int16_t)c->dcPred;
    for (int k = 1; k < 64;) {
        int rs = Decode(j, &j->ac[c->ta]);
        if (rs < 0) return 0;
        int r = rs >> 4, sz = rs & 15;
        if (sz == 0) { if (r == 15) { k += 16; continue; } break; }
        k += r; if (k > 63) return 0;
        co[kZigzag[k]] = (int16_t)Extend(GetBits(j, sz), sz); k++;
    }
    return 1;
}
static int BlockDcFirst(Jpg* j, Comp* c, int16_t* co, int al) {
    int s = Decode(j, &j->dc[c->td]);
    if (s < 0 || s > 15) return 0;
    int diff = s ? Extend(GetBits(j, s), s) : 0;
    c->dcPred += diff; co[0] = (int16_t)(c->dcPred * (1 << al));
    return 1;
}
static void BlockDcRefine(Jpg* j, int16_t* co, int al) { if (GetBit(j)) co[0] |= (int16_t)(1 << al); }
static int BlockAcFirst(Jpg* j, Comp* c, int16_t* co, int ss, int se, int al) {
    if (j->eobrun > 0) { j->eobrun--; return 1; }
    for (int k = ss; k <= se; k++) {
        int rs = Decode(j, &j->ac[c->ta]);
        if (rs < 0) return 0;
        int r = rs >> 4, sz = rs & 15;
        if (sz == 0) {
            if (r < 15) { j->eobrun = (1 << r) - 1; if (r) j->eobrun += GetBits(j, r); break; }
            k += 15;
        } else { k += r; if (k > 63) return 0; co[kZigzag[k]] = (int16_t)(Extend(GetBits(j, sz), sz) * (1 << al)); }
    }
    return 1;
}
static int BlockAcRefine(Jpg* j, Comp* c, int16_t* co, int ss, int se, int al) {
    int p1 = 1 << al, m1 = -(1 << al), k = ss;
    if (j->eobrun == 0) {
        for (; k <= se; k++) {
            int rs = Decode(j, &j->ac[c->ta]);
            if (rs < 0) return 0;
            int r = rs >> 4, s = rs & 15;
            if (s) { s = GetBit(j) ? p1 : m1; }
            else if (r != 15) { j->eobrun = 1 << r; if (r) j->eobrun += GetBits(j, r); break; }
            do {
                int16_t* cp = &co[kZigzag[k]];
                if (*cp) { if (GetBit(j) && (*cp & p1) == 0) *cp = (int16_t)(*cp + (*cp >= 0 ? p1 : m1)); }
                else { if (--r < 0) break; }
                k++;
            } while (k <= se);
            if (s && k <= 63) co[kZigzag[k]] = (int16_t)s;
        }
    }
    if (j->eobrun > 0) {
        for (; k <= se; k++) {
            int16_t* cp = &co[kZigzag[k]];
            if (*cp && GetBit(j) && (*cp & p1) == 0) *cp = (int16_t)(*cp + (*cp >= 0 ? p1 : m1));
        }
        j->eobrun--;
    }
    return 1;
}

/* ---- a scan ------------------------------------------------------------------------------------------------------- */
static int Scan(Jpg* j, int nsc, const int* cidx, int ss, int se, int ah, int al) {
    int total, mcusX, mcusY;
    int single = (nsc == 1);
    Comp* c0 = &j->comp[cidx[0]];
    if (single) {                                                  /* a lone component is scanned block by block over its real size */
        mcusX = (c0->cw + 7) / 8; mcusY = (c0->ch + 7) / 8;
    } else {
        mcusX = (j->w + 8 * j->hmax - 1) / (8 * j->hmax); mcusY = (j->h + 8 * j->vmax - 1) / (8 * j->vmax);
    }
    total = mcusX * mcusY;
    for (int i = 0; i < nsc; i++) j->comp[cidx[i]].dcPred = 0;
    j->eobrun = 0; ResetBits(j); j->marker = 0;
    int untilRestart = j->ri ? j->ri : -1;
    for (int m = 0; m < total; m++) {
        if (untilRestart == 0) {                                   /* a restart marker is due */
            ResetBits(j);
            while (j->pos + 1 < j->n && !(j->d[j->pos] == 0xFF && j->d[j->pos + 1] >= 0xD0 && j->d[j->pos + 1] <= 0xD7)) {
                if (j->d[j->pos] == 0xFF && j->d[j->pos + 1] != 0 && j->d[j->pos + 1] != 0xFF) break;   /* some other marker: stop */
                j->pos++;
            }
            if (j->pos + 1 < j->n && j->d[j->pos + 1] >= 0xD0 && j->d[j->pos + 1] <= 0xD7) j->pos += 2;
            j->marker = 0; j->eobrun = 0;
            for (int i = 0; i < nsc; i++) j->comp[cidx[i]].dcPred = 0;
            untilRestart = j->ri;
        }
        int mx = m % mcusX, my = m / mcusX;
        for (int i = 0; i < nsc; i++) {
            Comp* c = &j->comp[cidx[i]];
            int bh = single ? 1 : c->v, bw = single ? 1 : c->h;
            for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
                int X = single ? mx : mx * c->h + bx, Y = single ? my : my * c->v + by;
                if (X >= c->bw || Y >= c->bh) continue;
                int16_t* co = c->coef + ((size_t)Y * c->bw + X) * 64;
                int ok;
                if (!j->progressive) ok = BlockBaseline(j, c, co);
                else if (ss == 0) ok = ah == 0 ? BlockDcFirst(j, c, co, al) : (BlockDcRefine(j, co, al), 1);
                else ok = ah == 0 ? BlockAcFirst(j, c, co, ss, se, al) : BlockAcRefine(j, c, co, ss, se, al);
                if (!ok) return 0;
            }
        }
        if (untilRestart > 0) untilRestart--;
        if (j->marker && j->cnt <= 0 && j->pos >= j->n) break;
    }
    return 1;
}

/* ---- inverse DCT (integer, 13-bit constants) -------------------------------------------------------------------- */
#define CB 13
#define P1 2
static int32_t Desc(int32_t x, int s) { return (x + (1 << (s - 1))) >> s; }
static int32_t Lim(int32_t v, int32_t m) { return v < -m ? -m : (v > m ? m : v); }
static uint8_t Clamp8(int32_t v) { return v < 0 ? 0 : (v > 255 ? 255 : (uint8_t)v); }

static void Idct(const int16_t* in, const uint16_t* q, uint8_t* out, int stride) {
    int32_t ws[64];
    for (int c = 0; c < 8; c++) {                                  /* columns */
        #define DQ(k) Lim((int32_t)in[(k) + c] * q[(k) + c], 4096)   /* valid data stays far inside this; corrupt data cannot overflow */
        int32_t i0 = DQ(0), i1 = DQ(8), i2 = DQ(16), i3 = DQ(24);
        int32_t i4 = DQ(32), i5 = DQ(40), i6 = DQ(48), i7 = DQ(56);
        if (!(i1 | i2 | i3 | i4 | i5 | i6 | i7)) { int32_t dc = Lim(i0 * (1 << P1), 8192); for (int r = 0; r < 8; r++) ws[r * 8 + c] = dc; continue; }
        int32_t z1 = (i2 + i6) * 4433, t2 = z1 + i6 * -15137, t3 = z1 + i2 * 6270;
        int32_t t0 = (i0 + i4) * (1 << CB), t1 = (i0 - i4) * (1 << CB);
        int32_t t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
        int32_t a0 = i7, a1 = i5, a2 = i3, a3 = i1;
        int32_t y1 = a0 + a3, y2 = a1 + a2, y3 = a0 + a2, y4 = a1 + a3, y5 = (y3 + y4) * 9633;
        a0 *= 2446; a1 *= 16819; a2 *= 25172; a3 *= 12299;
        y1 *= -7373; y2 *= -20995; y3 *= -16069; y4 *= -3196;
        y3 += y5; y4 += y5;
        a0 += y1 + y3; a1 += y2 + y4; a2 += y2 + y3; a3 += y1 + y4;
        int s = CB - P1;
        ws[0 * 8 + c] = Lim(Desc(t10 + a3, s), 8192); ws[7 * 8 + c] = Lim(Desc(t10 - a3, s), 8192);
        ws[1 * 8 + c] = Lim(Desc(t11 + a2, s), 8192); ws[6 * 8 + c] = Lim(Desc(t11 - a2, s), 8192);
        ws[2 * 8 + c] = Lim(Desc(t12 + a1, s), 8192); ws[5 * 8 + c] = Lim(Desc(t12 - a1, s), 8192);
        ws[3 * 8 + c] = Lim(Desc(t13 + a0, s), 8192); ws[4 * 8 + c] = Lim(Desc(t13 - a0, s), 8192);
    }
    for (int r = 0; r < 8; r++) {                                  /* rows */
        const int32_t* w = ws + r * 8; uint8_t* o = out + r * stride;
        int32_t z1 = (w[2] + w[6]) * 4433, t2 = z1 + w[6] * -15137, t3 = z1 + w[2] * 6270;
        int32_t t0 = (w[0] + w[4]) * (1 << CB), t1 = (w[0] - w[4]) * (1 << CB);
        int32_t t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
        int32_t a0 = w[7], a1 = w[5], a2 = w[3], a3 = w[1];
        int32_t y1 = a0 + a3, y2 = a1 + a2, y3 = a0 + a2, y4 = a1 + a3, y5 = (y3 + y4) * 9633;
        a0 *= 2446; a1 *= 16819; a2 *= 25172; a3 *= 12299;
        y1 *= -7373; y2 *= -20995; y3 *= -16069; y4 *= -3196;
        y3 += y5; y4 += y5;
        a0 += y1 + y3; a1 += y2 + y4; a2 += y2 + y3; a3 += y1 + y4;
        int s = CB + P1 + 3;
        o[0] = Clamp8(Desc(t10 + a3, s) + 128); o[7] = Clamp8(Desc(t10 - a3, s) + 128);
        o[1] = Clamp8(Desc(t11 + a2, s) + 128); o[6] = Clamp8(Desc(t11 - a2, s) + 128);
        o[2] = Clamp8(Desc(t12 + a1, s) + 128); o[5] = Clamp8(Desc(t12 - a1, s) + 128);
        o[3] = Clamp8(Desc(t13 + a0, s) + 128); o[4] = Clamp8(Desc(t13 - a0, s) + 128);
    }
}

/* ---- markers ---------------------------------------------------------------------------------------------------- */
static uint32_t U16(const uint8_t* p) { return ((uint32_t)p[0] << 8) | p[1]; }

static void FreeAll(Jpg* j) { for (int i = 0; i < 4; i++) { Img_Free(j->comp[i].coef); Img_Free(j->comp[i].plane); } }

/* a sample of component c at output position (x, y) after upsampling: a triangle filter for 2:1, replication otherwise */
static int Sample(const Comp* c, int hmax, int vmax, int x, int y) {
    int stride = c->bw * 8;
    int ew = c->cw, eh = c->ch;
    if (c->h == hmax && c->v == vmax) return c->plane[(size_t)y * stride + x];
    /* position in the component's own samples, in 1/4 sample units: 4 * ((x + 0.5) * h / hmax - 0.5), rounded down */
    int fx = ((4 * x + 2) * c->h + 2 * hmax) / hmax - 4;
    int fy = ((4 * y + 2) * c->v + 2 * vmax) / vmax - 4;
    int x0 = fx >> 2, y0 = fy >> 2, wx = fx & 3, wy = fy & 3;
    int x1 = x0 + 1, y1 = y0 + 1;
    if (x0 < 0) { x0 = 0; }
    if (y0 < 0) { y0 = 0; }
    if (x1 < 0) { x1 = 0; }
    if (y1 < 0) { y1 = 0; }
    if (x0 >= ew) { x0 = ew - 1; }
    if (x1 >= ew) { x1 = ew - 1; }
    if (y0 >= eh) { y0 = eh - 1; }
    if (y1 >= eh) { y1 = eh - 1; }
    int a = c->plane[(size_t)y0 * stride + x0], b = c->plane[(size_t)y0 * stride + x1];
    int cc = c->plane[(size_t)y1 * stride + x0], d = c->plane[(size_t)y1 * stride + x1];
    int top = a * (4 - wx) + b * wx, bot = cc * (4 - wx) + d * wx;
    return (top * (4 - wy) + bot * wy + 8) >> 4;
}

bool Jpeg_Decode(const uint8_t* d, size_t n, ImageRGBA* out) {
    out->w = out->h = 0; out->px = NULL;
    Jpg* j = (Jpg*)Img_Calloc(1, sizeof(Jpg));
    if (!j) return false;
    bool ok = false, sawSof = false, sawScan = false;
    j->d = d; j->n = n; j->pos = 2;
    for (int i = 0; i < 4; i++) for (int k = 0; k < 64; k++) j->qt[i][k] = 1;
    j->adobeTransform = -1;

    while (j->pos + 4 <= n) {
        if (d[j->pos] != 0xFF) { j->pos++; continue; }
        int m = d[j->pos + 1];
        if (m == 0xFF) { j->pos++; continue; }
        if (m == 0 || (m >= 0xD0 && m <= 0xD7) || m == 0x01) { j->pos += 2; continue; }
        if (m == 0xD9) break;
        if (m == 0xD8) { j->pos += 2; continue; }
        size_t len = U16(d + j->pos + 2);
        if (len < 2 || j->pos + 2 + len > n) break;
        const uint8_t* p = d + j->pos + 4; size_t pl = len - 2;
        size_t next = j->pos + 2 + len;

        if (m == 0xDB) {                                            /* quantisation tables */
            while (pl >= 1) {
                int pq = p[0] >> 4, tq = p[0] & 15; size_t need = 1 + (pq ? 128 : 64);
                if (tq > 3 || pl < need) goto fail;
                for (int k = 0; k < 64; k++) j->qt[tq][kZigzag[k]] = pq ? (uint16_t)U16(p + 1 + 2 * k) : p[1 + k];
                p += need; pl -= need;
            }
        } else if (m == 0xC4) {                                     /* Huffman tables */
            while (pl >= 17) {
                int tc = p[0] >> 4, th = p[0] & 15; if (tc > 1 || th > 3) goto fail;
                Huff* t = tc ? &j->ac[th] : &j->dc[th];
                int total = 0; t->bits[0] = 0;
                for (int l = 1; l <= 16; l++) { t->bits[l] = p[l]; total += p[l]; }
                if (total > 256 || pl < (size_t)17 + total) goto fail;
                memcpy(t->val, p + 17, (size_t)total);
                BuildHuff(t);
                p += 17 + total; pl -= (size_t)17 + total;
            }
        } else if (m == 0xDD) { if (pl >= 2) j->ri = (int)U16(p); }
        else if (m == 0xEE && pl >= 12 && !memcmp(p, "Adobe", 5)) { j->adobe = 1; j->adobeTransform = p[11]; }
        else if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {   /* a frame header */
            if (m != 0xC0 && m != 0xC1 && m != 0xC2) goto fail;     /* arithmetic / lossless / hierarchical: not supported */
            if (sawSof || pl < 6 || p[0] != 8) goto fail;
            j->progressive = (m == 0xC2);
            j->h = (int)U16(p + 1); j->w = (int)U16(p + 3); j->ncomp = p[5];
            if (j->w <= 0 || j->h <= 0 || j->w > IMAGE_MAX_DIM || j->h > IMAGE_MAX_DIM || (uint64_t)j->w * j->h > IMAGE_MAX_PIXELS) goto fail;
            if ((j->ncomp != 1 && j->ncomp != 3 && j->ncomp != 4) || pl < (size_t)6 + 3 * j->ncomp) goto fail;
            for (int i = 0; i < j->ncomp; i++) {
                Comp* c = &j->comp[i];
                c->id = p[6 + 3 * i]; c->h = p[7 + 3 * i] >> 4; c->v = p[7 + 3 * i] & 15; c->tq = p[8 + 3 * i];
                if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4 || c->tq > 3) goto fail;
                if (c->h > j->hmax) { j->hmax = c->h; }
                if (c->v > j->vmax) { j->vmax = c->v; }
            }
            int mcusX = (j->w + 8 * j->hmax - 1) / (8 * j->hmax), mcusY = (j->h + 8 * j->vmax - 1) / (8 * j->vmax);
            for (int i = 0; i < j->ncomp; i++) {
                Comp* c = &j->comp[i];
                c->bw = mcusX * c->h; c->bh = mcusY * c->v;
                c->cw = (j->w * c->h + j->hmax - 1) / j->hmax; c->ch = (j->h * c->v + j->vmax - 1) / j->vmax;
                c->coef = (int16_t*)Img_Calloc((size_t)c->bw * c->bh * 64, 2);
                c->plane = (uint8_t*)Img_Calloc((size_t)c->bw * 8 * c->bh * 8, 1);
                if (!c->coef || !c->plane) goto fail;
            }
            sawSof = true;
        } else if (m == 0xDA) {                                     /* a scan */
            if (!sawSof || pl < 1) goto fail;
            int ns = p[0]; if (ns < 1 || ns > 4 || pl < (size_t)1 + 2 * ns + 3) goto fail;
            int cidx[4];
            for (int i = 0; i < ns; i++) {
                int cid = p[1 + 2 * i], found = -1;
                for (int k = 0; k < j->ncomp; k++) if (j->comp[k].id == cid) found = k;
                if (found < 0) goto fail;
                cidx[i] = found; j->comp[found].td = (p[2 + 2 * i] >> 4) & 3; j->comp[found].ta = p[2 + 2 * i] & 3;
            }
            int ss = p[1 + 2 * ns], se = p[2 + 2 * ns], ah = p[3 + 2 * ns] >> 4, al = p[3 + 2 * ns] & 15;
            if (!j->progressive) { ss = 0; se = 63; ah = al = 0; }
            if (ss > se || se > 63) goto fail;
            j->pos = next;
            if (!Scan(j, ns, cidx, ss, se, ah, al)) { if (!sawScan) goto fail; break; }
            sawScan = true;
            continue;                                               /* j->pos is already past the entropy data's first marker search */
        }
        j->pos = next;
    }
    if (!sawSof || !sawScan) goto fail;

    /* IDCT every block */
    for (int i = 0; i < j->ncomp; i++) {
        Comp* c = &j->comp[i]; int stride = c->bw * 8;
        for (int by = 0; by < c->bh; by++) for (int bx = 0; bx < c->bw; bx++)
            Idct(c->coef + ((size_t)by * c->bw + bx) * 64, j->qt[c->tq], c->plane + (size_t)by * 8 * stride + bx * 8, stride);
    }
    if (!Image_Alloc(out, j->w, j->h)) goto fail;
    for (int y = 0; y < j->h; y++) {
        uint32_t* row = out->px + (size_t)y * j->w;
        for (int x = 0; x < j->w; x++) {
            int c0 = Sample(&j->comp[0], j->hmax, j->vmax, x, y), r, g, b;
            if (j->ncomp == 1) { r = g = b = c0; }
            else {
                int c1 = Sample(&j->comp[1], j->hmax, j->vmax, x, y), c2 = Sample(&j->comp[2], j->hmax, j->vmax, x, y);
                int ycc = j->ncomp == 3 ? (j->adobe ? j->adobeTransform != 0 : !(j->comp[0].id == 'R' && j->comp[1].id == 'G' && j->comp[2].id == 'B'))
                                        : (j->adobeTransform == 2);
                if (ycc) {
                    int cb = c1 - 128, cr = c2 - 128;
                    r = Clamp8(c0 + ((91881 * cr + 32768) >> 16)); g = Clamp8(c0 - ((22554 * cb + 46802 * cr + 32768) >> 16)); b = Clamp8(c0 + ((116130 * cb + 32768) >> 16));
                } else { r = c0; g = c1; b = c2; }
                if (j->ncomp == 4) {                                /* Adobe CMYK / YCCK are stored inverted */
                    int k = Sample(&j->comp[3], j->hmax, j->vmax, x, y);
                    r = r * k / 255; g = g * k / 255; b = b * k / 255;
                }
            }
            row[x] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
    ok = true;
fail:
    FreeAll(j); Img_Free(j);
    if (!ok) Image_Free(out);
    return ok;
}
