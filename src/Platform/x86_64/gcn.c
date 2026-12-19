/* gcn.c - a SPIR-V compute shader compiler for AMD GCN 3 (Polaris, gfx803): the shaders Vulkan on this card will run.
 *
 * One pass over the module, one block of straight-line code: every SPIR-V value gets a vector register of its own (a shader that
 * needs more than 256 is refused), booleans are lane masks in scalar register pairs, and the only control flow is the guard every
 * compute shader starts with - `if (gid >= n) return;` - done by switching lanes off in EXEC.
 *
 * Taken: Shader capability, one GLCompute entry point with LocalSize; storage buffers of 32-bit ints and floats (descriptor set 0,
 * bindings 0-3), including blocks with leading scalar members and a trailing runtime array; the GlobalInvocationId, LocalInvocationId
 * and WorkgroupId built-ins; int and float arithmetic, bit operations, shifts, comparisons, select, conversions; GLSL.std.450 Fma,
 * FMin/FMax, SMin/SMax/UMin/UMax, FAbs, Floor, Sqrt, InverseSqrt; Function-storage variables (as registers, the code being one block).
 * Anything else is refused by name, with the instruction that was not understood - deferred, not guessed at.
 *
 * Encodings are AMD's public GCN 3 ISA (VOP3, MUBUF, SOP, SOPP); every instruction is emitted in its widest, simplest form (VOP3,
 * which takes any operand in any slot) - tests/gcn checks the bytes against LLVM's disassembler. Freestanding: no allocation. */
#include <stdint.h>
#include <string.h>
#include "Platform/x86_64/gcn.h"
#include "stdio.h"

#define kMaxIds 2048
#define kMaxMembers 8

enum { K_NONE, K_TYPE, K_CONST, K_VAL, K_BOOL, K_PTR, K_VAR, K_LABEL };
enum { T_VOID = 1, T_BOOL, T_INT, T_FLOAT, T_VEC, T_ARRAY, T_RTARRAY, T_STRUCT, T_PTR, T_FUNC };
enum { SC_INPUT = 1, SC_UNIFORM = 2, SC_FUNCTION = 7, SC_STORAGEBUFFER = 12 };
enum { BI_WORKGROUP_ID = 26, BI_LOCAL_ID = 27, BI_GLOBAL_ID = 28 };

typedef struct {
    uint8_t kind, tk;                       /* what the id is; for a type, which type */
    uint32_t ty;                            /* a value's, constant's, pointer's or variable's type id; a type's element type */
    uint32_t n;                             /* type: element count / member count / storage class; const: its 32-bit bits */
    uint32_t stride;                        /* an array type's ArrayStride */
    int32_t reg;                            /* value: its VGPR; bool: its SGPR pair; function variable: the VGPR last stored */
    uint32_t builtin;                       /* variable: its BuiltIn + 1, 0 if none */
    int32_t binding, comp;                  /* variable: its Binding (-1: none); pointer: component of a built-in (-1: none) */
    uint32_t constOff; int32_t vOff;        /* pointer: the byte offset's constant part and its VGPR (-1: none) */
    int32_t gid[3];                         /* a loaded built-in vec3: the VGPR of each component computed so far (-1: not yet) */
    uint32_t memTy[kMaxMembers], memOff[kMaxMembers];
    int32_t matReg;                         /* constant: the VGPR it was put in (-1: not yet) */
    uint32_t sc;                            /* pointer/variable: storage class */
} Id;

static struct {
    const uint32_t* spv; uint32_t words, bound;
    uint32_t* out; uint32_t outMax, n;
    char* err; int errMax; bool failed;
    Id id[kMaxIds];
    uint32_t entry, entryName; uint32_t local[3]; bool haveEntry, haveLocal;
    uint32_t glsl;                          /* the GLSL.std.450 import's id */
    int32_t vgpr, sgpr;                     /* next free */
    uint32_t bindingMask;
    uint8_t retBlock[kMaxIds];              /* a label whose block is only OpReturn */
    int32_t gidLocal[3];                    /* what the dispatcher left in v0..v2 */
} C;

static void fail(const char* what, uint32_t op) {
    if (C.failed) return;
    C.failed = true;
    snprintf(C.err, (size_t)C.errMax, "%s (SPIR-V op %u)", what, (unsigned)op);
}

static void emit(uint32_t w) {
    if (C.n >= C.outMax) { fail("output buffer full", 0); return; }
    C.out[C.n++] = w;
}

/* ---- operands: the 9-bit source field ---- */
#define S_VCC 106
#define S_EXEC 126
static uint32_t V(int r) { return 256u + (uint32_t)r; }

static int new_vgpr(void) {
    if (C.vgpr >= 256) { fail("more than 256 vector registers needed", 0); return 0; }
    return C.vgpr++;
}
static int new_sgpr_pair(void) {
    C.sgpr = (C.sgpr + 1) & ~1;
    if (C.sgpr + 2 > 100) { fail("out of scalar registers", 0); return 20; }
    int r = C.sgpr; C.sgpr += 2; return r;
}

/* VOP3a/b: op is the 10-bit opcode; vdst (or the compare's scalar destination); sdst2 is VOP3b's carry (bits 14:8) */
static void vop3(uint32_t op, uint32_t vdst, uint32_t s0, uint32_t s1, uint32_t s2, uint32_t extra, uint32_t w1extra) {
    emit(0xD0000000u | (op << 16) | vdst | extra);
    emit(s0 | (s1 << 9) | (s2 << 18) | w1extra);
}
static void sop2(uint32_t op, uint32_t sdst, uint32_t s0, uint32_t s1) { emit(0x80000000u | (op << 23) | (sdst << 16) | (s1 << 8) | s0); }
static void sopp(uint32_t op, uint32_t imm) { emit(0xBF800000u | (op << 16) | imm); }
static void mubuf(uint32_t op, bool offen, uint32_t offset, uint32_t vaddr, uint32_t vdata, uint32_t srsrcPair) {
    emit(0xE0000000u | (op << 18) | (offen ? 1u << 12 : 0) | offset);
    emit(vaddr | (vdata << 8) | ((srsrcPair >> 2) << 16) | (128u << 24));
}

static bool inline_const(uint32_t bits, uint32_t* enc);
static void mov_literal(int vdst, uint32_t lit) {              /* v_mov_b32: an inline constant if it has one, else a trailing literal */
    uint32_t enc;
    if (inline_const(lit, &enc)) { emit(0x7E000000u | ((uint32_t)vdst << 17) | (1u << 9) | enc); return; }
    emit(0x7E000000u | ((uint32_t)vdst << 17) | (1u << 9) | 255u); emit(lit);
}

/* ---- operand access ---- */
static bool inline_const(uint32_t bits, uint32_t* enc) {
    int32_t s = (int32_t)bits;
    if (s >= 0 && s <= 64) { *enc = 128u + bits; return true; }
    if (s >= -16 && s <= -1) { *enc = 192u + (uint32_t)(-s); return true; }
    switch (bits) {
        case 0x3F000000: *enc = 240; return true;  case 0xBF000000: *enc = 241; return true;
        case 0x3F800000: *enc = 242; return true;  case 0xBF800000: *enc = 243; return true;
        case 0x40000000: *enc = 244; return true;  case 0xC0000000: *enc = 245; return true;
        case 0x40800000: *enc = 246; return true;  case 0xC0800000: *enc = 247; return true;
        default: return false;
    }
}
static Id* get(uint32_t i) { static Id dummy; if (i >= C.bound || i >= kMaxIds) { fail("id out of range", 0); return &dummy; } return &C.id[i]; }

/* the source field for a value: a VGPR, an inline constant, or (a constant that has no inline form) a VGPR it is put in */
static uint32_t src(uint32_t i) {
    Id* v = get(i);
    if (v->kind == K_CONST) {
        uint32_t enc;
        if (inline_const(v->n, &enc)) return enc;
        if (v->matReg < 0) { v->matReg = new_vgpr(); mov_literal(v->matReg, v->n); }
        return V(v->matReg);
    }
    if (v->kind == K_VAL) return V(v->reg);
    fail("an operand that is not a value", 0);
    return 0;
}
static int vreg_of(uint32_t i) {            /* the value in a vector register (a constant is put in one) */
    Id* v = get(i);
    if (v->kind == K_VAL) return v->reg;
    if (v->kind == K_CONST) {
        if (v->matReg < 0) { v->matReg = new_vgpr(); mov_literal(v->matReg, v->n); }
        return v->matReg;
    }
    fail("an operand that is not a value", 0);
    return 0;
}
static int fresh_const_vgpr(uint32_t bits) { int r = new_vgpr(); mov_literal(r, bits); return r; }

static void set_val(uint32_t resTy, uint32_t resId, int reg) { Id* r = get(resId); r->kind = K_VAL; r->ty = resTy; r->reg = reg; }

/* ---- VOP3 opcodes (VOP2 op + 0x100, VOP1 op + 0x140, VOPC as is) ---- */
enum {
    O_CNDMASK = 0x100, O_ADD_F32 = 0x101, O_SUB_F32 = 0x102, O_MUL_F32 = 0x105, O_MIN_F32 = 0x10A, O_MAX_F32 = 0x10B,
    O_MIN_I32 = 0x10C, O_MAX_I32 = 0x10D, O_MIN_U32 = 0x10E, O_MAX_U32 = 0x10F, O_LSHRREV = 0x110, O_ASHRREV = 0x111, O_LSHLREV = 0x112,
    O_AND = 0x113, O_OR = 0x114, O_XOR = 0x115, O_ADD_U32 = 0x119, O_SUB_U32 = 0x11A,
    O_MOV = 0x141, O_CVT_F32_I32 = 0x145, O_CVT_F32_U32 = 0x146, O_CVT_U32_F32 = 0x147, O_CVT_I32_F32 = 0x148, O_FLOOR_F32 = 0x15F,
    O_RSQ_F32 = 0x164, O_SQRT_F32 = 0x167, O_NOT = 0x16B,
    O_MAD_U32_U24 = 0x1C3, O_FMA_F32 = 0x1CB, O_MUL_LO_U32 = 0x285
};

static int alu2(uint32_t op, uint32_t a, uint32_t b) {              /* d = op(a, b) */
    int d = new_vgpr();
    uint32_t extra = (op == O_ADD_U32 || op == O_SUB_U32) ? (uint32_t)S_VCC << 8 : 0;
    vop3(op, (uint32_t)d, a, b, 0, extra, 0);
    return d;
}
static int alu1(uint32_t op, uint32_t a, uint32_t absBits) { int d = new_vgpr(); vop3(op, (uint32_t)d, a, 0, 0, absBits << 8, 0); return d; }

/* ---- types ---- */
static bool scalar32(uint32_t ty) { const Id* t = get(ty); return t->kind == K_TYPE && (t->tk == T_INT || t->tk == T_FLOAT || t->tk == T_BOOL); }

/* ---- pointers ---- */
static void add_offset(Id* p, uint32_t idxId, uint32_t stride) {
    const Id* ix = get(idxId);
    if (ix->kind == K_CONST) { p->constOff += ix->n * stride; return; }
    int r;
    if (stride == 1) r = vreg_of(idxId);
    else if ((stride & (stride - 1)) == 0) { uint32_t sh = 0; while ((1u << sh) < stride) sh++; r = alu2(O_LSHLREV, 128u + sh, src(idxId)); }
    else r = alu2(O_MUL_LO_U32, src(idxId), V(fresh_const_vgpr(stride)));
    if (p->vOff < 0) p->vOff = r; else p->vOff = alu2(O_ADD_U32, V(p->vOff), V(r));
}

static void op_access_chain(const uint32_t* w, uint32_t wc) {
    Id* res = get(w[2]);
    const Id* base = get(w[3]);
    if (base->kind != K_VAR && base->kind != K_PTR) { fail("an access chain on something that is not a variable", 65); return; }
    res->kind = K_PTR; res->ty = w[1]; res->binding = base->binding; res->comp = base->comp; res->builtin = base->builtin;
    res->constOff = base->constOff; res->vOff = base->vOff; res->sc = base->sc; res->reg = base->reg;
    uint32_t cur = get(base->ty)->ty;                                                /* the pointee type of the base */
    for (uint32_t i = 4; i < wc; i++) {
        const Id* t = get(cur);
        if (t->tk == T_STRUCT) {
            const Id* ix = get(w[i]);
            if (ix->kind != K_CONST || ix->n >= t->n || ix->n >= kMaxMembers) { fail("a struct member index that is not a constant", 65); return; }
            res->constOff += t->memOff[ix->n]; cur = t->memTy[ix->n];
        } else if (t->tk == T_ARRAY || t->tk == T_RTARRAY) {
            if (!t->stride) { fail("an array without a stride", 65); return; }
            add_offset(res, w[i], t->stride); cur = t->ty;
        } else if (t->tk == T_VEC) {
            const Id* ix = get(w[i]);
            if (ix->kind != K_CONST) { fail("a vector component that is not a constant", 65); return; }
            if (res->builtin) res->comp = (int32_t)ix->n; else res->constOff += 4 * ix->n;
            cur = t->ty;
        } else { fail("an access chain into a type it does not know", 65); return; }
    }
    if (C.failed) return;
}

/* a built-in's component, computed on first use */
static int builtin_comp(Id* var, uint32_t comp) {
    if (comp > 2) { fail("a built-in component out of range", 0); return 0; }
    if (var->gid[comp] >= 0) return var->gid[comp];
    int r;
    uint32_t b = var->builtin - 1;
    if (b == BI_LOCAL_ID) r = C.gidLocal[comp];
    else if (b == BI_WORKGROUP_ID) { r = new_vgpr(); vop3(O_MOV, (uint32_t)r, 16u + comp, 0, 0, 0, 0); }
    else {                                                      /* global id = workgroup id * local size + local id */
        uint32_t ls = C.local[comp];
        r = new_vgpr();
        vop3(O_MAD_U32_U24, (uint32_t)r, 16u + comp, V(fresh_const_vgpr(ls)), V(C.gidLocal[comp]), 0, 0);
    }
    var->gid[comp] = r;
    return r;
}

static void op_load(const uint32_t* w) {
    Id* p = get(w[3]);
    if (p->kind != K_VAR && p->kind != K_PTR) { fail("a load through something that is not a pointer", 61); return; }
    if (p->sc == SC_FUNCTION) {
        if (p->reg < 0) { fail("a load from a variable that was never stored", 61); return; }
        set_val(w[1], w[2], p->reg); return;
    }
    if (p->sc == SC_INPUT) {
        if (!p->builtin) { fail("an Input that is not a built-in", 61); return; }
        const Id* t = get(w[1]);
        if (t->tk == T_VEC) {                                    /* the whole vector: components computed on use; remember on the result */
            Id* r = get(w[2]); r->kind = K_VAL; r->ty = w[1]; r->reg = -1; r->builtin = p->builtin;
            for (int c = 0; c < 3; c++) r->gid[c] = -1;
            r->comp = -2;                                        /* a built-in vector value */
            return;
        }
        if (p->comp < 0) { fail("a built-in read that is not a vector or one component", 61); return; }
        int r = builtin_comp(get(p->reg >= 0 ? (uint32_t)p->reg : 0), (uint32_t)p->comp);
        set_val(w[1], w[2], r); return;
    }
    if ((p->sc != SC_STORAGEBUFFER && p->sc != SC_UNIFORM) || p->binding < 0 || p->binding >= kGcnMaxBindings) { fail("a load from a buffer that is not set 0, binding 0-3", 61); return; }
    if (!scalar32(w[1])) { fail("a load of something that is not a 32-bit scalar", 61); return; }
    C.bindingMask |= 1u << p->binding;
    int d = new_vgpr();
    if (p->vOff >= 0) { if (p->constOff > 4095) { fail("a constant offset past 4095", 61); return; } mubuf(0x14, true, p->constOff, (uint32_t)p->vOff, (uint32_t)d, 4u * (uint32_t)p->binding); }
    else { if (p->constOff > 4095) { fail("a constant offset past 4095", 61); return; } mubuf(0x14, false, p->constOff, 0, (uint32_t)d, 4u * (uint32_t)p->binding); }
    sopp(0xC, 0x0F70);                                           /* s_waitcnt vmcnt(0) */
    set_val(w[1], w[2], d);
}

static void op_store(const uint32_t* w) {
    Id* p = get(w[1]);
    if (p->kind != K_VAR && p->kind != K_PTR) { fail("a store through something that is not a pointer", 62); return; }
    if (p->sc == SC_FUNCTION) { p->reg = vreg_of(w[2]); return; }
    if ((p->sc != SC_STORAGEBUFFER && p->sc != SC_UNIFORM) || p->binding < 0 || p->binding >= kGcnMaxBindings) { fail("a store to something that is not set 0, binding 0-3", 62); return; }
    if (p->constOff > 4095) { fail("a constant offset past 4095", 62); return; }
    C.bindingMask |= 1u << p->binding;
    int v = vreg_of(w[2]);
    if (p->vOff >= 0) mubuf(0x1C, true, p->constOff, (uint32_t)p->vOff, (uint32_t)v, 4u * (uint32_t)p->binding);
    else mubuf(0x1C, false, p->constOff, 0, (uint32_t)v, 4u * (uint32_t)p->binding);
}

/* ---- comparisons: a lane mask in a scalar pair ---- */
static void compare(const uint32_t* w, uint32_t op) {
    int s = new_sgpr_pair();
    vop3(op, (uint32_t)s, src(w[3]), src(w[4]), 0, 0, 0);
    Id* r = get(w[2]); r->kind = K_BOOL; r->ty = w[1]; r->reg = s;
}

static void ext_inst(const uint32_t* w, uint32_t wc) {
    if (w[3] != C.glsl) { fail("an extended instruction set that is not GLSL.std.450", 12); return; }
    uint32_t e = w[4];
    int d = 0;
    switch (e) {
        case 4:  d = alu1(O_MOV, src(w[5]), 1); break;                                  /* FAbs: v_mov with |abs| */
        case 8:  d = alu1(O_FLOOR_F32, src(w[5]), 0); break;
        case 31: d = alu1(O_SQRT_F32, src(w[5]), 0); break;
        case 32: d = alu1(O_RSQ_F32, src(w[5]), 0); break;
        case 37: d = alu2(O_MIN_F32, src(w[5]), V(vreg_of(w[6]))); break;               /* FMin */
        case 38: d = alu2(O_MIN_U32, src(w[5]), V(vreg_of(w[6]))); break;
        case 39: d = alu2(O_MIN_I32, src(w[5]), V(vreg_of(w[6]))); break;
        case 40: d = alu2(O_MAX_F32, src(w[5]), V(vreg_of(w[6]))); break;               /* FMax */
        case 41: d = alu2(O_MAX_U32, src(w[5]), V(vreg_of(w[6]))); break;
        case 42: d = alu2(O_MAX_I32, src(w[5]), V(vreg_of(w[6]))); break;
        case 50: if (wc < 8) { fail("Fma with too few operands", 12); return; }
                 d = new_vgpr(); vop3(O_FMA_F32, (uint32_t)d, src(w[5]), V(vreg_of(w[6])), V(vreg_of(w[7])), 0, 0); break;
        default: { char b[64]; snprintf(b, sizeof b, "GLSL.std.450 instruction %u is not taken", (unsigned)e); fail(b, 12); return; }
    }
    set_val(w[1], w[2], d);
}

/* one instruction of the entry function's body */
static void body_op(uint32_t op, const uint32_t* w, uint32_t wc) {
    if (C.failed) return;
    switch (op) {
        case 61: op_load(w); break;
        case 62: op_store(w); break;
        case 65: case 66: op_access_chain(w, wc); break;
        case 59: {                                                  /* a variable inside the function */
            Id* v = get(w[2]); v->kind = K_VAR; v->ty = w[1]; v->sc = w[3]; v->reg = -1; v->binding = -1; v->comp = -1; break;
        }
        case 81: {                                                  /* CompositeExtract: only from a built-in vector */
            Id* c = get(w[3]);
            if (c->kind != K_VAL || c->comp != -2 || wc != 5) { fail("CompositeExtract of something other than a built-in vector component", 81); return; }
            set_val(w[1], w[2], builtin_comp(c, w[4])); break;
        }
        case 124: { Id* a = get(w[3]); Id* r = get(w[2]); *r = *a; r->ty = w[1]; break; }      /* Bitcast: the same bits */
        case 126: set_val(w[1], w[2], alu2(O_SUB_U32, 128u, src(w[3]))); break;                 /* SNegate */
        case 127: set_val(w[1], w[2], alu2(O_MUL_F32, 243u, V(vreg_of(w[3])))); break;          /* FNegate: x * -1.0 */
        case 128: set_val(w[1], w[2], alu2(O_ADD_U32, src(w[3]), V(vreg_of(w[4])))); break;
        case 130: set_val(w[1], w[2], alu2(O_SUB_U32, src(w[3]), V(vreg_of(w[4])))); break;
        case 132: set_val(w[1], w[2], alu2(O_MUL_LO_U32, src(w[3]), V(vreg_of(w[4])))); break;
        case 129: set_val(w[1], w[2], alu2(O_ADD_F32, src(w[3]), V(vreg_of(w[4])))); break;
        case 131: set_val(w[1], w[2], alu2(O_SUB_F32, src(w[3]), V(vreg_of(w[4])))); break;
        case 133: set_val(w[1], w[2], alu2(O_MUL_F32, src(w[3]), V(vreg_of(w[4])))); break;
        case 109: set_val(w[1], w[2], alu1(O_CVT_U32_F32, src(w[3]), 0)); break;
        case 110: set_val(w[1], w[2], alu1(O_CVT_I32_F32, src(w[3]), 0)); break;
        case 111: set_val(w[1], w[2], alu1(O_CVT_F32_I32, src(w[3]), 0)); break;
        case 112: set_val(w[1], w[2], alu1(O_CVT_F32_U32, src(w[3]), 0)); break;
        case 194: set_val(w[1], w[2], alu2(O_LSHRREV, src(w[4]), V(vreg_of(w[3])))); break;     /* shifts take (shift, value) here */
        case 195: set_val(w[1], w[2], alu2(O_ASHRREV, src(w[4]), V(vreg_of(w[3])))); break;
        case 196: set_val(w[1], w[2], alu2(O_LSHLREV, src(w[4]), V(vreg_of(w[3])))); break;
        case 197: set_val(w[1], w[2], alu2(O_OR, src(w[3]), V(vreg_of(w[4])))); break;
        case 198: set_val(w[1], w[2], alu2(O_XOR, src(w[3]), V(vreg_of(w[4])))); break;
        case 199: set_val(w[1], w[2], alu2(O_AND, src(w[3]), V(vreg_of(w[4])))); break;
        case 200: set_val(w[1], w[2], alu1(O_NOT, src(w[3]), 0)); break;
        /* integer compares (VOPC: I32 0xC1.. , U32 0xC9..): lt 1, eq 2, le 3, gt 4, ne 5, ge 6 */
        case 170: compare(w, 0xC2); break;  case 171: compare(w, 0xC5); break;
        case 172: compare(w, 0xCC); break;  case 173: compare(w, 0xC4); break;
        case 174: compare(w, 0xCE); break;  case 175: compare(w, 0xC6); break;
        case 176: compare(w, 0xC9); break;  case 177: compare(w, 0xC1); break;
        case 178: compare(w, 0xCB); break;  case 179: compare(w, 0xC3); break;
        /* float compares: lt 0x41, eq 0x42, le 0x43, gt 0x44, lg 0x45, ge 0x46, neq 0x4D */
        case 180: compare(w, 0x42); break;  case 182: compare(w, 0x45); break;  case 183: compare(w, 0x4D); break;
        case 184: compare(w, 0x41); break;  case 186: compare(w, 0x44); break;
        case 188: compare(w, 0x43); break;  case 190: compare(w, 0x46); break;
        case 169: {                                                  /* Select: cndmask takes the second where the mask is set */
            const Id* c = get(w[3]);
            if (c->kind != K_BOOL) { fail("a Select whose condition is not a comparison", 169); return; }
            int d = new_vgpr();
            vop3(O_CNDMASK, (uint32_t)d, src(w[5]), V(vreg_of(w[4])), (uint32_t)c->reg, 0, 0);
            set_val(w[1], w[2], d); break;
        }
        case 167: case 166: case 165: {                              /* LogicalAnd/Or/NotEqual on masks */
            const Id *a = get(w[3]), *b = get(w[4]);
            if (a->kind != K_BOOL || b->kind != K_BOOL) { fail("a logical operation on something that is not a comparison", op); return; }
            int s = new_sgpr_pair();
            sop2(op == 167 ? 0x0D : op == 166 ? 0x0F : 0x11, (uint32_t)s, (uint32_t)a->reg, (uint32_t)b->reg);
            Id* r = get(w[2]); r->kind = K_BOOL; r->ty = w[1]; r->reg = s; break;
        }
        case 168: {
            const Id* a = get(w[3]);
            if (a->kind != K_BOOL) { fail("a LogicalNot of something that is not a comparison", 168); return; }
            int s = new_sgpr_pair();
            emit(0xBE800000u | (5u << 8) | ((uint32_t)s << 16) | (uint32_t)a->reg);     /* s_not_b64 */
            Id* r = get(w[2]); r->kind = K_BOOL; r->ty = w[1]; r->reg = s; break;
        }
        case 12: ext_inst(w, wc); break;
        case 247: case 246: break;                                  /* merge instructions: no meaning for what is done here */
        case 249: break;                                            /* a plain branch to the next block */
        case 251: if (wc != 3) fail("a switch with cases", 251); break;      /* glslc's one-case wrapper around the body */
        case 250: {                                                 /* BranchConditional: the guard `if (...) return;` */
            const Id* c = get(w[1]);
            if (c->kind != K_BOOL) { fail("a branch on something that is not a comparison", 250); return; }
            bool tRet = C.retBlock[w[2] < kMaxIds ? w[2] : 0], fRet = C.retBlock[w[3] < kMaxIds ? w[3] : 0];
            if (tRet == fRet) { fail("control flow other than an early return", 250); return; }
            /* lanes that return are switched off: exec &= ~mask (returns when true) or exec &= mask (returns when false) */
            sop2(tRet ? 0x13 : 0x0D, S_EXEC, S_EXEC, (uint32_t)c->reg);
            break;
        }
        default: { char b[64]; snprintf(b, sizeof b, "instruction %u is not taken", (unsigned)op); fail(b, op); break; }
    }
}

bool Gcn_CompileSpirv(const uint32_t* spv, uint32_t words, uint32_t* out, uint32_t outMax, GcnShader* info, char* err, int errMax) {
    memset(&C, 0, sizeof C);
    C.spv = spv; C.words = words; C.out = out; C.outMax = outMax; C.err = err; C.errMax = errMax;
    err[0] = 0;
    if (words < 5 || spv[0] != 0x07230203u) { snprintf(err, (size_t)errMax, "not a SPIR-V module"); return false; }
    C.bound = spv[3];
    if (C.bound > kMaxIds) { snprintf(err, (size_t)errMax, "the module has %u ids; the limit is %u", (unsigned)C.bound, (unsigned)kMaxIds); return false; }
    for (uint32_t i = 0; i < kMaxIds; i++) { C.id[i].binding = -1; C.id[i].comp = -1; C.id[i].reg = -1; C.id[i].vOff = -1; C.id[i].matReg = -1; for (int k = 0; k < 3; k++) C.id[i].gid[k] = -1; }
    C.local[0] = C.local[1] = C.local[2] = 1;

    /* pass 1: everything outside functions, and which blocks are only a return */
    uint32_t p = 5, funcId = 0; bool inFunc = false, inEntry = false; uint32_t bodyStart = 0, bodyEnd = 0;
    while (p < words && !C.failed) {
        uint32_t op = spv[p] & 0xFFFF, wc = spv[p] >> 16;
        if (!wc || p + wc > words) { fail("a malformed instruction", op); break; }
        const uint32_t* w = spv + p;
        if (!inFunc) {
            switch (op) {
                case 17: if (w[1] != 1 /* Shader */) { char b[64]; snprintf(b, sizeof b, "capability %u is not taken", (unsigned)w[1]); fail(b, 17); } break;
                case 11: if (wc >= 3 && memcmp(&w[2], "GLSL.std.450", 12) == 0) C.glsl = w[1]; break;
                case 15: if (!C.haveEntry && w[1] == 5 /* GLCompute */) { C.entry = w[2]; C.haveEntry = true; } break;
                case 16: if (w[1] == C.entry && w[2] == 17) { C.local[0] = w[3]; C.local[1] = w[4]; C.local[2] = w[5]; C.haveLocal = true; } break;
                case 19: get(w[1])->kind = K_TYPE; get(w[1])->tk = T_VOID; break;
                case 20: get(w[1])->kind = K_TYPE; get(w[1])->tk = T_BOOL; break;
                case 21: if (w[2] != 32) fail("an integer type that is not 32 bits wide", 21); get(w[1])->kind = K_TYPE; get(w[1])->tk = T_INT; get(w[1])->n = w[3]; break;
                case 22: if (w[2] != 32) fail("a float type that is not 32 bits wide", 22); get(w[1])->kind = K_TYPE; get(w[1])->tk = T_FLOAT; break;
                case 23: { Id* t = get(w[1]); t->kind = K_TYPE; t->tk = T_VEC; t->ty = w[2]; t->n = w[3]; break; }
                case 28: { Id* t = get(w[1]); t->kind = K_TYPE; t->tk = T_ARRAY; t->ty = w[2]; t->n = get(w[3])->n; break; }
                case 29: { Id* t = get(w[1]); t->kind = K_TYPE; t->tk = T_RTARRAY; t->ty = w[2]; break; }
                case 30: {
                    Id* t = get(w[1]); t->kind = K_TYPE; t->tk = T_STRUCT; t->n = wc - 2;
                    if (t->n > kMaxMembers) fail("a struct with more than 8 members", 30);
                    for (uint32_t m = 0; m < t->n && m < kMaxMembers; m++) t->memTy[m] = w[2 + m];
                    break;
                }
                case 32: { Id* t = get(w[1]); t->kind = K_TYPE; t->tk = T_PTR; t->n = w[2]; t->ty = w[3]; break; }
                case 33: get(w[1])->kind = K_TYPE; get(w[1])->tk = T_FUNC; break;
                case 41: case 42: { Id* c = get(w[2]); c->kind = K_CONST; c->ty = w[1]; c->n = op == 41; break; }
                case 43: { if (wc != 4) fail("a constant wider than 32 bits", 43); Id* c = get(w[2]); c->kind = K_CONST; c->ty = w[1]; c->n = w[3]; break; }
                case 71: {                                                  /* Decorate */
                    Id* t = get(w[1]);
                    if (w[2] == 6) t->stride = w[3];                       /* ArrayStride */
                    else if (w[2] == 11) t->builtin = w[3] + 1;           /* BuiltIn */
                    else if (w[2] == 33) t->binding = (int32_t)w[3];      /* Binding */
                    else if (w[2] == 34 && w[3] != 0) fail("a descriptor set other than 0", 71);
                    break;
                }
                case 72: { Id* t = get(w[1]); if (w[3] == 35 && w[2] < kMaxMembers) t->memOff[w[2]] = w[4]; break; }   /* MemberDecorate Offset */
                case 59: {
                    Id* v = get(w[2]); v->kind = K_VAR; v->ty = w[1]; v->sc = w[3];
                    for (int c = 0; c < 3; c++) v->gid[c] = -1;
                    v->reg = (int32_t)w[2];                                 /* a built-in variable: its own id, for builtin_comp */
                    if (w[3] == SC_UNIFORM || w[3] == SC_STORAGEBUFFER || w[3] == SC_INPUT) break;
                    if (w[3] != 6 /* Private */) { char b[64]; snprintf(b, sizeof b, "storage class %u is not taken", (unsigned)w[3]); fail(b, 59); }
                    break;
                }
                case 54: inFunc = true; funcId = w[2]; inEntry = funcId == C.entry; bodyStart = p + wc; break;
                default: break;
            }
        } else {
            if (op == 56) { if (inEntry) bodyEnd = p; inFunc = false; inEntry = false; }
        }
        p += wc;
    }
    if (!C.failed && !C.haveEntry) fail("no GLCompute entry point", 15);
    if (!C.failed && !bodyEnd) fail("the entry point has no body", 54);
    if (C.failed) return false;
    /* the return-only blocks: a label directly followed by OpReturn, or by a branch to such a block (glslc wraps the body in a one-case
     * switch whose merge block is the return, and writes an early `return` as a branch to it) */
    for (bool again = true; again;) {
        again = false;
        for (p = bodyStart; p < bodyEnd;) {
            uint32_t wc = spv[p] >> 16, op = spv[p] & 0xFFFF;
            if (op == 248 && p + wc < bodyEnd && spv[p + 1] < kMaxIds && !C.retBlock[spv[p + 1]]) {
                const uint32_t* nx = spv + p + wc;
                uint32_t nop = nx[0] & 0xFFFF;
                if (nop == 253 || (nop == 249 && nx[1] < kMaxIds && C.retBlock[nx[1]])) { C.retBlock[spv[p + 1]] = 1; again = true; }
            }
            p += wc;
        }
    }
    /* the built-in variables point at themselves: gid[] lives on the variable, and pointers carry its id in reg */
    C.vgpr = 3; C.sgpr = 20;
    C.gidLocal[0] = 0; C.gidLocal[1] = 1; C.gidLocal[2] = 2;
    for (uint32_t i = 0; i < C.bound; i++) if (C.id[i].kind == K_VAR && C.id[i].sc == SC_INPUT) C.id[i].comp = -1;

    /* pass 2: the body */
    bool skipping = false;
    for (p = bodyStart; p < bodyEnd && !C.failed;) {
        uint32_t op = spv[p] & 0xFFFF, wc = spv[p] >> 16;
        const uint32_t* w = spv + p;
        if (op == 248) skipping = w[1] < kMaxIds && C.retBlock[w[1]];       /* a return-only block is not run: its lanes were switched off */
        else if (op == 253 || op == 254 || op == 255) {}                    /* the end of the body: s_endpgm follows it */
        else if (!skipping) body_op(op, w, wc);
        p += wc;
    }
    if (C.failed) return false;
    sopp(1, 0);                                                              /* s_endpgm */
    if (C.failed) return false;
    info->codeDwords = C.n; info->vgprs = (uint32_t)C.vgpr; info->sgprs = (uint32_t)C.sgpr + 4;   /* + VCC and its neighbour */
    info->localSize[0] = C.local[0]; info->localSize[1] = C.local[1]; info->localSize[2] = C.local[2];
    info->bindingMask = C.bindingMask;
    return true;
}
