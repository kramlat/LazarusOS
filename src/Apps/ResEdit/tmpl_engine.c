/*
 * tmpl_engine.c - the template interpreter of ResEdit 5.0 (see tmpl_engine.h). Original code: the field types are the ones
 * resource templates have always used, the engine is written from their behaviour.
 */
#include "tmpl_engine.h"

enum {
    TC_END = 0,
    TC_DBYT, TC_DWRD, TC_DLNG, TC_UBYT, TC_UWRD, TC_ULNG, TC_HBYT, TC_HWRD, TC_HLNG, TC_FIXD,
    TC_CHAR, TC_TNAM, TC_PSTR, TC_WSTR, TC_LSTR, TC_CSTR, TC_ESTR, TC_OSTR, TC_PFIX, TC_CFIX,
    TC_HEXD, TC_HFIX, TC_FILL, TC_ALIGN, TC_BOOL, TC_BFLG, TC_BBIT, TC_RECT, TC_PNT, TC_COLR,
    TC_OCNT, TC_ZCNT, TC_LCNT, TC_LZCT, TC_LSTC, TC_LSTB, TC_LSTZ, TC_LSTE,
    TC_KEY, TC_CASE, TC_KEYE, TC_DVDR,
    TC_ITEM, TC_LEND, TC_KEND                       /* cells only: a list item's start, a list's end, a switch's end */
};
enum { KS_SIGNED = 0, KS_UNSIGNED, KS_CHAR, KS_TYPE };                  /* a key's flavour, in TField.bits */
#define CELL_LIST (0x80 | TC_LSTC)      /* the cell of a list's own row, for all three kinds of list: the item cells are TC_ITEM */

/* ---- small helpers ---------------------------------------------------------------------------------------------------- */
static int eq4(const unsigned char* c, const char* s) { return c[0] == (unsigned char)s[0] && c[1] == (unsigned char)s[1] && c[2] == (unsigned char)s[2] && c[3] == (unsigned char)s[3]; }
static int isdig(int c) { return c >= '0' && c <= '9'; }
static long slen(const char* s) { long n = 0; while (s[n]) n++; return n; }
static long rd(const unsigned char* d, long len, long pos, int n) {          /* big-endian, zero past the end */
    unsigned long v = 0;
    for (int i = 0; i < n; i++) { v <<= 8; if (pos + i >= 0 && pos + i < len) v |= d[pos + i]; }
    return (long)v;
}
static long sx(long v, int bytes) {
    if (bytes >= 8) return v;
    long m = 1L << (bytes * 8 - 1);
    v &= (1L << (bytes * 8)) - 1;
    return (v ^ m) - m;
}
static int size_of_int(int code) {
    switch (code) {
        case TC_DBYT: case TC_UBYT: case TC_HBYT: case TC_BFLG: case TC_CHAR: return 1;
        case TC_DWRD: case TC_UWRD: case TC_HWRD: case TC_BOOL: return 2;
        default: return 4;
    }
}
static int is_signed(int code) { return code == TC_DBYT || code == TC_DWRD || code == TC_DLNG || code == TC_FIXD; }
static int is_count(int code) { return code == TC_OCNT || code == TC_ZCNT || code == TC_LCNT || code == TC_LZCT; }
static int is_list(int code) { return code == TC_LSTC || code == TC_LSTB || code == TC_LSTZ; }
static int is_number(int code) {
    switch (code) {
        case TC_DBYT: case TC_DWRD: case TC_DLNG: case TC_UBYT: case TC_UWRD: case TC_ULNG: case TC_HBYT: case TC_HWRD: case TC_HLNG: case TC_FIXD: return 1;
        default: return 0;
    }
}
static int is_string(int code) { return code >= TC_PSTR && code <= TC_CFIX; }
static int is_data(int code) { return code == TC_HEXD || code == TC_HFIX || code == TC_RECT || code == TC_PNT || code == TC_COLR; }

static int put_dec(char* o, int max, long v) {                              /* the length written */
    char t[24]; int n = 0, k = 0; unsigned long u = v < 0 ? (unsigned long)0 - (unsigned long)v : (unsigned long)v;
    do { t[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    if (v < 0 && k < max) o[k++] = '-';
    while (n && k < max) o[k++] = t[--n];
    return k;
}
static int put_hex(char* o, int max, unsigned long v, int digits) {
    int k = 0;
    for (int i = digits - 1; i >= 0 && k < max; i--) o[k++] = "0123456789ABCDEF"[(v >> (4 * i)) & 15];
    return k;
}
static int hexval(int c) { if (c >= '0' && c <= '9') return c - '0'; if (c >= 'a' && c <= 'f') return c - 'a' + 10; if (c >= 'A' && c <= 'F') return c - 'A' + 10; return -1; }
static void copy_label(char* d, const char* s, int max) { int i = 0; while (s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }

/* A number from text: decimal, or $hex / 0x hex, with an optional sign. 0 when it is not one. */
static int parse_num(const char* s, long* out) {
    while (*s == ' ') s++;
    int neg = 0; if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    int base = 10;
    if (*s == '$') { base = 16; s++; } else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
    if (!*s) return 0;
    unsigned long v = 0; int any = 0;
    for (; *s && *s != ' ' && *s != ','; s++) {
        int d = hexval(*s); if (d < 0 || d >= base) return 0;
        if (v > 0x0FFFFFFFFFFFFFFUL) return 0;
        v = v * (unsigned long)base + (unsigned long)d; any = 1;
    }
    if (!any) return 0;
    *out = neg ? -(long)v : (long)v; return 1;
}
static const char* skip_sep(const char* s) { while (*s == ' ' || *s == ',') s++; return s; }
static const char* next_field(const char* s) { while (*s && *s != ' ' && *s != ',') s++; return skip_sep(s); }

/* ---- the template ----------------------------------------------------------------------------------------------------- */
static int fixed_digits(const unsigned char* c, int first) {                  /* "Hnnn": the three digits */
    if (!isdig(c[first]) || !isdig(c[first + 1]) || !isdig(c[first + 2])) return -1;
    return (c[first] - '0') * 100 + (c[first + 1] - '0') * 10 + (c[first + 2] - '0');
}
static const struct { char name[5]; unsigned char code, bits; short n; } kCodes[] = {
    { "DBYT", TC_DBYT, 0, 0 }, { "DWRD", TC_DWRD, 0, 0 }, { "DLNG", TC_DLNG, 0, 0 }, { "UBYT", TC_UBYT, 0, 0 }, { "UWRD", TC_UWRD, 0, 0 },
    { "ULNG", TC_ULNG, 0, 0 }, { "HBYT", TC_HBYT, 0, 0 }, { "HWRD", TC_HWRD, 0, 0 }, { "HLNG", TC_HLNG, 0, 0 }, { "FIXD", TC_FIXD, 0, 0 },
    { "CHAR", TC_CHAR, 0, 0 }, { "TNAM", TC_TNAM, 0, 0 }, { "PSTR", TC_PSTR, 0, 0 }, { "WSTR", TC_WSTR, 0, 0 }, { "LSTR", TC_LSTR, 0, 0 },
    { "CSTR", TC_CSTR, 0, 0 }, { "ESTR", TC_ESTR, 0, 0 }, { "OSTR", TC_OSTR, 0, 0 }, { "HEXD", TC_HEXD, 0, 0 }, { "BOOL", TC_BOOL, 0, 0 },
    { "BFLG", TC_BFLG, 0, 0 }, { "RECT", TC_RECT, 0, 0 }, { "PNT ", TC_PNT, 0, 0 }, { "COLR", TC_COLR, 0, 0 }, { "DVDR", TC_DVDR, 0, 0 },
    { "FBYT", TC_FILL, 0, 1 }, { "FWRD", TC_FILL, 0, 2 }, { "FLNG", TC_FILL, 0, 4 }, { "AWRD", TC_ALIGN, 0, 2 }, { "ALNG", TC_ALIGN, 0, 4 },
    { "OCNT", TC_OCNT, 0, 0 }, { "ZCNT", TC_ZCNT, 0, 0 }, { "LCNT", TC_LCNT, 0, 0 }, { "LZCT", TC_LZCT, 0, 0 },
    { "LSTC", TC_LSTC, 0, 0 }, { "LSTB", TC_LSTB, 0, 0 }, { "LSTZ", TC_LSTZ, 0, 0 }, { "LSTE", TC_LSTE, 0, 0 },
    { "CASE", TC_CASE, 0, 0 }, { "KEYE", TC_KEYE, 0, 0 },
    { "KBYT", TC_KEY, KS_SIGNED, 1 }, { "KWRD", TC_KEY, KS_SIGNED, 2 }, { "KLNG", TC_KEY, KS_SIGNED, 4 },
    { "KUBT", TC_KEY, KS_UNSIGNED, 1 }, { "KUWD", TC_KEY, KS_UNSIGNED, 2 }, { "KULG", TC_KEY, KS_UNSIGNED, 4 },
    { "KCHR", TC_KEY, KS_CHAR, 1 }, { "KTYP", TC_KEY, KS_TYPE, 4 }, { "BBIT", TC_BBIT, 1, 0 },
};
static int code_of(const unsigned char* c, TField* f) {
    f->bits = 0; f->n = 0;
    for (unsigned i = 0; i < sizeof kCodes / sizeof kCodes[0]; i++) {
        if (!eq4(c, kCodes[i].name)) continue;
        f->bits = kCodes[i].bits; f->n = kCodes[i].n;
        return kCodes[i].code;
    }
    if (c[0] == 'B' && c[1] == 'B' && isdig(c[2]) && isdig(c[3])) {                    /* BB01..BB08: a bit field */
        int n = (c[2] - '0') * 10 + (c[3] - '0');
        if (n < 1 || n > 8) return -1;
        f->bits = (unsigned char)n; return TC_BBIT;
    }
    if (c[0] == 'H' || c[0] == 'P' || c[0] == 'C') {                                     /* Hnnn, Pnnn, Cnnn: nnn bytes */
        int n = fixed_digits(c, 1);
        if (n > 0) { f->n = (short)n; return c[0] == 'H' ? TC_HFIX : c[0] == 'P' ? TC_PFIX : TC_CFIX; }
    }
    return -1;
}

int tmpl_parse(TDoc* t, const unsigned char* d, long len) {
    t->nf = 0; t->bad = 0; t->err = 0; t->nc = 0; t->atop = 0; t->tailLen = 0; t->tailOff = 0;
    short stack[16]; int sp = 0;
    long pos = 0;
    while (pos < len) {
        int ll = d[pos]; if (pos + 1 + ll + 4 > len) break;                       /* a label and a code: anything less is the end */
        if (t->nf >= TMPL_MAXF) { t->bad = 1; t->err = "The template has too many fields."; return 0; }
        TField* f = &t->f[t->nf];
        int k = 0; for (; k < ll && k < TMPL_LABEL - 1; k++) f->label[k] = (char)d[pos + 1 + k]; f->label[k] = 0;
        f->match = -1;
        int code = code_of(d + pos + 1 + ll, f);
        if (code < 0) { t->bad = 1; t->err = "The template uses a field type this version does not know."; return 0; }
        f->code = (unsigned char)code;
        int idx = t->nf++;
        if (is_list(code) || code == TC_KEY) { if (sp >= 16) { t->bad = 1; t->err = "The template's lists are nested too deeply."; return 0; } stack[sp++] = (short)idx; }
        else if (code == TC_LSTE) {
            if (sp == 0 || !is_list(t->f[stack[sp - 1]].code)) { t->bad = 1; t->err = "The template has an end of list without a list."; return 0; }
            short b = stack[--sp]; t->f[b].match = (short)idx; f->match = b;
        } else if (code == TC_KEYE) {
            if (sp == 0 || t->f[stack[sp - 1]].code != TC_KEY) { t->bad = 1; t->err = "The template has an end of switch without a switch."; return 0; }
            short b = stack[--sp]; t->f[b].match = (short)idx; f->match = b;
            int prev = -1;                                                         /* the cases of the switch each know where the next one starts */
            for (int g = b + 1; g < idx; g++) {
                if (t->f[g].code == TC_CASE) { if (prev >= 0) t->f[prev].match = (short)g; prev = g; }
                else if (is_list(t->f[g].code) || t->f[g].code == TC_KEY) g = t->f[g].match;
            }
            if (prev >= 0) t->f[prev].match = (short)idx;
        }
        pos += 1 + ll + 4;
    }
    if (sp) { t->bad = 1; t->err = "The template has a list or switch that is never ended."; return 0; }
    return 1;
}

/* ---- decoding --------------------------------------------------------------------------------------------------------- */
typedef struct Dec {
    TDoc* t; const unsigned char* d; long len, pos;
    int bit; unsigned cur;
    long pend[8];
    int ovf;
} Dec;

static void emit(Dec* D, int code, int depth, int tmpl, long val, long boff, long blen) {
    TDoc* t = D->t;
    if (t->nc >= TMPL_MAXC) { D->ovf = 1; return; }
    TCell* c = &t->c[t->nc++];
    c->code = (unsigned char)code; c->depth = (unsigned char)depth; c->tmpl = (short)tmpl; c->val = val; c->boff = boff; c->blen = blen; c->bcap = blen;
}
/* n bytes at pos copied into the arena (what is past the end of the data is zero): where, or 0 with ovf set */
static long grab(Dec* D, long pos, long n) {
    TDoc* t = D->t;
    if (n < 0 || t->atop + n > TMPL_ARENA) { D->ovf = 1; return 0; }
    long at = t->atop;
    for (long i = 0; i < n; i++) t->arena[at + i] = (pos + i >= 0 && pos + i < D->len) ? D->d[pos + i] : 0;
    t->atop += n; return at;
}
static long avail(const Dec* D, long pos, long n) { long r = D->len - pos; if (r < 0) r = 0; return n < r ? n : r; }

static long case_value(const TField* f, const TField* key) {                 /* "Label=value" */
    const char* s = f->label; while (*s && *s != '=') s++;
    if (!*s) return -1;
    s++;
    if (key->bits == KS_CHAR) return (unsigned char)s[0];
    if (key->bits == KS_TYPE) { long v = 0; for (int i = 0; i < 4; i++) v = (v << 8) | (unsigned char)(s[i] ? s[i] : ' '); return v; }
    long v; return parse_num(s, &v) ? v : -1;
}
static int find_case(const TDoc* t, int key, long val) {
    int e = t->f[key].match;
    for (int g = key + 1; g < e; ) {
        if (t->f[g].code == TC_CASE) { if (case_value(&t->f[g], &t->f[key]) == val) return g; g = t->f[g].match; if (g <= 0) break; }
        else g++;
    }
    return -1;
}

static void dec_range(Dec* D, int f0, int f1, int depth) {
    TDoc* t = D->t;
    if (depth > 7) { D->ovf = 1; return; }
    for (int f = f0; f < f1 && !D->ovf; f++) {
        TField* F = &t->f[f];
        int code = F->code;
        if (code != TC_BBIT) D->bit = 0;
        if (is_number(code) || code == TC_CHAR || code == TC_TNAM || code == TC_BOOL || code == TC_BFLG) {
            int n = (code == TC_TNAM) ? 4 : size_of_int(code);
            long v = rd(D->d, D->len, D->pos, n); D->pos += n;
            if (is_signed(code)) v = sx(v, n);
            emit(D, code, depth, f, v, 0, 0);
            continue;
        }
        switch (code) {
        case TC_BBIT: {
            if (D->bit == 0) { D->cur = (unsigned)rd(D->d, D->len, D->pos, 1); D->pos++; }
            int sh = 8 - D->bit - F->bits; if (sh < 0) sh = 0;
            long v = (long)((D->cur >> sh) & ((1u << F->bits) - 1));
            D->bit += F->bits; if (D->bit >= 8) D->bit = 0;
            emit(D, code, depth, f, v, 0, 0);
            break;
        }
        case TC_PSTR: case TC_ESTR: case TC_OSTR: case TC_WSTR: case TC_LSTR: {
            int hn = code == TC_PSTR || code == TC_ESTR || code == TC_OSTR ? 1 : code == TC_WSTR ? 2 : 4;
            long n = rd(D->d, D->len, D->pos, hn); n = avail(D, D->pos + hn, n);
            long at = grab(D, D->pos + hn, n);
            emit(D, code, depth, f, 0, at, n);
            D->pos += hn + n;
            if (code == TC_ESTR && ((1 + n) & 1)) D->pos++;
            if (code == TC_OSTR && !((1 + n) & 1)) D->pos++;
            break;
        }
        case TC_CSTR: {
            long n = 0; while (D->pos + n < D->len && D->d[D->pos + n]) n++;
            long at = grab(D, D->pos, n);
            emit(D, code, depth, f, 0, at, n);
            D->pos += n + 1;
            break;
        }
        case TC_PFIX: {
            long n = rd(D->d, D->len, D->pos, 1); if (n > F->n - 1) n = F->n - 1; n = avail(D, D->pos + 1, n);
            long at = grab(D, D->pos + 1, n);
            emit(D, code, depth, f, 0, at, n);
            D->pos += F->n;
            break;
        }
        case TC_CFIX: {
            long n = 0; while (n < F->n - 1 && D->pos + n < D->len && D->d[D->pos + n]) n++;
            long at = grab(D, D->pos, n);
            emit(D, code, depth, f, 0, at, n);
            D->pos += F->n;
            break;
        }
        case TC_HFIX: { long at = grab(D, D->pos, F->n); emit(D, code, depth, f, 0, at, F->n); D->pos += F->n; break; }
        case TC_HEXD: {
            long n = D->len - D->pos; if (n < 0) n = 0;
            long at = grab(D, D->pos, n); emit(D, code, depth, f, 0, at, n); D->pos += n;
            break;
        }
        case TC_RECT: { long at = grab(D, D->pos, 8); emit(D, code, depth, f, 0, at, 8); D->pos += 8; break; }
        case TC_PNT:  { long at = grab(D, D->pos, 4); emit(D, code, depth, f, 0, at, 4); D->pos += 4; break; }
        case TC_COLR: { long at = grab(D, D->pos, 6); emit(D, code, depth, f, 0, at, 6); D->pos += 6; break; }
        case TC_FILL: D->pos += F->n; emit(D, code, depth, f, 0, 0, 0); break;
        case TC_ALIGN: D->pos = (D->pos + F->n - 1) / F->n * F->n; emit(D, code, depth, f, 0, 0, 0); break;
        case TC_DVDR: emit(D, code, depth, f, 0, 0, 0); break;
        case TC_OCNT: case TC_ZCNT: case TC_LCNT: case TC_LZCT: {
            int n = (code == TC_OCNT || code == TC_ZCNT) ? 2 : 4;
            long v = rd(D->d, D->len, D->pos, n); D->pos += n;
            long items = (code == TC_OCNT || code == TC_LCNT) ? v : (v + 1) & (n == 2 ? 0xFFFF : 0xFFFFFFFFL);
            D->pend[depth] = items;
            emit(D, code, depth, f, items, 0, 0);
            break;
        }
        case TC_LSTC: case TC_LSTB: case TC_LSTZ: {
            int e = F->match; long cnt = code == TC_LSTC ? D->pend[depth] : -1; D->pend[depth] = 0;
            int li = t->nc; emit(D, CELL_LIST, depth, f, 0, 0, 0);
            long items = 0;
            for (;;) {
                if (D->ovf) break;
                if (code == TC_LSTC) { if (items >= cnt) break; }
                else if (D->pos >= D->len) break;
                if (code == TC_LSTZ && D->d[D->pos] == 0) break;
                long before = D->pos;
                emit(D, TC_ITEM, depth + 1, f, items + 1, 0, 0);
                dec_range(D, f + 1, e, depth + 1);
                items++;
                if (D->pos == before && code != TC_LSTC) break;
            }
            if (code == TC_LSTZ && D->pos < D->len && D->d[D->pos] == 0) D->pos++;
            if (!D->ovf) t->c[li].val = items;
            emit(D, TC_LEND, depth, e, 0, 0, 0);
            f = e;
            break;
        }
        case TC_KEY: {
            int n = F->n; long v = rd(D->d, D->len, D->pos, n); D->pos += n;
            if (F->bits == KS_SIGNED) v = sx(v, n);
            emit(D, TC_KEY, depth, f, v, 0, 0);
            int cs = find_case(t, f, v);
            if (cs >= 0) dec_range(D, cs + 1, t->f[cs].match, depth);
            emit(D, TC_KEND, depth, F->match, 0, 0, 0);
            f = F->match;
            break;
        }
        default: break;                                                              /* CASE, LSTE, KEYE are seen only through their list or switch */
        }
    }
}

int tmpl_decode(TDoc* t, const unsigned char* d, long len) {
    Dec D; D.t = t; D.d = d; D.len = len; D.pos = 0; D.bit = 0; D.cur = 0; D.ovf = 0;
    for (int i = 0; i < 8; i++) D.pend[i] = 0;
    t->nc = 0; t->atop = 0; t->tailLen = 0; t->tailOff = 0; t->bad = 0; t->err = 0;
    dec_range(&D, 0, t->nf, 0);
    if (D.ovf) { t->bad = 1; t->err = "This resource is too large or too complex for the template editor."; return 0; }
    if (D.pos < len) {
        long n = len - D.pos;
        if (t->atop + n > TMPL_ARENA) { t->bad = 1; t->err = "This resource is too large for the template editor."; return 0; }
        t->tailOff = t->atop; t->tailLen = n;
        for (long i = 0; i < n; i++) t->arena[t->atop + i] = d[D.pos + i];
        t->atop += n;
    }
    return 1;
}

/* ---- encoding --------------------------------------------------------------------------------------------------------- */
typedef struct Enc { TDoc* t; unsigned char* o; long max, pos; int bit; unsigned cur; int ovf; } Enc;

static void put8(Enc* E, unsigned v) { if (E->pos < E->max) E->o[E->pos] = (unsigned char)v; else E->ovf = 1; E->pos++; }
static void putn(Enc* E, unsigned long v, int n) { for (int i = n - 1; i >= 0; i--) put8(E, (unsigned)(v >> (8 * i)) & 0xFF); }
static void flush_bits(Enc* E) { if (E->bit) { put8(E, E->cur); E->bit = 0; E->cur = 0; } }
static void putb(Enc* E, const unsigned char* p, long n) { for (long i = 0; i < n; i++) put8(E, p[i]); }
static void putz(Enc* E, long n) { for (long i = 0; i < n; i++) put8(E, 0); }

static long items_of(const TDoc* t, int list) {
    int d = t->c[list].depth; long n = 0;
    for (int k = list + 1; k < t->nc; k++) {
        if (t->c[k].code == TC_LEND && t->c[k].depth == d) break;
        if (t->c[k].code == TC_ITEM && t->c[k].depth == d + 1) n++;
    }
    return n;
}
static int list_after(const TDoc* t, int cell) {                                 /* the first list at the cell's depth after it */
    int d = t->c[cell].depth;
    for (int k = cell + 1; k < t->nc; k++) {
        if (t->c[k].depth < d) break;
        if (t->c[k].code == CELL_LIST && t->c[k].depth == d) return k;
    }
    return -1;
}

long tmpl_encode(TDoc* t, unsigned char* out, long max) {
    Enc E; E.t = t; E.o = out; E.max = max; E.pos = 0; E.bit = 0; E.cur = 0; E.ovf = 0;
    for (int i = 0; i < t->nc; i++) {
        const TCell* c = &t->c[i]; const TField* F = &t->f[c->tmpl];
        int code = c->code;
        if (code != TC_BBIT) flush_bits(&E);
        const unsigned char* b = t->arena + c->boff;
        if (is_number(code) || code == TC_CHAR || code == TC_TNAM || code == TC_BFLG) { putn(&E, (unsigned long)c->val, code == TC_TNAM ? 4 : size_of_int(code)); continue; }
        switch (code) {
        case TC_BOOL: putn(&E, (unsigned long)c->val, 2); break;
        case TC_BBIT: {
            if (E.bit == 0) E.cur = 0;
            int sh = 8 - E.bit - F->bits; if (sh < 0) sh = 0;
            E.cur |= ((unsigned)c->val & ((1u << F->bits) - 1)) << sh;
            E.bit += F->bits; if (E.bit >= 8) { put8(&E, E.cur); E.bit = 0; E.cur = 0; }
            break;
        }
        case TC_PSTR: put8(&E, (unsigned)c->blen); putb(&E, b, c->blen); break;
        case TC_ESTR: put8(&E, (unsigned)c->blen); putb(&E, b, c->blen); if ((1 + c->blen) & 1) put8(&E, 0); break;
        case TC_OSTR: put8(&E, (unsigned)c->blen); putb(&E, b, c->blen); if (!((1 + c->blen) & 1)) put8(&E, 0); break;
        case TC_WSTR: putn(&E, (unsigned long)c->blen, 2); putb(&E, b, c->blen); break;
        case TC_LSTR: putn(&E, (unsigned long)c->blen, 4); putb(&E, b, c->blen); break;
        case TC_CSTR: putb(&E, b, c->blen); put8(&E, 0); break;
        case TC_PFIX: put8(&E, (unsigned)c->blen); putb(&E, b, c->blen); putz(&E, F->n - 1 - c->blen); break;
        case TC_CFIX: putb(&E, b, c->blen); putz(&E, F->n - c->blen); break;
        case TC_HFIX: case TC_HEXD: case TC_RECT: case TC_PNT: case TC_COLR: putb(&E, b, c->blen); break;
        case TC_FILL: putz(&E, F->n); break;
        case TC_ALIGN: while (F->n && E.pos % F->n) put8(&E, 0); break;
        case TC_OCNT: case TC_ZCNT: case TC_LCNT: case TC_LZCT: {
            int l = list_after(t, i); long n = l >= 0 ? items_of(t, l) : 0;
            int w = (code == TC_OCNT || code == TC_ZCNT) ? 2 : 4;
            long v = (code == TC_OCNT || code == TC_LCNT) ? n : n - 1;
            putn(&E, (unsigned long)v, w);
            break;
        }
        case TC_KEY: putn(&E, (unsigned long)c->val, F->n); break;
        case TC_LEND: if (t->f[t->f[c->tmpl].match].code == TC_LSTZ) put8(&E, 0); break;
        default: break;                                                                /* LIST, ITEM, KEND, DVDR */
        }
    }
    flush_bits(&E);
    putb(&E, t->arena + t->tailOff, t->tailLen);
    return E.ovf ? -1 : E.pos;
}

/* ---- rows ------------------------------------------------------------------------------------------------------------- */
int tmpl_row_visible(const TDoc* t, int cell) {
    int code = t->c[cell].code;
    return !(code == TC_LEND || code == TC_KEND || code == TC_FILL || code == TC_ALIGN);
}
void tmpl_cell_label(const TDoc* t, int cell, char* out, int max) {
    const TCell* c = &t->c[cell];
    if (c->code == TC_ITEM) { int k = 0; const char* s = "Item "; while (*s && k < max - 1) out[k++] = *s++; k += put_dec(out + k, max - 1 - k, c->val); out[k] = 0; return; }
    copy_label(out, t->f[c->tmpl].label, max);
}

static void text_of_bytes(char* out, int max, const unsigned char* b, long n) {
    int k = 0;
    for (long i = 0; i < n && k < max - 1; i++) out[k++] = (b[i] >= 32 && b[i] != 127) ? (char)b[i] : '?';
    out[k] = 0;
}
static void hex_of_bytes(char* out, int max, const unsigned char* b, long n) {
    int k = 0;
    for (long i = 0; i < n; i++) {
        if (k + 3 >= max - 1) { if (k < max - 1) out[k++] = '.'; if (k < max - 1) out[k++] = '.'; break; }
        k += put_hex(out + k, 2, b[i], 2);
        if (i + 1 < n) out[k++] = ' ';
    }
    out[k] = 0;
}
static int put_fixed(char* o, int max, long raw) {
    int k = 0; int neg = raw < 0; unsigned long u = neg ? (unsigned long)0 - (unsigned long)raw : (unsigned long)raw;
    unsigned long ip = u >> 16, fp = (((u & 0xFFFF) * 10000UL) + 32768) >> 16;
    if (fp >= 10000) { ip++; fp -= 10000; }
    if (neg && k < max) o[k++] = '-';
    k += put_dec(o + k, max - k, (long)ip);
    if (k < max) o[k++] = '.';
    char d[4]; for (int i = 3; i >= 0; i--) { d[i] = (char)('0' + fp % 10); fp /= 10; }
    for (int i = 0; i < 4 && k < max; i++) o[k++] = d[i];
    return k;
}

void tmpl_cell_text(const TDoc* t, int cell, char* out, int max) {
    const TCell* c = &t->c[cell]; const TField* F = &t->f[c->tmpl]; const unsigned char* b = t->arena + c->boff;
    int code = c->code, k = 0;
    if (max < 2) { if (max == 1) out[0] = 0; return; }
    if (code == CELL_LIST) { k += put_dec(out, max - 1, c->val); const char* s = c->val == 1 ? " item" : " items"; while (*s && k < max - 1) out[k++] = *s++; out[k] = 0; return; }
    if (is_count(code)) { int l = list_after(t, cell); k += put_dec(out, max - 1, l >= 0 ? items_of(t, l) : 0); out[k] = 0; return; }
    if (code == TC_ITEM || code == TC_DVDR) { out[0] = 0; return; }
    if (code == TC_FIXD) { k = put_fixed(out, max - 1, c->val); out[k] = 0; return; }
    if (is_number(code)) {
        if (code == TC_HBYT) k = put_hex(out, max - 1, (unsigned long)c->val, 2);
        else if (code == TC_HWRD) k = put_hex(out, max - 1, (unsigned long)c->val, 4);
        else if (code == TC_HLNG) k = put_hex(out, max - 1, (unsigned long)c->val, 8);
        else k = put_dec(out, max - 1, c->val);
        out[k] = 0; return;
    }
    switch (code) {
    case TC_CHAR: out[0] = (c->val >= 32 && c->val < 127) ? (char)c->val : '?'; out[1] = 0; return;
    case TC_TNAM: { unsigned char tb[4]; for (int i = 0; i < 4; i++) tb[i] = (unsigned char)(c->val >> (24 - 8 * i)); text_of_bytes(out, max, tb, 4); return; }
    case TC_BOOL: case TC_BFLG: case TC_BBIT:
        if (code != TC_BBIT || F->bits == 1) { const char* s = c->val ? "on" : "off"; while (*s && k < max - 1) out[k++] = *s++; out[k] = 0; return; }
        k = put_dec(out, max - 1, c->val); out[k] = 0; return;
    case TC_PSTR: case TC_WSTR: case TC_LSTR: case TC_CSTR: case TC_ESTR: case TC_OSTR: case TC_PFIX: case TC_CFIX:
        text_of_bytes(out, max, b, c->blen); return;
    case TC_HEXD: case TC_HFIX: hex_of_bytes(out, max, b, c->blen); return;
    case TC_RECT: for (int i = 0; i < 4; i++) { k += put_dec(out + k, max - 1 - k, sx(rd(b, 8, 2 * i, 2), 2)); if (i < 3 && k < max - 1) out[k++] = ','; } out[k] = 0; return;
    case TC_PNT:  for (int i = 0; i < 2; i++) { k += put_dec(out + k, max - 1 - k, sx(rd(b, 4, 2 * i, 2), 2)); if (i < 1 && k < max - 1) out[k++] = ','; } out[k] = 0; return;
    case TC_COLR: for (int i = 0; i < 3; i++) { k += put_dec(out + k, max - 1 - k, rd(b, 6, 2 * i, 2)); if (i < 2 && k < max - 1) out[k++] = ','; } out[k] = 0; return;
    case TC_KEY: {
        if (F->bits == KS_CHAR) { out[k++] = (c->val >= 32 && c->val < 127) ? (char)c->val : '?'; }
        else if (F->bits == KS_TYPE) { unsigned char tb[4]; for (int i = 0; i < 4; i++) tb[i] = (unsigned char)(c->val >> (24 - 8 * i)); text_of_bytes(out, 5, tb, 4); k = (int)slen(out); }
        else k += put_dec(out, max - 1, c->val);
        int cs = find_case(t, c->tmpl, c->val);
        if (cs >= 0) {
            if (k < max - 1) out[k++] = ' ';
            if (k < max - 1) out[k++] = '(';
            for (const char* s = t->f[cs].label; *s && *s != '=' && k < max - 2; s++) out[k++] = *s;
            if (k < max - 1) out[k++] = ')';
        }
        out[k] = 0; return;
    }
    default: out[0] = 0; return;
    }
}

int tmpl_cell_edit(const TDoc* t, int cell) {
    const TCell* c = &t->c[cell]; const TField* F = &t->f[c->tmpl]; int code = c->code;
    if (code == TC_BOOL || code == TC_BFLG || (code == TC_BBIT && F->bits == 1)) return TE_TOGGLE;
    if (is_number(code) || code == TC_CHAR || code == TC_TNAM || is_string(code) || is_data(code) || code == TC_BBIT || code == TC_KEY) return TE_TEXT;
    return TE_NONE;
}
int tmpl_cell_on(const TDoc* t, int cell) { return t->c[cell].val != 0; }
int tmpl_cell_kind(const TDoc* t, int cell) {
    int code = t->c[cell].code;
    if (code == TC_ITEM) return TK_ITEM;
    if (code == CELL_LIST) return TK_LIST;
    if (code == TC_DVDR) return TK_DIVIDER;
    return TK_FIELD;
}
void tmpl_cell_toggle(TDoc* t, int cell) {
    TCell* c = &t->c[cell];
    if (c->code == TC_BOOL) c->val = c->val ? 0 : 0x0100;
    else c->val = c->val ? 0 : 1;
}

/* ---- editing ---------------------------------------------------------------------------------------------------------- */
static int set_bytes(TDoc* t, TCell* c, const unsigned char* p, long n) {
    if (n <= c->bcap && c->bcap > 0) { for (long i = 0; i < n; i++) t->arena[c->boff + i] = p[i]; c->blen = n; return 1; }
    if (t->atop + n > TMPL_ARENA) return 0;
    for (long i = 0; i < n; i++) t->arena[t->atop + i] = p[i];
    c->boff = t->atop; c->blen = n; c->bcap = n; t->atop += n; return 1;
}
static long type_of(const char* s) {                                         /* four characters, padded with spaces */
    long v = 0; int end = 0;
    for (int i = 0; i < 4; i++) {
        if (!s[i]) end = 1;
        v = (v << 8) | (end ? ' ' : (unsigned char)s[i]);
    }
    return v;
}
static int set_str(TDoc* t, TCell* c, const char* s, long max) {
    long n = slen(s);
    if (n > max) return 0;
    return set_bytes(t, c, (const unsigned char*)s, n);
}
static int in_range(int code, long v) {
    switch (code) {
        case TC_DBYT: return v >= -128 && v <= 127;
        case TC_DWRD: return v >= -32768 && v <= 32767;
        case TC_DLNG: return v >= -2147483648L && v <= 2147483647L;
        case TC_UBYT: case TC_HBYT: return v >= 0 && v <= 255;
        case TC_UWRD: case TC_HWRD: return v >= 0 && v <= 65535;
        case TC_ULNG: case TC_HLNG: return v >= 0 && v <= 4294967295L;
        default: return 1;
    }
}
static int kend_of(const TDoc* t, int key) {                                  /* the end marker of a switch's cell */
    int e = t->f[t->c[key].tmpl].match;
    for (int k = key + 1; k < t->nc; k++) if (t->c[k].code == TC_KEND && t->c[k].tmpl == e) return k;
    return -1;
}
static void rev(TCell* a, int i, int j) { while (i < j - 1) { TCell x = a[i]; a[i] = a[j - 1]; a[j - 1] = x; i++; j--; } }

/* cells made from the template with no data, appended and moved to place: [from, to) of the field list, at the given depth */
static int make_cells(TDoc* t, int place, int itemField, int itemNo, int f0, int f1, int depth, int withItem) {
    Dec D; D.t = t; D.d = 0; D.len = 0; D.pos = 0; D.bit = 0; D.cur = 0; D.ovf = 0;
    for (int i = 0; i < 8; i++) D.pend[i] = 0;
    int n0 = t->nc, a0 = (int)t->atop;
    if (withItem) emit(&D, TC_ITEM, depth, itemField, itemNo, 0, 0);
    dec_range(&D, f0, f1, depth);
    if (D.ovf) { t->nc = n0; t->atop = a0; return -1; }
    int n1 = t->nc, cnt = n1 - n0;
    rev(t->c, place, n1); rev(t->c, place, place + cnt); rev(t->c, place + cnt, n1);
    return cnt;
}

int tmpl_cell_set(TDoc* t, int cell, const char* text) {
    TCell* c = &t->c[cell]; const TField* F = &t->f[c->tmpl]; int code = c->code;
    long v;
    if (is_number(code) && code != TC_FIXD) {
        int hex = code == TC_HBYT || code == TC_HWRD || code == TC_HLNG;
        if (hex) { long x = 0; const char* s = text; if (*s == '$') s++; if (!*s) return 0; for (; *s; s++) { int d = hexval(*s); if (d < 0) return 0; x = x * 16 + d; if (x > 0xFFFFFFFFL) return 0; } v = x; }
        else if (!parse_num(text, &v)) return 0;
        if (!in_range(code, v)) return 0;
        c->val = v; return 1;
    }
    switch (code) {
    case TC_FIXD: {
        const char* s = text; while (*s == ' ') s++;
        int neg = 0; if (*s == '-') { neg = 1; s++; }
        long ip = 0; int any = 0;
        for (; isdig(*s); s++) { ip = ip * 10 + (*s - '0'); any = 1; if (ip > 32768) return 0; }
        unsigned long fr = 0, den = 1;
        if (*s == '.') { s++; for (; isdig(*s) && den < 1000000000UL; s++) { fr = fr * 10 + (unsigned long)(*s - '0'); den *= 10; any = 1; } }
        if (!any || *s) return 0;
        long raw = (ip << 16) + (long)(((fr << 16) + den / 2) / den);
        c->val = neg ? -raw : raw; return 1;
    }
    case TC_CHAR:
        if (!text[0]) return 0;
        c->val = (unsigned char)text[0]; return 1;
    case TC_TNAM: c->val = type_of(text); return 1;
    case TC_PSTR: case TC_ESTR: case TC_OSTR: return set_str(t, c, text, 255);
    case TC_WSTR: return set_str(t, c, text, 65535);
    case TC_LSTR: case TC_CSTR: return set_str(t, c, text, TMPL_ARENA);
    case TC_PFIX: case TC_CFIX: return set_str(t, c, text, F->n - 1);
    case TC_HEXD: case TC_HFIX: {
        unsigned char tmp[TMPL_ARENA > 4096 ? 4096 : TMPL_ARENA]; long n = 0; int half = -1;
        for (const char* s = text; *s; s++) {
            if (*s == ' ') continue;
            int d = hexval(*s); if (d < 0) return 0;
            if (half < 0) half = d; else { if (n >= (long)sizeof tmp) return 0; tmp[n++] = (unsigned char)(half * 16 + d); half = -1; }
        }
        if (half >= 0) return 0;
        if (code == TC_HFIX) { while (n < F->n) { if (n >= (long)sizeof tmp) return 0; tmp[n++] = 0; } n = F->n; }
        return set_bytes(t, c, tmp, n);
    }
    case TC_RECT: case TC_PNT: case TC_COLR: {
        int nn = code == TC_RECT ? 4 : code == TC_PNT ? 2 : 3; unsigned char tmp[8]; const char* s = skip_sep(text);
        for (int i = 0; i < nn; i++) {
            long x; if (!*s || !parse_num(s, &x)) return 0;
            if (code == TC_COLR ? (x < 0 || x > 65535) : (x < -32768 || x > 32767)) return 0;
            tmp[2 * i] = (unsigned char)(x >> 8); tmp[2 * i + 1] = (unsigned char)x; s = next_field(s);
        }
        return set_bytes(t, c, tmp, 2 * nn);
    }
    case TC_BBIT:
        if (!parse_num(text, &v) || v < 0 || v >= (1L << F->bits)) return 0;
        c->val = v; return 1;
    case TC_KEY: {
        if (F->bits == KS_CHAR) {
            if (!text[0]) return 0;
            v = (unsigned char)text[0];
        } else if (F->bits == KS_TYPE) v = type_of(text);
        else {
            if (!parse_num(text, &v)) return 0;
            v = F->bits == KS_SIGNED ? sx(v, F->n) : (v & ((1L << (8 * F->n)) - 1));
        }
        int ke = kend_of(t, cell); if (ke < 0) return 0;
        int cs = find_case(t, c->tmpl, v);
        int depth = c->depth;
        for (int k = ke; k < t->nc; k++) t->c[k - (ke - cell - 1)] = t->c[k];                 /* the old case's cells go */
        t->nc -= ke - cell - 1;
        c = &t->c[cell]; c->val = v;
        if (cs >= 0 && make_cells(t, cell + 1, 0, 0, cs + 1, t->f[cs].match, depth, 0) < 0) {
            t->bad = 1; t->err = "That case does not fit in the template editor.";          /* the old case is gone: the document must be reloaded */
            return 0;
        }
        return 1;
    }
    default: return 0;
    }
}

/* ---- lists ------------------------------------------------------------------------------------------------------------ */
/* the list a row belongs to, and the item it is in (-1 for the list's own rows) */
static int enclosing(const TDoc* t, int cell, int* item) {
    const TCell* c = &t->c[cell];
    *item = -1;
    if (c->code == CELL_LIST) return cell;
    if (c->code == TC_LEND) {
        for (int k = cell - 1; k >= 0; k--) if (t->c[k].code == CELL_LIST && t->c[k].depth == c->depth && t->f[t->c[k].tmpl].match == c->tmpl) return k;
        return -1;
    }
    for (int k = cell; k >= 0; k--) {
        if (t->c[k].code == TC_ITEM && t->c[k].depth <= c->depth) {
            *item = k;
            for (int j = k - 1; j >= 0; j--) if (t->c[j].code == CELL_LIST && t->c[j].depth == t->c[k].depth - 1) return j;
            return -1;
        }
    }
    return -1;
}
static int item_end(const TDoc* t, int item) {
    int d = t->c[item].depth, j = item + 1;
    while (j < t->nc && !(t->c[j].code == TC_ITEM && t->c[j].depth == d) && !(t->c[j].code == TC_LEND && t->c[j].depth == d - 1)) j++;
    return j;
}
static void renumber(TDoc* t, int list) {
    int d = t->c[list].depth; long n = 0;
    for (int k = list + 1; k < t->nc; k++) {
        if (t->c[k].code == TC_LEND && t->c[k].depth == d) break;
        if (t->c[k].code == TC_ITEM && t->c[k].depth == d + 1) t->c[k].val = ++n;
    }
    t->c[list].val = n;
}

int tmpl_can_insert(const TDoc* t, int cell) { int it; return enclosing(t, cell, &it) >= 0; }
int tmpl_can_delete(const TDoc* t, int cell) { int it; return enclosing(t, cell, &it) >= 0 && it >= 0; }

int tmpl_insert_item(TDoc* t, int cell) {
    int it; int list = enclosing(t, cell, &it);
    if (list < 0) return -1;
    int place;
    if (it >= 0) place = item_end(t, it);                                                /* after the item the row is in */
    else {                                                                              /* the list's own row, or its end: at the end of the list */
        int d = t->c[list].depth; place = list + 1;
        while (place < t->nc && !(t->c[place].code == TC_LEND && t->c[place].depth == d)) place++;
    }
    int lf = t->c[list].tmpl;
    int n = make_cells(t, place, lf, 0, lf + 1, t->f[lf].match, t->c[list].depth + 1, 1);
    if (n < 0) return -1;
    renumber(t, list);
    return place;
}
int tmpl_delete_item(TDoc* t, int cell) {
    int it; int list = enclosing(t, cell, &it);
    if (list < 0 || it < 0) return -1;
    int e = item_end(t, it), n = e - it;
    for (int k = e; k < t->nc; k++) t->c[k - n] = t->c[k];
    t->nc -= n;
    renumber(t, list);
    return it < t->nc ? it : t->nc - 1;
}
