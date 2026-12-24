/*
 * pwdb.c - reading the account files and hashing passwords. SHA-256 is written from FIPS 180-4.
 */
#include "Posix/pwdb.h"
#include <string.h>

typedef struct { uint32_t h[8]; uint8_t buf[64]; uint32_t used; uint64_t bits; } Sha;

static const uint32_t K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };

static uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void sha_block(Sha* s, const uint8_t* p) {
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha_init(Sha* s) {
    static const uint32_t iv[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    memcpy(s->h, iv, sizeof iv); s->used = 0; s->bits = 0;
}

static void sha_add(Sha* s, const void* data, size_t n) {
    const uint8_t* p = (const uint8_t*)data;
    s->bits += (uint64_t)n * 8;
    while (n) {
        uint32_t k = 64 - s->used; if (k > n) k = (uint32_t)n;
        memcpy(s->buf + s->used, p, k); s->used += k; p += k; n -= k;
        if (s->used == 64) { sha_block(s, s->buf); s->used = 0; }
    }
}

static void sha_done(Sha* s, uint8_t out[32]) {
    uint64_t bits = s->bits; uint8_t pad = 0x80;
    sha_add(s, &pad, 1);
    pad = 0; while (s->used != 56) sha_add(s, &pad, 1);
    uint8_t len[8]; for (int i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha_add(s, len, 8);
    for (int i = 0; i < 8; i++) { out[4 * i] = (uint8_t)(s->h[i] >> 24); out[4 * i + 1] = (uint8_t)(s->h[i] >> 16); out[4 * i + 2] = (uint8_t)(s->h[i] >> 8); out[4 * i + 3] = (uint8_t)s->h[i]; }
}

void Pw_Hash(const char* salt, const char* password, char* out) {
    uint8_t d[32]; Sha s;
    sha_init(&s); sha_add(&s, salt, strlen(salt)); sha_add(&s, ":", 1); sha_add(&s, password, strlen(password)); sha_done(&s, d);
    for (int i = 1; i < 5000; i++) { sha_init(&s); sha_add(&s, d, 32); sha_add(&s, salt, strlen(salt)); sha_add(&s, password, strlen(password)); sha_done(&s, d); }
    static const char hex[] = "0123456789abcdef";
    size_t n = 0; memcpy(out, "$lz5$", 5); n = 5;
    size_t sl = strlen(salt); if (sl > 16) sl = 16;
    memcpy(out + n, salt, sl); n += sl; out[n++] = '$';
    for (int i = 0; i < 32; i++) { out[n++] = hex[d[i] >> 4]; out[n++] = hex[d[i] & 15]; }
    out[n] = 0;
}

bool Pw_Verify(const char* stored, const char* password) {
    if (!stored[0]) return true;                                                  /* no password */
    if (strncmp(stored, "$lz5$", 5) != 0) return false;                           /* locked, or a hash this system does not know */
    char salt[17]; const char* p = stored + 5; size_t n = 0;
    while (p[n] && p[n] != '$' && n < 16) { salt[n] = p[n]; n++; }
    salt[n] = 0;
    char again[kPwHashMax]; Pw_Hash(salt, password, again);
    size_t l = strlen(stored); if (strlen(again) != l) return false;
    uint8_t diff = 0; for (size_t i = 0; i < l; i++) diff |= (uint8_t)(again[i] ^ stored[i]);   /* the whole length, whatever the first difference */
    return diff == 0;
}

bool Pw_NextLine(const char** cursor, const char* end, char* line) {
    const char* p = *cursor;
    while (p < end) {
        const char* e = p; while (e < end && *e != '\n') e++;
        size_t n = (size_t)(e - p);
        bool keep = n && *p != '#';
        if (keep) { if (n > kPwLineMax - 1) n = kPwLineMax - 1; memcpy(line, p, n); line[n] = 0; }
        p = e < end ? e + 1 : e;
        if (keep) { *cursor = p; return true; }
    }
    *cursor = p; return false;
}

bool Pw_FindLine(const char* text, uint32_t length, const char* name, char* line) {
    const char* cur = text; size_t nl = strlen(name);
    while (Pw_NextLine(&cur, text + length, line))
        if (strncmp(line, name, nl) == 0 && line[nl] == ':') return true;
    return false;
}

int Pw_Split(char* line, char* fields[kPwFields]) {
    int n = 0; fields[n++] = line;
    for (char* p = line; *p && n < kPwFields; p++) if (*p == ':') { *p = 0; fields[n++] = p + 1; }
    return n;
}
