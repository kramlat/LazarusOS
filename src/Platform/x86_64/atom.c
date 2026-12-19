/* atom.c - the ATOM video BIOS byte code interpreter. See atom.h.
 *
 * A command table is a header (its length, how many dwords of workspace and of parameter space it uses) and then byte code. Each
 * instruction is an opcode and, for most, an attribute byte that says where its operands are and which bits of them it works on:
 *
 *   operands   REG  a register (index + the current register block)      PS   a dword of the caller's parameters
 *              WS   a dword of the table's own workspace (0x40 and up: the machine's special registers)
 *              FB   a dword of the scratch area                           ID   a dword of the ROM (+ the current data block)
 *              IMM  an immediate in the instruction                       PLL, MC  (older chips; read as 0, writes dropped)
 *   alignment  the whole dword, a word at bit 0/8/16, or a byte at bit 0/8/16/24
 *
 * The destination comes first in the instruction, then the source. A store writes only the destination's selected bits and keeps the
 * rest of what was read. Comparisons set two flags (equal, above) that the conditional jumps test.
 *
 * What a bad or unexpected table can do is bounded: every ROM read is checked against the image, every operand index against its
 * space, nesting is limited, and a call that runs too long (instructions or delays) stops with an error instead of hanging the boot. */
#include <string.h>
#include "atom.h"

#define kMaxDepth      16
#define kMaxOps        20000000u            /* about two seconds of interpreting; no real table comes near it */
#define kMaxDelayUs    4000000u             /* delays the tables ask for, all of one call together */
#define kParamDwords   64

enum { ARG_REG, ARG_PS, ARG_WS, ARG_FB, ARG_ID, ARG_IMM, ARG_PLL, ARG_MC };
enum { IO_MM = 0, IO_PCI = 1, IO_SYSIO = 2, IO_IIO = 0x80 };

static const uint32_t kMask[8]  = { 0xFFFFFFFFu, 0xFFFFu, 0xFFFF00u, 0xFFFF0000u, 0xFFu, 0xFF00u, 0xFF0000u, 0xFF000000u };
static const uint8_t  kShift[8] = { 0, 0, 8, 16, 0, 8, 16, 24 };
/* the destination's alignment: chosen by the attribute's top two bits among those that fit the source's size */
static const uint8_t  kDstAlign[8][4] = { {0,0,0,0}, {1,2,3,0}, {1,2,3,0}, {1,2,3,0}, {4,5,6,7}, {4,5,6,7}, {4,5,6,7}, {4,5,6,7} };
static const uint8_t  kDefDst[8] = { 0, 0, 1, 2, 0, 1, 2, 3 };
/* the operand kind of each opcode group's six members */
static const uint8_t  kGroupArg[6] = { ARG_REG, ARG_PS, ARG_WS, ARG_FB, ARG_PLL, ARG_MC };

typedef struct {
    AtomBios* a;
    uint32_t* ps; uint32_t psCount;
    uint32_t* ws; uint32_t wsCount;
    uint32_t start, end;                     /* the table's code, [start, end) */
    uint32_t psShift;                        /* the table's own parameter dwords: a table it calls gets the space after them */
    bool stop;
} Frame;

static uint32_t g_wsPool[kMaxDepth][256];

static void fail(AtomBios* a, const char* why, uint32_t at) {
    if (a->error[0]) return;
    static const char hex[] = "0123456789abcdef";
    int n = 0;
    while (why[n] && n < 80) { a->error[n] = why[n]; n++; }
    a->error[n++] = ' '; a->error[n++] = '@'; a->error[n++] = ' ';
    for (int s = 12; s >= 0; s -= 4) a->error[n++] = hex[(at >> s) & 15];
    a->error[n] = 0;
}

static uint8_t rom8(AtomBios* a, uint32_t at) { if (at >= a->len) { fail(a, "ROM read past the image", at); return 0; } return a->rom[at]; }
static uint16_t rom16(AtomBios* a, uint32_t at) { return (uint16_t)(rom8(a, at) | (rom8(a, at + 1) << 8)); }
static uint32_t rom32(AtomBios* a, uint32_t at) { return (uint32_t)rom16(a, at) | ((uint32_t)rom16(a, at + 2) << 16); }
static uint16_t crom16(const AtomBios* a, uint32_t at) { return at + 1 < a->len ? (uint16_t)(a->rom[at] | (a->rom[at + 1] << 8)) : 0; }

/* The instruction stream, read at the frame's program counter: never outside the table. */
static uint32_t fetch(Frame* f, uint32_t* pc, int bytes) {
    if (*pc + (uint32_t)bytes > f->end) { fail(f->a, "instruction runs past its table", *pc); f->stop = true; *pc = f->end; return 0; }
    uint32_t v = bytes == 1 ? rom8(f->a, *pc) : bytes == 2 ? rom16(f->a, *pc) : rom32(f->a, *pc);
    *pc += (uint32_t)bytes;
    return v;
}
static int imm_bytes(int align) { return align == 0 ? 4 : align <= 3 ? 2 : 1; }

/* ---- indirect I/O: small programs in a data table that reach registers through an index/data pair ---- */
static const uint8_t kIioLen[10] = { 1, 2, 3, 3, 3, 3, 4, 4, 4, 3 };

static void index_iio(AtomBios* a, uint32_t at) {
    while (at + 1 < a->len && a->rom[at] == 1 /* START */) {
        uint8_t port = a->rom[at + 1];
        uint32_t prog = at + 2;
        at += 2;
        while (at < a->len && a->rom[at] != 9 /* END */) {
            if (a->rom[at] >= 10) return;                            /* unknown: the rest cannot be found */
            at += kIioLen[a->rom[at]];
        }
        if (at >= a->len) return;
        a->iio[port] = (uint16_t)prog;
        at += 3;
    }
}

static uint32_t run_iio(AtomBios* a, uint32_t at, uint32_t index, uint32_t data) {
    uint32_t t = 0xCDCDCDCDu;
    for (int guard = 0; guard < 1024 && at + 3 < a->len; guard++) {
        const uint8_t* p = a->rom + at;
        uint32_t bits = p[1] ? (0xFFFFFFFFu >> (32 - (p[1] & 31 ? p[1] & 31 : 32))) : 0;
        switch (p[0]) {
        case 0: at += 1; break;                                                                         /* NOP */
        case 2: t = a->card.reg_read(a->card.ctx, (uint32_t)(p[1] | (p[2] << 8))); at += 3; break;     /* READ */
        case 3: a->card.reg_write(a->card.ctx, (uint32_t)(p[1] | (p[2] << 8)), t); at += 3; break;     /* WRITE */
        case 4: t &= ~(bits << p[2]); at += 3; break;                                                  /* CLEAR */
        case 5: t |= bits << p[2]; at += 3; break;                                                     /* SET */
        case 6: t &= ~(bits << p[3]); t |= ((index >> p[2]) & bits) << p[3]; at += 4; break;           /* MOVE_INDEX */
        case 7: t &= ~(bits << p[3]); t |= ((a->ioAttr >> p[2]) & bits) << p[3]; at += 4; break;       /* MOVE_ATTR */
        case 8: t &= ~(bits << p[3]); t |= ((data >> p[2]) & bits) << p[3]; at += 4; break;            /* MOVE_DATA */
        case 9: return t;                                                                               /* END */
        default: fail(a, "unknown indirect I/O opcode", at); return 0;
        }
    }
    fail(a, "indirect I/O program does not end", at);
    return 0;
}

/* ---- operands ---- */
static uint32_t ws_special(Frame* f, uint32_t idx, bool* special) {
    AtomBios* a = f->a; *special = true;
    switch (idx) {
    case 0x40: return a->divmul[0];
    case 0x41: return a->divmul[1];
    case 0x42: return a->dataBlock;
    case 0x43: return a->shift;
    case 0x44: return 1u << (a->shift & 31);
    case 0x45: return ~(1u << (a->shift & 31));
    case 0x46: return a->fbBase;
    case 0x47: return a->ioAttr;
    case 0x48: return a->regBlock;
    default: *special = false; return 0;
    }
}

/* Reads an operand of the given kind; *full gets the whole dword (stores keep its other bits), the result is the selected bits. */
static uint32_t load(Frame* f, int kind, int align, uint32_t* pc, uint32_t* full) {
    AtomBios* a = f->a;
    uint32_t v = 0xCDCDCDCDu, at = *pc;
    switch (kind) {
    case ARG_REG: {
        uint32_t idx = fetch(f, pc, 2) + a->regBlock;
        if (a->ioMode == IO_MM) v = a->card.reg_read(a->card.ctx, idx);
        else if ((a->ioMode & IO_IIO) && a->iio[a->ioMode & 0x7F]) v = run_iio(a, a->iio[a->ioMode & 0x7F], idx, 0);
        else { fail(a, "register read through an unsupported port", at); f->stop = true; return 0; }
        break; }
    case ARG_PS: {
        uint32_t idx = fetch(f, pc, 1);
        if (idx < f->psCount) v = f->ps[idx]; else { fail(a, "parameter index out of range", at); f->stop = true; return 0; }
        break; }
    case ARG_WS: {
        uint32_t idx = fetch(f, pc, 1); bool sp;
        v = ws_special(f, idx, &sp);
        if (!sp) { if (idx < f->wsCount) v = f->ws[idx]; else { fail(a, "workspace index out of range", at); f->stop = true; return 0; } }
        break; }
    case ARG_ID: v = rom32(a, fetch(f, pc, 2) + a->dataBlock); break;
    case ARG_FB: {
        uint32_t idx = fetch(f, pc, 1), byte = a->fbBase + idx * 4;
        if (byte + 4 > a->scratchBytes) { fail(a, "scratch read out of range", at); f->stop = true; return 0; }
        v = a->scratch[byte / 4];
        break; }
    case ARG_IMM: return fetch(f, pc, imm_bytes(align));               /* an immediate is already the value */
    case ARG_PLL: case ARG_MC: fetch(f, pc, 1); v = 0; break;           /* not on this generation */
    default: break;
    }
    if (full) *full = v;
    return (v & kMask[align]) >> kShift[align];
}

static void skip(Frame* f, int kind, int align, uint32_t* pc) {
    switch (kind) {
    case ARG_REG: case ARG_ID: fetch(f, pc, 2); break;
    case ARG_IMM: fetch(f, pc, imm_bytes(align)); break;
    default: fetch(f, pc, 1); break;
    }
}

static void store(Frame* f, int kind, int align, uint32_t* pc, uint32_t value, uint32_t full) {
    AtomBios* a = f->a;
    uint32_t v = ((value << kShift[align]) & kMask[align]) | (full & ~kMask[align]), at = *pc;
    switch (kind) {
    case ARG_REG: {
        uint32_t idx = fetch(f, pc, 2) + a->regBlock;
        if (a->ioMode == IO_MM) a->card.reg_write(a->card.ctx, idx, idx == 0 ? v << 2 : v);   /* MM_INDEX takes a byte address */
        else if ((a->ioMode & IO_IIO) && a->iio[a->ioMode & 0x7F]) run_iio(a, a->iio[a->ioMode & 0x7F], idx, v);
        else { fail(a, "register write through an unsupported port", at); f->stop = true; }
        break; }
    case ARG_PS: {
        uint32_t idx = fetch(f, pc, 1);
        if (idx < f->psCount) f->ps[idx] = v; else { fail(a, "parameter index out of range", at); f->stop = true; }
        break; }
    case ARG_WS: {
        uint32_t idx = fetch(f, pc, 1);
        switch (idx) {
        case 0x40: a->divmul[0] = v; break;
        case 0x41: a->divmul[1] = v; break;
        case 0x42: a->dataBlock = v; break;
        case 0x43: a->shift = v; break;
        case 0x44: case 0x45: break;
        case 0x46: a->fbBase = v; break;
        case 0x47: a->ioAttr = v; break;
        case 0x48: a->regBlock = v; break;
        default: if (idx < f->wsCount) f->ws[idx] = v; else { fail(a, "workspace index out of range", at); f->stop = true; } break;
        }
        break; }
    case ARG_FB: {
        uint32_t idx = fetch(f, pc, 1), byte = a->fbBase + idx * 4;
        if (byte + 4 > a->scratchBytes) { fail(a, "scratch write out of range", at); f->stop = true; }
        else a->scratch[byte / 4] = v;
        break; }
    case ARG_PLL: case ARG_MC: fetch(f, pc, 1); break;
    default: fail(a, "store to an operand that cannot be written", at); f->stop = true; break;
    }
}

static bool execute(AtomBios* a, int index, uint32_t* ps, uint32_t psCount);

/* One instruction. */
static void step(Frame* f, uint32_t* pc) {
    AtomBios* a = f->a;
    uint32_t at = *pc;
    uint8_t op = (uint8_t)fetch(f, pc, 1);
    if (f->stop) return;
    if (++a->ops > kMaxOps) { fail(a, "table runs too long", at); f->stop = true; return; }

    /* the six-member groups: MOVE AND OR SHIFT_LEFT SHIFT_RIGHT MUL DIV ADD SUB (1-54), COMPARE (60-65), TEST (74-79), CLEAR (84-89),
     * MASK (92-97), XOR (103-108), SHL (109-114), SHR (115-120) */
    int group = -1, member = 0;
    if (op >= 1 && op <= 54) { group = (op - 1) / 6; member = (op - 1) % 6; }
    else if (op >= 60 && op <= 65) { group = 100; member = op - 60; }
    else if (op >= 74 && op <= 79) { group = 101; member = op - 74; }
    else if (op >= 84 && op <= 89) { group = 102; member = op - 84; }
    else if (op >= 92 && op <= 97) { group = 103; member = op - 92; }
    else if (op >= 103 && op <= 108) { group = 104; member = op - 103; }
    else if (op >= 109 && op <= 114) { group = 105; member = op - 109; }
    else if (op >= 115 && op <= 120) { group = 106; member = op - 115; }

    if (group >= 0) {
        int dk = kGroupArg[member];
        uint8_t attr = (uint8_t)fetch(f, pc, 1);
        if (group == 3 || group == 4 || group == 102)                          /* SHIFT_LEFT, SHIFT_RIGHT, CLEAR: default destination */
            attr = (uint8_t)((attr & 0x38) | (kDefDst[(attr >> 3) & 7] << 6));
        int sk = attr & 7, sa = (attr >> 3) & 7, da = kDstAlign[sa][(attr >> 6) & 3];
        uint32_t dpc = *pc, full = 0, dst, src, r;
        switch (group) {
        case 0:                                                                                 /* MOVE */
            if (da != 0) load(f, dk, da, pc, &full); else { skip(f, dk, da, pc); full = 0; }
            src = load(f, sk, sa, pc, 0);
            if (!f->stop) store(f, dk, da, &dpc, src, full);
            return;
        case 3: case 4: {                                                                       /* SHIFT_LEFT/RIGHT by an immediate byte */
            dst = load(f, dk, da, pc, &full);
            uint32_t n = fetch(f, pc, 1) & 31;
            r = group == 3 ? dst << n : dst >> n;
            if (!f->stop) store(f, dk, da, &dpc, r, full);
            return; }
        case 5: case 6:                                                                         /* MUL, DIV: results in the special registers */
            dst = load(f, dk, da, pc, 0); src = load(f, sk, sa, pc, 0);
            if (group == 5) a->divmul[0] = dst * src;
            else if (src) { a->divmul[0] = dst / src; a->divmul[1] = dst % src; }
            else { a->divmul[0] = 0; a->divmul[1] = 0; }
            return;
        case 100:                                                                               /* COMPARE */
            dst = load(f, dk, da, pc, 0); src = load(f, sk, sa, pc, 0);
            a->csEqual = dst == src; a->csAbove = dst > src;
            return;
        case 101:                                                                               /* TEST */
            dst = load(f, dk, da, pc, 0); src = load(f, sk, sa, pc, 0);
            a->csEqual = (dst & src) == 0;
            return;
        case 102:                                                                               /* CLEAR */
            load(f, dk, da, pc, &full);
            if (!f->stop) store(f, dk, da, &dpc, 0, full);
            return;
        case 103: {                                                                             /* MASK: dst = (dst & mask) | src */
            dst = load(f, dk, da, pc, &full);
            uint32_t m = fetch(f, pc, imm_bytes(sa));
            src = load(f, sk, sa, pc, 0);
            if (!f->stop) store(f, dk, da, &dpc, (dst & m) | src, full);
            return; }
        case 105: case 106: {                                                                   /* SHL/SHR: on the whole dword, then select */
            load(f, dk, da, pc, &full);
            uint32_t n = load(f, sk, sa, pc, 0) & 31;
            r = group == 105 ? full << n : full >> n;
            r = (r & kMask[da]) >> kShift[da];
            if (!f->stop) store(f, dk, da, &dpc, r, full);
            return; }
        default:                                                                                /* AND OR ADD SUB XOR */
            dst = load(f, dk, da, pc, &full); src = load(f, sk, sa, pc, 0);
            switch (group) {
            case 1: r = dst & src; break;
            case 2: r = dst | src; break;
            case 7: r = dst + src; break;
            case 8: r = dst - src; break;
            default: r = dst ^ src; break;                                                      /* 104: XOR */
            }
            if (!f->stop) store(f, dk, da, &dpc, r, full);
            return;
        }
    }

    switch (op) {
    case 55: { uint32_t port = fetch(f, pc, 2); a->ioMode = port ? (IO_IIO | (port & 0x7F)) : IO_MM; return; }   /* SETPORT ATI */
    case 56: fetch(f, pc, 1); a->ioMode = IO_PCI; return;
    case 57: fetch(f, pc, 1); a->ioMode = IO_SYSIO; return;
    case 58: a->regBlock = fetch(f, pc, 2); return;                                            /* SETREGBLOCK */
    case 59: { uint8_t attr = (uint8_t)fetch(f, pc, 1); a->fbBase = load(f, attr & 7, (attr >> 3) & 7, pc, 0); return; }   /* SETFBBASE */
    case 66: {                                                                                  /* SWITCH */
        uint8_t attr = (uint8_t)fetch(f, pc, 1);
        uint32_t v = load(f, attr & 7, (attr >> 3) & 7, pc, 0);
        while (!f->stop) {
            if (*pc + 2 <= f->end && rom16(a, *pc) == 0x5A5A) { *pc += 2; return; }           /* end of the cases */
            if (fetch(f, pc, 1) != 0x63) { fail(a, "bad case in a switch", *pc - 1); f->stop = true; return; }
            uint32_t c = fetch(f, pc, imm_bytes((attr >> 3) & 7)), target = fetch(f, pc, 2);
            if (c == v) { *pc = f->start + target; return; }
        }
        return; }
    case 67: case 68: case 69: case 70: case 71: case 72: case 73: {                            /* JUMP, JE, JB, JA, JBE, JAE, JNE */
        uint32_t target = fetch(f, pc, 2);
        bool go;
        switch (op) {
        case 68: go = a->csEqual; break;
        case 69: go = !(a->csAbove || a->csEqual); break;
        case 70: go = a->csAbove; break;
        case 71: go = !a->csAbove; break;
        case 72: go = a->csAbove || a->csEqual; break;
        case 73: go = !a->csEqual; break;
        default: go = true; break;
        }
        if (go) *pc = f->start + target;
        return; }
    case 80: case 81: {                                                                         /* DELAY ms, us */
        uint32_t n = fetch(f, pc, 1), us = op == 80 ? n * 1000u : n;
        a->delayed += us;
        if (a->delayed > kMaxDelayUs) { fail(a, "table waits too long", at); f->stop = true; return; }
        if (a->card.delay_us) a->card.delay_us(a->card.ctx, us);
        return; }
    case 82: {                                                                                  /* CALL_TABLE */
        uint32_t idx = fetch(f, pc, 1);
        if (crom16(a, a->cmdTables + 4 + 2 * idx) && !execute(a, (int)idx, f->ps + f->psShift, f->psCount - f->psShift)) f->stop = true;
        return; }
    case 90: return;                                                                            /* NOP */
    case 91: f->stop = true; return;                                                            /* EOT */
    case 98: case 121: fetch(f, pc, 1); return;                                                 /* POST card, DEBUG: a byte to show */
    case 99: return;                                                                            /* BEEP */
    case 102: {                                                                                 /* SET_DATA_BLOCK */
        uint32_t idx = fetch(f, pc, 1);
        a->dataBlock = idx == 0 ? 0 : idx == 255 ? f->start : crom16(a, a->dataTables + 4 + 2 * idx);
        return; }
    case 122: { uint32_t n = fetch(f, pc, 2); *pc += n; if (*pc > f->end) { fail(a, "data block runs past its table", at); f->stop = true; } return; }
    case 123: case 124: case 125: case 126: {                                                   /* MUL32, DIV32 (PS, WS) */
        int dk = (op == 123 || op == 125) ? ARG_PS : ARG_WS;
        uint8_t attr = (uint8_t)fetch(f, pc, 1);
        int sk = attr & 7, sa = (attr >> 3) & 7, da = kDstAlign[sa][(attr >> 6) & 3];
        uint32_t dst = load(f, dk, da, pc, 0), src = load(f, sk, sa, pc, 0);
        if (op <= 124) { uint64_t p = (uint64_t)dst * src; a->divmul[0] = (uint32_t)p; a->divmul[1] = (uint32_t)(p >> 32); }
        else if (src) { uint64_t n = ((uint64_t)a->divmul[1] << 32) | dst, q = n / src; a->divmul[0] = (uint32_t)q; a->divmul[1] = (uint32_t)(q >> 32); }
        else { a->divmul[0] = 0; a->divmul[1] = 0; }
        return; }
    default:
        fail(a, "unsupported opcode", at);                                                      /* 0, REPEAT, SAVEREG, RESTOREREG, 127+ */
        f->stop = true;
        return;
    }
}

static bool execute(AtomBios* a, int index, uint32_t* ps, uint32_t psCount) {
    uint32_t base = crom16(a, a->cmdTables + 4 + 2 * (uint32_t)index);
    if (!base) { fail(a, "no such command table", (uint32_t)index); return false; }
    if (a->depth >= kMaxDepth) { fail(a, "command tables nest too deep", base); return false; }
    Frame f = { .a = a, .ps = ps, .psCount = psCount, .start = base, .end = base + rom16(a, base) };
    if (f.end > a->len || f.end < base + 6) { fail(a, "command table does not fit the image", base); return false; }
    f.wsCount = rom8(a, base + 4);
    f.psShift = (rom8(a, base + 5) & 0x7F) / 4;
    if (f.psShift > psCount) f.psShift = psCount;
    f.ws = g_wsPool[a->depth];
    memset(f.ws, 0, sizeof g_wsPool[0]);
    a->depth++;
    uint32_t pc = base + 6;
    while (!f.stop && !a->error[0]) step(&f, &pc);
    a->depth--;
    return !a->error[0];
}

bool Atom_Execute(AtomBios* a, int index, void* params, uint32_t paramBytes) {
    uint32_t ps[kParamDwords];
    if (paramBytes > sizeof ps) { fail(a, "parameters too large", paramBytes); return false; }
    memset(ps, 0, sizeof ps);
    if (params && paramBytes) memcpy(ps, params, paramBytes);
    a->error[0] = 0;
    a->dataBlock = 0; a->regBlock = 0; a->fbBase = 0; a->ioMode = IO_MM; a->divmul[0] = a->divmul[1] = 0;
    a->ops = 0; a->delayed = 0; a->depth = 0;
    bool ok = execute(a, index, ps, kParamDwords);
    if (params && paramBytes) memcpy(params, ps, paramBytes);
    return ok;
}

bool Atom_CmdRevision(const AtomBios* a, int index, uint8_t* frev, uint8_t* crev) {
    uint32_t base = crom16(a, a->cmdTables + 4 + 2 * (uint32_t)index);
    if (!base || base + 4 > a->len) return false;
    *frev = a->rom[base + 2]; *crev = a->rom[base + 3];
    return true;
}

bool Atom_DataTable(const AtomBios* a, int index, uint16_t* offset, uint16_t* size, uint8_t* frev, uint8_t* crev) {
    uint32_t base = crom16(a, a->dataTables + 4 + 2 * (uint32_t)index);
    if (!base || base + 4 > a->len) return false;
    uint16_t sz = crom16(a, base);
    if (base + sz > a->len) return false;
    if (offset) *offset = (uint16_t)base;
    if (size) *size = sz;
    if (frev) *frev = a->rom[base + 2];
    if (crev) *crev = a->rom[base + 3];
    return true;
}

/* The ROM: 0x55 0xAA, the "ATOM" ROM header (its offset at 0x48), and in it the two master lists. */
bool Atom_Init(AtomBios* a, const uint8_t* rom, uint32_t len, AtomCard card, uint32_t* scratch, uint32_t scratchBytes) {
    memset(a, 0, sizeof *a);
    a->rom = rom; a->len = len; a->card = card; a->scratch = scratch; a->scratchBytes = scratchBytes;
    if (len < 0x100 || rom[0] != 0x55 || rom[1] != 0xAA) return false;
    uint16_t hdr = crom16(a, 0x48);
    if ((uint32_t)hdr + 0x22 > len || memcmp(rom + hdr + 4, "ATOM", 4) != 0) return false;
    a->cmdTables = crom16(a, hdr + 0x1E); a->dataTables = crom16(a, hdr + 0x20);
    if (!a->cmdTables || !a->dataTables || (uint32_t)a->cmdTables + 4 > len || (uint32_t)a->dataTables + 4 > len) return false;
    uint16_t iio = crom16(a, a->dataTables + 0x32);                      /* IndirectIOAccess: its programs follow its 4-byte header */
    if (iio) index_iio(a, (uint32_t)iio + 4);
    return true;
}
