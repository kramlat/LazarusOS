/*
 * vk_spirv.c - the CPU device's SPIR-V interpreter (see vk_spirv.h)
 *
 * Loading decodes the module once: types, constants, decorations, variables (each given a fixed place in a scratch area, or the
 * push-constant bytes), entry points, and the instruction list with the index of every label. Running an entry point is then a walk
 * over that list with one register per result id. Values are up to four 32-bit components; booleans are 0/1; a pointer is a region
 * (scratch or push constants) and a byte offset; an image is its descriptor set and binding. One invocation runs at a time (the device is single-threaded).
 */
#include "vk_spirv.h"
#include "MemoryMgr/MemoryManager.h"
#include <stdio.h>
#include <string.h>

enum { TK_NONE, TK_VOID, TK_BOOL, TK_INT, TK_FLOAT, TK_VECTOR, TK_ARRAY, TK_STRUCT, TK_POINTER, TK_FUNCTION, TK_IMAGE };
enum { SC_UNIFORM_CONSTANT = 0, SC_INPUT = 1, SC_OUTPUT = 3, SC_PRIVATE = 6, SC_FUNCTION = 7, SC_PUSH_CONSTANT = 9 };
enum { BI_POSITION = 0, BI_FRAG_COORD = 15, BI_VERTEX_INDEX = 42, BI_INSTANCE_INDEX = 43 };
enum { REGION_SCRATCH = 0, REGION_PUSH = 1, REGION_DESCRIPTOR = 2 };   /* DESCRIPTOR: c[1] set, c[2] binding */

#define SPV_MAX_STEPS 200000u
#define SPV_MAX_VARS  64
#define SPV_MAX_MDEC  128

typedef struct {
    uint8_t kind, count, is_signed;
    uint32_t elem, length, storage, nmembers;
    const uint32_t *members;
} spv_type;

typedef struct { uint32_t c[4]; } spv_val;
typedef struct { uint16_t op, len; const uint32_t *w; } spv_ins;
typedef struct { uint32_t id, storage, type, offset; } spv_var;

struct lzspv_module {
    uint32_t *code;
    uint32_t bound;
    spv_type *types;
    spv_val *vals;
    int32_t *builtin, *location, *stride, *dset, *dbinding;
    uint32_t *rtype;                /* the result type of every id that has one */
    struct { uint32_t sid, member, offset; int32_t builtin; bool has_offset; } mdec[SPV_MAX_MDEC];
    uint32_t nmdec;
    spv_ins *ins;
    uint32_t nins;
    uint32_t *label_ins;
    struct { uint32_t model, func; char name[32]; } entry[4];
    uint32_t nentry;
    uint32_t *func_ins;
    spv_var vars[SPV_MAX_VARS];
    uint32_t nvars;
    uint8_t *scratch;
    uint32_t scratch_size;
};

static void *spv_alloc(size_t n) { return (void *)NewPtrClear((Size)(n ? n : 1)); }
static void spv_free(void *p) { if (p) DisposePtr((Ptr)p); }

static float f_of(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static uint32_t u_of(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

static const spv_type *ty(const lzspv_module *m, uint32_t id) { return id < m->bound ? &m->types[id] : &m->types[0]; }
static uint32_t ncomp(const lzspv_module *m, uint32_t type) { const spv_type *t = ty(m, type); return t->kind == TK_VECTOR ? t->count : 1u; }

static int mdec_find(const lzspv_module *m, uint32_t sid, uint32_t member) {
    for (uint32_t i = 0; i < m->nmdec; i++) if (m->mdec[i].sid == sid && m->mdec[i].member == member) return (int)i;
    return -1;
}

static uint32_t type_size(const lzspv_module *m, uint32_t id, int depth);

static uint32_t member_offset(const lzspv_module *m, uint32_t sid, uint32_t member) {
    int d = mdec_find(m, sid, member);
    if (d >= 0 && m->mdec[d].has_offset) return m->mdec[d].offset;
    uint32_t off = 0;
    const spv_type *t = ty(m, sid);
    for (uint32_t i = 0; i < member && i < t->nmembers; i++) off += type_size(m, t->members[i], 1);
    return off;
}

static uint32_t type_size(const lzspv_module *m, uint32_t id, int depth) {
    const spv_type *t = ty(m, id);
    if (depth > 8) return 0;
    switch (t->kind) {
        case TK_BOOL: case TK_INT: case TK_FLOAT: return 4;
        case TK_VECTOR: return 4u * t->count;
        case TK_ARRAY: return t->length * (m->stride[id] > 0 ? (uint32_t)m->stride[id] : type_size(m, t->elem, depth + 1));
        case TK_STRUCT: {
            uint32_t end = 0;
            for (uint32_t i = 0; i < t->nmembers; i++) {
                uint32_t e = member_offset(m, id, i) + type_size(m, t->members[i], depth + 1);
                if (e > end) end = e;
            }
            return end;
        }
        default: return 0;
    }
}

static bool op_supported(uint16_t op) {
    switch (op) {
        case 0: case 1: case 5: case 6: case 8: case 317: case 330:                         /* Nop Undef Name MemberName Line NoLine ModuleProcessed */
        case 59: case 61: case 62: case 65: case 66:                                        /* Variable Load Store AccessChain InBoundsAccessChain */
        case 79: case 80: case 81: case 82: case 124:                                       /* VectorShuffle Composite* Bitcast */
        case 95: case 100: case 142:                                                        /* ImageFetch Image VectorTimesScalar */
        case 109: case 110: case 111: case 112:                                             /* conversions */
        case 126: case 127: case 128: case 129: case 130: case 131: case 132: case 133:     /* negate, add, sub, mul */
        case 134: case 135: case 136: case 137: case 138: case 139:                         /* div, mod, rem */
        case 164: case 165: case 166: case 167: case 168: case 169:                         /* logical, Select */
        case 170: case 171: case 172: case 173: case 174: case 175: case 176: case 177: case 178: case 179:   /* integer compares */
        case 180: case 182: case 184: case 186: case 188: case 190:                         /* ordered float compares */
        case 194: case 195: case 196: case 197: case 198: case 199: case 200:               /* shifts, bitwise, Not */
        case 245: case 246: case 247: case 248: case 249: case 250: case 252: case 253:     /* Phi, merges, Label, branches, Kill, Return */
            return true;
        default:
            return false;
    }
}

void lzspv_free(lzspv_module *m) {
    if (!m) return;
    spv_free(m->code); spv_free(m->types); spv_free(m->vals); spv_free(m->builtin); spv_free(m->location); spv_free(m->stride); spv_free(m->dset); spv_free(m->dbinding); spv_free(m->rtype);
    spv_free(m->ins); spv_free(m->label_ins); spv_free(m->func_ins); spv_free(m->scratch);
    spv_free(m);
}

lzspv_module *lzspv_load(const uint32_t *code, size_t words, char *why, size_t why_len) {
    if (why && why_len) why[0] = 0;
    if (!code || words < 5 || code[0] != 0x07230203u) { if (why) snprintf(why, why_len, "not SPIR-V"); return NULL; }
    uint32_t bound = code[3];
    if (bound == 0 || bound > 65536u) { if (why) snprintf(why, why_len, "bad id bound"); return NULL; }
    lzspv_module *m = (lzspv_module *)spv_alloc(sizeof *m);
    if (!m) return NULL;
    m->bound = bound;
    m->code = (uint32_t *)spv_alloc(words * 4u);
    m->types = (spv_type *)spv_alloc(sizeof(spv_type) * bound);
    m->vals = (spv_val *)spv_alloc(sizeof(spv_val) * bound);
    m->builtin = (int32_t *)spv_alloc(sizeof(int32_t) * bound);
    m->location = (int32_t *)spv_alloc(sizeof(int32_t) * bound);
    m->stride = (int32_t *)spv_alloc(sizeof(int32_t) * bound);
    m->dset = (int32_t *)spv_alloc(sizeof(int32_t) * bound);
    m->dbinding = (int32_t *)spv_alloc(sizeof(int32_t) * bound);
    m->rtype = (uint32_t *)spv_alloc(sizeof(uint32_t) * bound);
    m->label_ins = (uint32_t *)spv_alloc(sizeof(uint32_t) * bound);
    m->func_ins = (uint32_t *)spv_alloc(sizeof(uint32_t) * bound);
    m->ins = (spv_ins *)spv_alloc(sizeof(spv_ins) * words);
    if (!m->code || !m->types || !m->vals || !m->builtin || !m->location || !m->stride || !m->dset || !m->dbinding || !m->rtype || !m->label_ins || !m->func_ins || !m->ins) {
        lzspv_free(m);
        return NULL;
    }
    memcpy(m->code, code, words * 4u);
    for (uint32_t i = 0; i < bound; i++) { m->builtin[i] = -1; m->location[i] = -1; }

    bool in_function = false;
    for (size_t p = 5; p < words; ) {
        uint32_t w0 = m->code[p];
        uint16_t op = (uint16_t)(w0 & 0xFFFFu), len = (uint16_t)(w0 >> 16);
        const uint32_t *w = &m->code[p];
        if (len == 0 || p + len > words) { if (why) snprintf(why, why_len, "truncated instruction"); lzspv_free(m); return NULL; }
        #define ID(k) (w[k] < bound ? w[k] : 0u)
        if (len >= 3 && ((op >= 41 && op <= 46) || op == 59 || op == 1 ||
                         (in_function && op != 62 && op != 0 && op != 5 && op != 6 && op != 8 && op != 317 && op != 330 && (op < 246 || op > 253))))
            m->rtype[ID(2)] = ID(1);
        switch (op) {
            case 17: if (w[1] != 1) { if (why) snprintf(why, why_len, "capability %u", (unsigned)w[1]); lzspv_free(m); return NULL; } break;
            case 15:                                                         /* EntryPoint */
                if (m->nentry < 4) {
                    m->entry[m->nentry].model = w[1];
                    m->entry[m->nentry].func = ID(2);
                    strncpy(m->entry[m->nentry].name, (const char *)&w[3], sizeof m->entry[0].name - 1);
                    m->nentry++;
                }
                break;
            case 71:                                                         /* Decorate */
                if (w[2] == 11 && len >= 4) m->builtin[ID(1)] = (int32_t)w[3];
                else if (w[2] == 30 && len >= 4) m->location[ID(1)] = (int32_t)w[3];
                else if (w[2] == 6 && len >= 4) m->stride[ID(1)] = (int32_t)w[3];
                else if (w[2] == 34 && len >= 4) m->dset[ID(1)] = (int32_t)w[3];
                else if (w[2] == 33 && len >= 4) m->dbinding[ID(1)] = (int32_t)w[3];
                break;
            case 72:                                                         /* MemberDecorate */
                if ((w[3] == 35 || w[3] == 11) && len >= 5) {
                    int d = mdec_find(m, ID(1), w[2]);
                    if (d < 0 && m->nmdec < SPV_MAX_MDEC) {
                        d = (int)m->nmdec++;
                        m->mdec[d].sid = ID(1); m->mdec[d].member = w[2]; m->mdec[d].builtin = -1;
                    }
                    if (d >= 0) {
                        if (w[3] == 35) { m->mdec[d].offset = w[4]; m->mdec[d].has_offset = true; }
                        else m->mdec[d].builtin = (int32_t)w[4];
                    }
                }
                break;
            case 19: m->types[ID(1)].kind = TK_VOID; break;
            case 20: m->types[ID(1)].kind = TK_BOOL; break;
            case 21: if (w[2] != 32) goto unsupported; m->types[ID(1)].kind = TK_INT; m->types[ID(1)].is_signed = (uint8_t)w[3]; break;
            case 22: if (w[2] != 32) goto unsupported; m->types[ID(1)].kind = TK_FLOAT; break;
            case 23: m->types[ID(1)].kind = TK_VECTOR; m->types[ID(1)].elem = ID(2); m->types[ID(1)].count = (uint8_t)(w[3] > 4 ? 4 : w[3]); break;
            case 28: m->types[ID(1)].kind = TK_ARRAY; m->types[ID(1)].elem = ID(2); m->types[ID(1)].length = m->vals[ID(3)].c[0]; break;
            case 30: m->types[ID(1)].kind = TK_STRUCT; m->types[ID(1)].nmembers = (uint32_t)(len - 2); m->types[ID(1)].members = &w[2]; break;
            case 32: m->types[ID(1)].kind = TK_POINTER; m->types[ID(1)].storage = w[2]; m->types[ID(1)].elem = ID(3); break;
            case 33: m->types[ID(1)].kind = TK_FUNCTION; break;
            case 25: case 26: case 27: m->types[ID(1)].kind = TK_IMAGE; break;   /* Image, Sampler, SampledImage: opaque handles */
            case 41: m->vals[ID(2)].c[0] = 1; break;                         /* ConstantTrue */
            case 42: m->vals[ID(2)].c[0] = 0; break;                         /* ConstantFalse */
            case 43: m->vals[ID(2)].c[0] = w[3]; break;                      /* Constant (32-bit) */
            case 44:                                                         /* ConstantComposite: vectors only */
                if (ty(m, ID(1))->kind != TK_VECTOR) goto unsupported;
                for (uint32_t k = 0; k + 3 < len && k < 4; k++) m->vals[ID(2)].c[k] = m->vals[ID(3 + k)].c[0];
                break;
            case 46: break;                                                  /* ConstantNull: zero */
            case 11: case 14: case 16: case 3: case 4: case 7: break;       /* ExtInstImport, MemoryModel, ExecutionMode, Source... */
            case 54:                                                         /* Function */
                in_function = true;
                m->func_ins[ID(2)] = m->nins;
                break;
            case 56: in_function = false; break;                             /* FunctionEnd */
            case 59: {                                                       /* Variable: a fixed place for it */
                uint32_t sc = w[3], id = ID(2), ptype = ID(1), size = type_size(m, ty(m, ptype)->elem, 0);
                if (m->nvars >= SPV_MAX_VARS) goto unsupported;
                spv_var *v = &m->vars[m->nvars++];
                v->id = id; v->storage = sc; v->type = ptype;
                if (sc == SC_PUSH_CONSTANT) { v->offset = 0; m->vals[id].c[0] = REGION_PUSH; m->vals[id].c[1] = 0; }
                else if (sc == SC_UNIFORM_CONSTANT) {                         /* an image: named by its descriptor set and binding */
                    if (ty(m, ty(m, ptype)->elem)->kind != TK_IMAGE) goto unsupported;
                    m->vals[id].c[0] = REGION_DESCRIPTOR; m->vals[id].c[1] = (uint32_t)m->dset[id]; m->vals[id].c[2] = (uint32_t)m->dbinding[id];
                }
                else {
                    v->offset = (m->scratch_size + 15u) & ~15u;
                    m->scratch_size = v->offset + size;
                    m->vals[id].c[0] = REGION_SCRATCH; m->vals[id].c[1] = v->offset;
                }
                if (in_function) { m->ins[m->nins].op = op; m->ins[m->nins].len = len; m->ins[m->nins].w = w; m->nins++; }
                break;
            }
            default:
                if (!in_function) break;                                      /* other global declarations do not matter here */
                if (!op_supported(op)) {
                unsupported:
                    if (why) snprintf(why, why_len, "unsupported instruction %u", (unsigned)op);
                    lzspv_free(m);
                    return NULL;
                }
                if (op == 248) m->label_ins[ID(1)] = m->nins;
                m->ins[m->nins].op = op; m->ins[m->nins].len = len; m->ins[m->nins].w = w;
                m->nins++;
                break;
        }
        #undef ID
        p += len;
    }
    m->scratch = (uint8_t *)spv_alloc(m->scratch_size + 16u);
    if (!m->scratch) { lzspv_free(m); return NULL; }
    return m;
}

bool lzspv_has_entry(const lzspv_module *m, const char *name, uint32_t model) {
    for (uint32_t i = 0; m && i < m->nentry; i++) if (m->entry[i].model == model && !strcmp(m->entry[i].name, name)) return true;
    return false;
}

/* Bytes at a pointer: the scratch area or the push constants, bounds-checked. */
static uint8_t *spv_mem(lzspv_module *m, const lzspv_io *io, const spv_val *ptr, uint32_t size, bool write) {
    uint32_t off = ptr->c[1];
    if (ptr->c[0] == REGION_PUSH) {
        if (write || !io->push || off + size > io->push_size) return NULL;
        return (uint8_t *)(uintptr_t)(io->push + off);
    }
    if (off + size > m->scratch_size) return NULL;
    return m->scratch + off;
}

static bool spv_cmp_int(uint16_t op, uint32_t a, uint32_t b) {
    switch (op) {
        case 170: return a == b;
        case 171: return a != b;
        case 172: return a > b;
        case 173: return (int32_t)a > (int32_t)b;
        case 174: return a >= b;
        case 175: return (int32_t)a >= (int32_t)b;
        case 176: return a < b;
        case 177: return (int32_t)a < (int32_t)b;
        case 178: return a <= b;
        case 179: return (int32_t)a <= (int32_t)b;
        default:  return false;
    }
}

static bool spv_cmp_float(uint16_t op, float a, float b) {
    switch (op) {
        case 180: return a == b;
        case 182: return a != b && a == a && b == b;
        case 184: return a < b;
        case 186: return a > b;
        case 188: return a <= b;
        case 190: return a >= b;
        default:  return false;
    }
}

static uint32_t spv_binop(uint16_t op, uint32_t a, uint32_t b, bool *ok) {
    switch (op) {
        case 128: return a + b;
        case 129: return u_of(f_of(a) + f_of(b));
        case 130: return a - b;
        case 131: return u_of(f_of(a) - f_of(b));
        case 132: return a * b;
        case 133: return u_of(f_of(a) * f_of(b));
        case 134: if (!b) { *ok = false; return 0; } return a / b;
        case 135: if (!b || ((int32_t)a == INT32_MIN && (int32_t)b == -1)) { *ok = false; return 0; } return (uint32_t)((int32_t)a / (int32_t)b);
        case 136: return u_of(f_of(a) / f_of(b));
        case 137: if (!b) { *ok = false; return 0; } return a % b;
        case 138: if (!b || ((int32_t)a == INT32_MIN && (int32_t)b == -1)) { *ok = false; return 0; } return (uint32_t)((int32_t)a % (int32_t)b);
        case 139: {                                                          /* SMod: the sign follows the divisor */
            if (!b || ((int32_t)a == INT32_MIN && (int32_t)b == -1)) { *ok = false; return 0; }
            int32_t r = (int32_t)a % (int32_t)b;
            if (r != 0 && ((r < 0) != ((int32_t)b < 0))) r += (int32_t)b;
            return (uint32_t)r;
        }
        case 194: return a >> (b & 31u);
        case 195: return (uint32_t)((int32_t)a >> (b & 31u));
        case 196: return a << (b & 31u);
        case 197: return a | b;
        case 198: return a ^ b;
        case 199: return a & b;
        case 164: return a == b;
        case 165: return a != b;
        case 166: return (a || b) ? 1u : 0u;
        case 167: return (a && b) ? 1u : 0u;
        default:  *ok = false; return 0;
    }
}

bool lzspv_run(lzspv_module *m, const char *entry, uint32_t model, lzspv_io *io) {
    uint32_t func = 0;
    for (uint32_t i = 0; i < m->nentry; i++) if (m->entry[i].model == model && !strcmp(m->entry[i].name, entry)) func = m->entry[i].func;
    if (!func) return false;
    memset(m->scratch, 0, m->scratch_size);
    io->discarded = false;

    for (uint32_t i = 0; i < m->nvars; i++) {                          /* inputs */
        spv_var *v = &m->vars[i];
        if (v->storage != SC_INPUT) continue;
        int32_t b = m->builtin[v->id];
        if (b == BI_VERTEX_INDEX) memcpy(m->scratch + v->offset, &io->vertex_index, 4);
        else if (b == BI_INSTANCE_INDEX) memcpy(m->scratch + v->offset, &io->instance_index, 4);
        else if (b == BI_FRAG_COORD) memcpy(m->scratch + v->offset, io->frag_coord, 16);
    }

    uint32_t pc = m->func_ins[func], cur = 0, prev = 0;
    for (uint32_t steps = 0; steps < SPV_MAX_STEPS; steps++) {
        if (pc >= m->nins) return false;
        const spv_ins *in = &m->ins[pc];
        const uint32_t *w = in->w;
        uint16_t op = in->op;
        #define V(k) m->vals[w[k] < m->bound ? w[k] : 0u]
        switch (op) {
            case 248: prev = cur; cur = w[1]; pc++; continue;               /* Label */
            case 249: pc = m->label_ins[w[1] < m->bound ? w[1] : 0u]; continue;
            case 250: pc = m->label_ins[(V(1).c[0] ? w[2] : w[3]) < m->bound ? (V(1).c[0] ? w[2] : w[3]) : 0u]; continue;
            case 246: case 247: case 0: case 1: case 5: case 6: case 8: case 317: case 330: case 59: pc++; continue;
            case 253: goto done;                                            /* Return */
            case 252: io->discarded = true; return true;                    /* Kill */
            case 245: {                                                     /* Phi */
                for (uint32_t k = 3; k + 1 < in->len; k += 2) if (w[k + 1] == prev) { V(2) = V(k); break; }
                pc++; continue;
            }
            case 61: {                                                      /* Load */
                if (V(3).c[0] == REGION_DESCRIPTOR) { V(2) = V(3); pc++; continue; }   /* an image handle */
                uint32_t n = ncomp(m, w[1]) * 4u;
                uint8_t *p = spv_mem(m, io, &V(3), n, false);
                if (!p) return false;
                spv_val r = { { 0, 0, 0, 0 } };
                memcpy(r.c, p, n);
                V(2) = r;
                pc++; continue;
            }
            case 62: {                                                      /* Store: as many components as the pointee has */
                uint32_t n = ncomp(m, ty(m, m->rtype[w[1] < m->bound ? w[1] : 0u])->elem) * 4u;
                uint8_t *p = spv_mem(m, io, &V(1), n, true);
                if (!p) return false;
                memcpy(p, V(2).c, n);
                pc++; continue;
            }
            case 65: case 66: {                                             /* AccessChain */
                spv_val r = V(3);
                uint32_t t = ty(m, m->rtype[w[3] < m->bound ? w[3] : 0u])->elem;
                if (!t) return false;
                for (uint32_t k = 4; k < in->len; k++) {
                    uint32_t idx = V(k).c[0];
                    const spv_type *tt = ty(m, t);
                    if (tt->kind == TK_STRUCT) { if (idx >= tt->nmembers) return false; r.c[1] += member_offset(m, t, idx); t = tt->members[idx]; }
                    else if (tt->kind == TK_ARRAY) { uint32_t s = m->stride[t] > 0 ? (uint32_t)m->stride[t] : type_size(m, tt->elem, 0); r.c[1] += idx * s; t = tt->elem; }
                    else if (tt->kind == TK_VECTOR) { r.c[1] += idx * 4u; t = tt->elem; }
                    else return false;
                }
                V(2) = r;
                pc++; continue;
            }
            case 80: {                                                      /* CompositeConstruct: scalars and vectors, in order */
                spv_val r = { { 0, 0, 0, 0 } };
                uint32_t k = 0;
                for (uint32_t i = 3; i < in->len && k < 4; i++) {
                    uint32_t cid = w[i] < m->bound ? w[i] : 0u, cn = ncomp(m, m->rtype[cid]);
                    for (uint32_t c = 0; c < cn && k < 4; c++) r.c[k++] = m->vals[cid].c[c];
                }
                V(2) = r;
                pc++; continue;
            }
            case 100: V(2) = V(3); pc++; continue;                          /* Image: the sampled image's image */
            case 95: {                                                      /* ImageFetch: texel (x, y) of a 2D image, 0 outside it */
                spv_val img = V(3), at = V(4), r = { { 0, 0, 0, 0 } };
                const lzspv_image *im = NULL;
                for (uint32_t i = 0; i < io->image_count; i++)
                    if (io->images[i].set == img.c[1] && io->images[i].binding == img.c[2]) im = &io->images[i];
                if (!im || !im->pixels) return false;
                int32_t x = (int32_t)at.c[0], y = (int32_t)at.c[1];
                if (x >= 0 && y >= 0 && (uint32_t)x < im->width && (uint32_t)y < im->height) {
                    const uint8_t *px = im->pixels + (size_t)y * im->row_pitch + (size_t)x * 4u;
                    uint8_t rgba[4] = { im->bgra ? px[2] : px[0], px[1], im->bgra ? px[0] : px[2], px[3] };
                    for (int k = 0; k < 4; k++) r.c[k] = u_of((float)rgba[k] / 255.0f);
                }
                V(2) = r;
                pc++; continue;
            }
            case 82: {                                                      /* CompositeInsert (vectors) */
                spv_val r = V(4);
                uint32_t idx = in->len > 5 ? w[5] : 0;
                if (idx < 4) r.c[idx] = V(3).c[0];
                V(2) = r;
                pc++; continue;
            }
            case 81: {                                                      /* CompositeExtract (vectors) */
                spv_val r = { { 0, 0, 0, 0 } };
                uint32_t idx = in->len > 4 ? w[4] : 0;
                r.c[0] = idx < 4 ? V(3).c[idx] : 0;
                V(2) = r;
                pc++; continue;
            }
            case 79: {                                                      /* VectorShuffle */
                spv_val a = V(3), b = V(4), r = { { 0, 0, 0, 0 } };
                uint32_t n1 = ncomp(m, m->rtype[w[3] < m->bound ? w[3] : 0u]);
                for (uint32_t k = 5, o = 0; k < in->len && o < 4; k++, o++) {
                    uint32_t sel = w[k];
                    r.c[o] = sel == 0xFFFFFFFFu ? 0 : (sel < n1 ? a.c[sel] : (sel - n1 < 4 ? b.c[sel - n1] : 0));
                }
                V(2) = r;
                pc++; continue;
            }
            default: break;
        }
        /* component-wise operations: result type, result, operands */
        uint32_t n = ncomp(m, w[1]);
        spv_val r = { { 0, 0, 0, 0 } }, a = V(3), b = in->len > 4 ? V(4) : a;
        bool ok = true;
        for (uint32_t k = 0; k < n; k++) {
            uint32_t x = a.c[k], y = b.c[k];
            switch (op) {
                case 124: r.c[k] = x; break;                                /* Bitcast */
                case 142: r.c[k] = u_of(f_of(x) * f_of(b.c[0])); break;     /* VectorTimesScalar */
                case 109: r.c[k] = (uint32_t)(int64_t)f_of(x); break;      /* ConvertFToU */
                case 110: r.c[k] = (uint32_t)(int32_t)f_of(x); break;      /* ConvertFToS */
                case 111: r.c[k] = u_of((float)(int32_t)x); break;
                case 112: r.c[k] = u_of((float)x); break;
                case 126: r.c[k] = (uint32_t)(-(int32_t)x); break;
                case 127: r.c[k] = u_of(-f_of(x)); break;
                case 168: r.c[k] = x ? 0u : 1u; break;                      /* LogicalNot */
                case 200: r.c[k] = ~x; break;
                case 169: r.c[k] = a.c[ncomp(m, m->rtype[w[3] < m->bound ? w[3] : 0u]) > 1 ? k : 0] ? V(4).c[k] : V(5).c[k]; break;   /* Select */
                case 170: case 171: case 172: case 173: case 174: case 175: case 176: case 177: case 178: case 179:
                    r.c[k] = spv_cmp_int(op, x, y) ? 1u : 0u; break;
                case 180: case 182: case 184: case 186: case 188: case 190:
                    r.c[k] = spv_cmp_float(op, f_of(x), f_of(y)) ? 1u : 0u; break;
                default: r.c[k] = spv_binop(op, x, y, &ok); break;
            }
        }
        if (!ok) return false;
        V(2) = r;
        pc++;
        #undef V
    }
    return false;                                                       /* ran too long */

done:
    for (uint32_t i = 0; i < m->nvars; i++) {                          /* outputs */
        spv_var *v = &m->vars[i];
        if (v->storage != SC_OUTPUT) continue;
        uint32_t pointee = ty(m, v->type)->elem;
        if (m->builtin[v->id] == BI_POSITION) memcpy(io->position, m->scratch + v->offset, 16);
        else if (ty(m, pointee)->kind == TK_STRUCT) {
            for (uint32_t k = 0; k < ty(m, pointee)->nmembers; k++) {
                int d = mdec_find(m, pointee, k);
                if (d >= 0 && m->mdec[d].builtin == BI_POSITION) memcpy(io->position, m->scratch + v->offset + member_offset(m, pointee, k), 16);
            }
        } else if (m->location[v->id] == 0) memcpy(io->color, m->scratch + v->offset, 16);
    }
    return true;
}
