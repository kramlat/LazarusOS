/*
 * aml.c - the ACPI Machine Language interpreter (see aml.h)
 *
 * The tables are executed in place: loading a table runs its top-level term list (Scope, Device, Name, OperationRegion... create
 * namespace objects; Method only records where its body is), and evaluating a method runs that body. There is no separate parse tree.
 *
 * Memory: the namespace and the values of named objects come from the Memory Manager and live for good. Everything a single evaluation
 * makes (temporaries, results, names a method creates while it runs) comes from an arena that aml_begin() empties. A value stored into
 * a permanent named object is copied out of the arena first.
 *
 * Robustness rules, because this runs firmware code the kernel did not write: every read is bounds-checked against the code being run;
 * a failure stops only the method (or, while loading, only the Scope/Device body) it happened in; loops and nesting are capped.
 */
#include "aml.h"
#include "pci.h"
#include "MemoryMgr/MemoryManager.h"
#include "System71StdLib.h"
#include "Platform/include/io.h"
#include "Platform/x86_64/mmio.h"
#include "rom/rom_main.h"
#include "Platform/include/boot.h"
#include <stdio.h>
#include <string.h>

#define AML_MAX_SEGS   16
#define AML_MAX_DEPTH  48           /* nested method calls */
#define AML_MAX_LOOP   1000000u     /* While iterations before the method is given up on */

enum { FLOW_NORMAL, FLOW_RETURN, FLOW_BREAK, FLOW_CONTINUE, FLOW_ERROR };
enum { REF_NODE, REF_ELEM, REF_BYTE, REF_NAME };   /* REF_NAME: a name in a package, resolved when it is used */
enum { FLD_PLAIN, FLD_INDEX, FLD_BANK };

typedef aml_obj *(*aml_native_fn)(aml_obj *const args[], int argc);

struct aml_obj {
    uint8_t type;
    union {
        uint64_t i;
        struct { char *p; uint32_t len; } s;
        struct { uint8_t *p; uint32_t len; } b;
        struct { aml_obj **e; uint32_t n; } pkg;
        struct { const uint8_t *code; uint32_t len; uint8_t argc; aml_native_fn native; } m;
        struct { uint8_t space; uint64_t base, len; } r;
        struct { uint8_t kind, flags; uint32_t bitoff, bits; aml_node *region, *index, *data, *bank; uint64_t bankval; } f;
        struct { aml_obj *buf; uint32_t bitoff, bits; } bf;
        struct { uint8_t kind; aml_node *node; aml_obj *obj; uint32_t idx; struct aml_name_s *name; } ref;
    } u;
};

struct aml_node {
    char seg[4];
    aml_node *parent, *child, *next;
    aml_obj *obj;
    aml_node *tnext;                /* the list of names a running method created (removed when it returns) */
    bool temp;
};

typedef struct {
    const uint8_t *p, *end;
    aml_node *scope;
    aml_obj *args[7], *locals[8];
    aml_obj *ret;
    int flow;
    aml_node *temps;
    bool loading;
} aml_ctx;

typedef struct aml_name_s { uint8_t root, up, n; char seg[AML_MAX_SEGS][4]; } aml_name;

typedef struct { uint8_t kind, idx; aml_node *node; aml_obj *ref; } aml_target;
enum { TG_NONE, TG_LOCAL, TG_ARG, TG_NODE, TG_DEBUG, TG_REF };

static aml_node *g_root;
static bool g_int64 = true;
static uint64_t g_ones = ~0ull;
static int g_depth;
static bool g_failed_logged;
static aml_obj g_debug_obj = { .type = AML_DEBUG };
static aml_notify_fn g_notify;

/* ---- memory ---------------------------------------------------------------------------------------------------------------------- */

typedef struct arena_chunk { struct arena_chunk *next; size_t used, cap; } arena_chunk;
static arena_chunk *g_arena;

static void *perm_alloc(size_t n) { return (void *)NewPtrClear((Size)(n ? n : 1)); }

static void *arena_alloc(size_t n) {
    n = (n + 15u) & ~(size_t)15u;
    if (!g_arena || g_arena->used + n > g_arena->cap) {
        size_t cap = n > 60000u ? n : 60000u;
        arena_chunk *c = (arena_chunk *)perm_alloc(sizeof(arena_chunk) + cap);
        if (!c) return NULL;
        c->cap = cap;
        c->next = g_arena;
        g_arena = c;
    }
    uint8_t *p = (uint8_t *)(g_arena + 1) + g_arena->used;
    g_arena->used += n;
    memset(p, 0, n);
    return p;
}

static void arena_reset(void) {
    while (g_arena) { arena_chunk *n = g_arena->next; DisposePtr((Ptr)g_arena); g_arena = n; }
}

static void *xalloc(size_t n, bool perm) { return perm ? perm_alloc(n) : arena_alloc(n); }

static aml_obj *mk(uint8_t type, bool perm) {
    aml_obj *o = (aml_obj *)xalloc(sizeof *o, perm);
    if (o) o->type = type;
    return o;
}

static aml_obj *mk_int(uint64_t v) { aml_obj *o = mk(AML_INTEGER, false); if (o) o->u.i = v & g_ones; return o; }

static aml_obj *mk_str(const char *s, uint32_t len, bool perm) {
    aml_obj *o = mk(AML_STRING, perm);
    if (!o) return NULL;
    o->u.s.p = (char *)xalloc(len + 1u, perm);
    if (!o->u.s.p) return NULL;
    if (s && len) memcpy(o->u.s.p, s, len);
    o->u.s.len = len;
    return o;
}

static aml_obj *mk_buf(const uint8_t *b, uint32_t len, bool perm) {
    aml_obj *o = mk(AML_BUFFER, perm);
    if (!o) return NULL;
    o->u.b.p = (uint8_t *)xalloc(len ? len : 1u, perm);
    if (!o->u.b.p) return NULL;
    if (b && len) memcpy(o->u.b.p, b, len);
    o->u.b.len = len;
    return o;
}

static aml_obj *mk_pkg(uint32_t n, bool perm) {
    aml_obj *o = mk(AML_PACKAGE, perm);
    if (!o) return NULL;
    o->u.pkg.e = (aml_obj **)xalloc((n ? n : 1u) * sizeof(aml_obj *), perm);
    if (!o->u.pkg.e) return NULL;
    o->u.pkg.n = n;
    return o;
}

/* A copy of a data object (deep for strings, buffers and packages); named-object descriptors are shared, not copied. */
static aml_obj *dup(const aml_obj *o, bool perm) {
    if (!o) return mk(AML_UNINIT, perm);
    switch (o->type) {
        case AML_INTEGER: { aml_obj *n = mk(AML_INTEGER, perm); if (n) n->u.i = o->u.i; return n; }
        case AML_STRING:  return mk_str(o->u.s.p, o->u.s.len, perm);
        case AML_BUFFER:  return mk_buf(o->u.b.p, o->u.b.len, perm);
        case AML_PACKAGE: {
            aml_obj *n = mk_pkg(o->u.pkg.n, perm);
            if (!n) return NULL;
            for (uint32_t i = 0; i < o->u.pkg.n; i++) n->u.pkg.e[i] = o->u.pkg.e[i] ? dup(o->u.pkg.e[i], perm) : NULL;
            return n;
        }
        case AML_REFERENCE: { aml_obj *n = mk(AML_REFERENCE, perm); if (n) n->u = o->u; return n; }
        case AML_UNINIT:  return mk(AML_UNINIT, perm);
        default:          return (aml_obj *)(uintptr_t)o;               /* methods, regions, fields, devices: one object, many names */
    }
}

/* ---- errors and logging ---------------------------------------------------------------------------------------------------------- */

static void aml_log(const char *s) { serial_puts(s); }                  /* serial_printf drops [ACPI] */

static void node_path(aml_node *n, char *buf, size_t len);

static void fail(aml_ctx *c, const char *why) {
    if (c->flow == FLOW_ERROR) return;
    c->flow = FLOW_ERROR;
    if (g_failed_logged) return;                                        /* the first failure says the most; later ones repeat it */
    g_failed_logged = true;
    char path[64], line[160];
    node_path(c->scope, path, sizeof path);
    snprintf(line, sizeof line, "[ACPI] AML: %s (in %s, at byte 0x%02x)\n", why, path, (c->p < c->end) ? *c->p : 0u);
    aml_log(line);
}

/* ---- reading the byte code ------------------------------------------------------------------------------------------------------- */

static uint8_t rd8(aml_ctx *c) {
    if (c->p >= c->end) { fail(c, "code ends in the middle of a term"); return 0; }
    return *c->p++;
}
static uint8_t peek8(const aml_ctx *c) { return c->p < c->end ? *c->p : 0; }
static uint16_t rd16(aml_ctx *c) { uint16_t v = rd8(c); return (uint16_t)(v | (uint16_t)(rd8(c) << 8)); }
static uint32_t rd32(aml_ctx *c) { uint32_t v = rd16(c); return v | ((uint32_t)rd16(c) << 16); }
static uint64_t rd64(aml_ctx *c) { uint64_t v = rd32(c); return v | ((uint64_t)rd32(c) << 32); }

static uint32_t rd_pkglen_value(aml_ctx *c) {
    uint8_t lead = rd8(c);
    uint32_t n = lead >> 6, len;
    if (n == 0) return lead & 0x3Fu;
    len = lead & 0x0Fu;
    for (uint32_t i = 0; i < n; i++) len |= (uint32_t)rd8(c) << (4u + 8u * i);
    return len;
}

/* A PkgLength counts its own bytes: the end of the package it opens. */
static const uint8_t *rd_pkgend(aml_ctx *c) {
    const uint8_t *start = c->p;
    uint32_t len = rd_pkglen_value(c);
    const uint8_t *e = start + len;
    if (c->flow == FLOW_ERROR || e > c->end || e < c->p) { fail(c, "package length runs past the code"); return c->p; }
    return e;
}

static bool is_lead(uint8_t b) { return b == '_' || (b >= 'A' && b <= 'Z'); }
static bool is_name_start(uint8_t b) { return is_lead(b) || b == '\\' || b == '^' || b == 0x2E || b == 0x2F; }

static void rd_seg(aml_ctx *c, char seg[4]) { for (int i = 0; i < 4; i++) seg[i] = (char)rd8(c); }

static bool rd_name(aml_ctx *c, aml_name *nm) {
    memset(nm, 0, sizeof *nm);
    if (peek8(c) == '\\') { nm->root = 1; c->p++; }
    else while (peek8(c) == '^') { nm->up++; c->p++; }
    uint8_t b = peek8(c);
    if (b == 0x00) { c->p++; return true; }
    if (b == 0x2E) { c->p++; nm->n = 2; }
    else if (b == 0x2F) { c->p++; nm->n = rd8(c); if (nm->n > AML_MAX_SEGS) { fail(c, "name with too many segments"); return false; } }
    else if (is_lead(b)) nm->n = 1;
    else { fail(c, "bad name"); return false; }
    for (uint8_t i = 0; i < nm->n; i++) rd_seg(c, nm->seg[i]);
    return c->flow != FLOW_ERROR;
}

/* ---- the namespace --------------------------------------------------------------------------------------------------------------- */

static aml_node *ns_child(aml_node *n, const char seg[4]) {
    for (aml_node *k = n ? n->child : NULL; k; k = k->next) if (!memcmp(k->seg, seg, 4)) return k;
    return NULL;
}

static aml_node *ns_add(aml_ctx *c, aml_node *parent, const char seg[4], aml_obj *obj) {
    aml_node *k = ns_child(parent, seg);
    if (k) { if (obj) k->obj = obj; return k; }                        /* defined twice: the later definition wins */
    bool temp = c && !c->loading;
    k = (aml_node *)xalloc(sizeof *k, !temp);
    if (!k) return NULL;
    memcpy(k->seg, seg, 4);
    k->parent = parent;
    k->obj = obj;
    k->temp = temp;
    k->next = parent->child;
    parent->child = k;
    if (temp) { k->tnext = c->temps; c->temps = k; }
    return k;
}

static void ns_unlink(aml_node *k) {
    aml_node **pp = &k->parent->child;
    while (*pp && *pp != k) pp = &(*pp)->next;
    if (*pp) *pp = k->next;
}

static aml_node *ns_lookup(aml_node *scope, const aml_name *nm) {
    aml_node *s = nm->root ? g_root : scope;
    for (uint8_t i = 0; i < nm->up && s; i++) s = s->parent;
    if (!s) return NULL;
    if (nm->n == 0) return s;
    if (!nm->root && nm->up == 0 && nm->n == 1) {                       /* a single segment is searched for upward, scope by scope */
        for (aml_node *t = s; t; t = t->parent) { aml_node *k = ns_child(t, nm->seg[0]); if (k) return k; }
        return NULL;
    }
    for (uint8_t i = 0; i < nm->n && s; i++) s = ns_child(s, nm->seg[i]);
    return s;
}

/* The parent a definition of `nm` goes in, and its last segment. */
static aml_node *ns_parent_for(aml_node *scope, const aml_name *nm, const char **last) {
    if (nm->n == 0) return NULL;
    aml_name p = *nm;
    p.n--;
    *last = nm->seg[nm->n - 1];
    aml_node *s = nm->root ? g_root : scope;
    for (uint8_t i = 0; i < p.up && s; i++) s = s->parent;
    for (uint8_t i = 0; i < p.n && s; i++) s = ns_child(s, p.seg[i]);
    return s;
}

static aml_node *ns_define(aml_ctx *c, const aml_name *nm, aml_obj *obj) {
    const char *last = NULL;
    aml_node *parent = ns_parent_for(c->scope, nm, &last);
    if (!parent || !last) { fail(c, "definition in a scope that does not exist"); return NULL; }
    return ns_add(c, parent, last, obj);
}

static void node_path(aml_node *n, char *buf, size_t len) {
    if (!len) return;
    aml_node *chain[32];
    int depth = 0;
    for (aml_node *t = n; t && t != g_root && depth < 32; t = t->parent) chain[depth++] = t;
    size_t pos = 0;
    buf[pos++ < len - 1 ? pos - 1 : len - 1] = '\\';
    for (int i = depth - 1; i >= 0 && pos + 5 < len; i--) {
        for (int k = 0; k < 4; k++) buf[pos++] = chain[i]->seg[k];
        if (i) buf[pos++] = '.';
    }
    buf[pos < len ? pos : len - 1] = 0;
}

/* ---- conversions ----------------------------------------------------------------------------------------------------------------- */

static aml_obj *read_node(aml_ctx *c, aml_node *n);
static aml_obj *deref(aml_ctx *c, aml_obj *o);

static uint64_t hexval(const char *s, uint32_t len) {
    uint64_t v = 0;
    uint32_t i = 0;
    if (len >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) i = 2;
    for (; i < len; i++) {
        char ch = s[i];
        int d = (ch >= '0' && ch <= '9') ? ch - '0' : (ch >= 'a' && ch <= 'f') ? ch - 'a' + 10 : (ch >= 'A' && ch <= 'F') ? ch - 'A' + 10 : -1;
        if (d < 0) break;
        v = (v << 4) | (uint64_t)d;
    }
    return v;
}

static uint64_t to_int(aml_ctx *c, aml_obj *o) {
    o = deref(c, o);
    if (!o) return 0;
    switch (o->type) {
        case AML_INTEGER: return o->u.i & g_ones;
        case AML_STRING:  return hexval(o->u.s.p, o->u.s.len) & g_ones;
        case AML_BUFFER: {
            uint64_t v = 0;
            uint32_t n = o->u.b.len < (g_int64 ? 8u : 4u) ? o->u.b.len : (g_int64 ? 8u : 4u);
            for (uint32_t i = 0; i < n; i++) v |= (uint64_t)o->u.b.p[i] << (8u * i);
            return v;
        }
        default: return 0;
    }
}

static aml_obj *to_buf(aml_ctx *c, aml_obj *o) {
    o = deref(c, o);
    if (!o) return mk_buf(NULL, 0, false);
    if (o->type == AML_BUFFER) return o;
    if (o->type == AML_STRING) return mk_buf((const uint8_t *)o->u.s.p, o->u.s.len ? o->u.s.len + 1u : 0u, false);
    uint8_t b[8];
    uint64_t v = to_int(c, o);
    for (int i = 0; i < 8; i++) b[i] = (uint8_t)(v >> (8 * i));
    return mk_buf(b, g_int64 ? 8u : 4u, false);
}

static aml_obj *to_str(aml_ctx *c, aml_obj *o, bool hex_ints) {
    o = deref(c, o);
    if (!o) return mk_str("", 0, false);
    if (o->type == AML_STRING) return o;
    char tmp[512];
    int n = 0;
    if (o->type == AML_BUFFER) {
        for (uint32_t i = 0; i < o->u.b.len && n + 6 < (int)sizeof tmp; i++)
            n += snprintf(tmp + n, sizeof tmp - (size_t)n, i ? ",0x%02X" : "0x%02X", o->u.b.p[i]);
    } else {
        n = snprintf(tmp, sizeof tmp, hex_ints ? "%llX" : "%llu", (unsigned long long)to_int(c, o));
    }
    return mk_str(tmp, (uint32_t)(n < 0 ? 0 : n), false);
}

/* ---- regions and fields ---------------------------------------------------------------------------------------------------------- */

static uint64_t eval_child_int(aml_node *dev, const char *seg, uint64_t dflt);

static bool is_root_bridge(aml_node *n) {
    static const char *const ids[] = { "PNP0A03", "PNP0A08" };
    for (int pass = 0; pass < 2; pass++) {
        aml_node *h = ns_child(n, pass ? "_CID" : "_HID");
        if (!h || !h->obj) continue;
        if (h->obj->type == AML_INTEGER && (h->obj->u.i == 0x030AD041u || h->obj->u.i == 0x080AD041u)) return true;
        if (h->obj->type == AML_STRING)
            for (int i = 0; i < 2; i++) if (!strcmp(h->obj->u.s.p, ids[i])) return true;
    }
    return false;
}

/* The PCI bus a device in the namespace sits on: a root bridge's _BBN, or the secondary bus of the bridge above it. */
static int aml_pci_bus(aml_node *dev, int depth) {
    if (!dev || depth > 16) return 0;
    if (is_root_bridge(dev)) return (int)eval_child_int(dev, "_BBN", 0);
    aml_node *up = dev->parent;
    if (!up || up == g_root) return 0;
    if (is_root_bridge(up)) return (int)eval_child_int(up, "_BBN", 0);
    int pbus = aml_pci_bus(up, depth + 1);
    uint64_t adr = eval_child_int(up, "_ADR", 0);
    return (int)((pci_read_config_dword((uint8_t)pbus, (uint8_t)(adr >> 16), (uint8_t)(adr & 7u), 0x18) >> 8) & 0xFFu);
}

static uint64_t region_rw(aml_node *rnode, uint64_t off, uint32_t width, bool write, uint64_t v) {
    aml_obj *r = rnode ? rnode->obj : NULL;
    if (!r || r->type != AML_REGION) return 0;
    uint64_t a = r->u.r.base + off;
    switch (r->u.r.space) {
        case 0: {                                                        /* SystemMemory */
            void *p = Mmio_Map(a, width);
            if (!p) return 0;
            if (width == 1) { volatile uint8_t *q = (volatile uint8_t *)p; if (write) *q = (uint8_t)v; else return *q; }
            else if (width == 2) { volatile uint16_t *q = (volatile uint16_t *)p; if (write) *q = (uint16_t)v; else return *q; }
            else if (width == 4) { volatile uint32_t *q = (volatile uint32_t *)p; if (write) *q = (uint32_t)v; else return *q; }
            else { volatile uint64_t *q = (volatile uint64_t *)p; if (write) *q = v; else return *q; }
            return 0;
        }
        case 1: {                                                        /* SystemIO */
            uint16_t port = (uint16_t)a;
            if (width == 1) { if (write) hal_outb(port, (uint8_t)v); else return hal_inb(port); }
            else if (width == 2) { if (write) hal_outw(port, (uint16_t)v); else return hal_inw(port); }
            else { if (write) hal_outl(port, (uint32_t)v); else return hal_inl(port); }
            return 0;
        }
        case 2: {                                                        /* PCI_Config of the device the region belongs to */
            aml_node *dev = rnode->parent;
            uint64_t adr = eval_child_int(dev, "_ADR", 0);
            uint8_t bus = (uint8_t)aml_pci_bus(dev, 0), slot = (uint8_t)(adr >> 16), fn = (uint8_t)(adr & 7u);
            uint8_t reg = (uint8_t)(a & 0xFCu);
            uint32_t sh = (uint32_t)(a & 3u) * 8u, mask = width >= 4 ? 0xFFFFFFFFu : ((1u << (width * 8u)) - 1u);
            uint32_t d = pci_read_config_dword(bus, slot, fn, reg);
            if (!write) return (d >> sh) & mask;
            d = (d & ~(mask << sh)) | (((uint32_t)v & mask) << sh);
            pci_write_config_dword(bus, slot, fn, reg, d);
            return 0;
        }
        default:
            return 0;                                                    /* embedded controller, SMBus, ...: deferred */
    }
}

static uint32_t access_width(uint8_t flags) {
    switch (flags & 0x0Fu) {
        case 2: return 2;
        case 3: return 4;
        case 4: return 8;
        default: return 1;
    }
}

static void store_node(aml_ctx *c, aml_node *n, aml_obj *v);

/* One access unit of a field: from its region, through an index/data pair, or after selecting a bank. */
static uint64_t unit_rw(aml_ctx *c, aml_obj *f, uint64_t byteoff, uint32_t width, bool write, uint64_t v) {
    if (f->u.f.kind == FLD_INDEX) {
        store_node(c, f->u.f.index, mk_int(byteoff));
        if (!write) return to_int(c, read_node(c, f->u.f.data));
        store_node(c, f->u.f.data, mk_int(v));
        return 0;
    }
    if (f->u.f.kind == FLD_BANK) store_node(c, f->u.f.bank, mk_int(f->u.f.bankval));
    return region_rw(f->u.f.region, byteoff, width, write, v);
}

static aml_obj *field_read(aml_ctx *c, aml_obj *f) {
    uint32_t w = access_width(f->u.f.flags), wb = w * 8u, nbytes = (f->u.f.bits + 7u) / 8u;
    uint8_t out[256];
    if (nbytes > sizeof out) nbytes = sizeof out;
    memset(out, 0, sizeof out);
    for (uint32_t bit = 0; bit < f->u.f.bits && bit < nbytes * 8u; ) {
        uint32_t abs = f->u.f.bitoff + bit, unit = abs / wb, ub = abs % wb;
        uint32_t take = wb - ub;
        if (take > f->u.f.bits - bit) take = f->u.f.bits - bit;
        uint64_t u = unit_rw(c, f, (uint64_t)unit * w, w, false, 0) >> ub;
        for (uint32_t k = 0; k < take; k++) if ((u >> k) & 1u) out[(bit + k) / 8u] |= (uint8_t)(1u << ((bit + k) % 8u));
        bit += take;
    }
    if (f->u.f.bits <= (g_int64 ? 64u : 32u)) {
        uint64_t v = 0;
        for (uint32_t i = 0; i < 8 && i < nbytes; i++) v |= (uint64_t)out[i] << (8u * i);
        return mk_int(v);
    }
    return mk_buf(out, nbytes, false);
}

static void field_write(aml_ctx *c, aml_obj *f, aml_obj *val) {
    uint32_t w = access_width(f->u.f.flags), wb = w * 8u, rule = (f->u.f.flags >> 5) & 3u;
    aml_obj *b = to_buf(c, val);
    for (uint32_t bit = 0; bit < f->u.f.bits; ) {
        uint32_t abs = f->u.f.bitoff + bit, unit = abs / wb, ub = abs % wb;
        uint32_t take = wb - ub;
        if (take > f->u.f.bits - bit) take = f->u.f.bits - bit;
        uint64_t mask = (take >= 64 ? ~0ull : ((1ull << take) - 1ull)) << ub, bits = 0;
        for (uint32_t k = 0; k < take; k++) {
            uint32_t sb = bit + k;
            if (sb / 8u < b->u.b.len && ((b->u.b.p[sb / 8u] >> (sb % 8u)) & 1u)) bits |= 1ull << (ub + k);
        }
        uint64_t old = rule == 0 ? unit_rw(c, f, (uint64_t)unit * w, w, false, 0) : (rule == 1 ? ~0ull : 0ull);
        unit_rw(c, f, (uint64_t)unit * w, w, true, (old & ~mask) | bits);
        bit += take;
    }
}

static aml_obj *buffield_read(aml_obj *f) {
    aml_obj *b = f->u.bf.buf;
    uint64_t v = 0;
    for (uint32_t k = 0; k < f->u.bf.bits && k < 64; k++) {
        uint32_t sb = f->u.bf.bitoff + k;
        if (b && sb / 8u < b->u.b.len && ((b->u.b.p[sb / 8u] >> (sb % 8u)) & 1u)) v |= 1ull << k;
    }
    if (f->u.bf.bits > 64 && b) {
        uint32_t nbytes = (f->u.bf.bits + 7u) / 8u, off = f->u.bf.bitoff / 8u;
        if (off + nbytes <= b->u.b.len) return mk_buf(b->u.b.p + off, nbytes, false);
    }
    return mk_int(v);
}

static void buffield_write(aml_ctx *c, aml_obj *f, aml_obj *val) {
    aml_obj *b = f->u.bf.buf, *src = to_buf(c, val);
    if (!b) return;
    for (uint32_t k = 0; k < f->u.bf.bits; k++) {
        uint32_t db = f->u.bf.bitoff + k;
        if (db / 8u >= b->u.b.len) break;
        bool on = k / 8u < src->u.b.len && ((src->u.b.p[k / 8u] >> (k % 8u)) & 1u);
        if (on) b->u.b.p[db / 8u] |= (uint8_t)(1u << (db % 8u)); else b->u.b.p[db / 8u] &= (uint8_t)~(1u << (db % 8u));
    }
}

/* ---- evaluation ------------------------------------------------------------------------------------------------------------------ */

static aml_obj *eval(aml_ctx *c);
static void exec_list(aml_ctx *c, const uint8_t *end);
static aml_obj *invoke(aml_ctx *caller, aml_node *m, aml_obj *const args[], int argc);

static aml_obj *read_node(aml_ctx *c, aml_node *n) {
    aml_obj *o = n ? n->obj : NULL;
    if (!o) return mk(AML_UNINIT, false);
    switch (o->type) {
        case AML_FIELD:    return field_read(c, o);
        case AML_BUFFIELD: return buffield_read(o);
        case AML_METHOD:   return invoke(c, n, NULL, 0);
        case AML_DEVICE: case AML_PROCESSOR: case AML_THERMAL: case AML_POWER: case AML_MUTEX: case AML_EVENT: case AML_REGION: {
            aml_obj *r = mk(AML_REFERENCE, false);
            if (r) { r->u.ref.kind = REF_NODE; r->u.ref.node = n; }
            return r;
        }
        default:           return o;
    }
}

/* A name kept in a package: looked up (with the usual search rules) from the scope the package was written in. */
static aml_node *ref_target(const aml_obj *o) {
    if (o->u.ref.kind == REF_NODE) return o->u.ref.node;
    if (o->u.ref.kind == REF_NAME && o->u.ref.name) return ns_lookup(o->u.ref.node, o->u.ref.name);
    return NULL;
}

static aml_obj *deref(aml_ctx *c, aml_obj *o) {
    for (int guard = 0; o && o->type == AML_REFERENCE && guard < 8; guard++) {
        if (o->u.ref.kind == REF_NAME) {
            aml_node *n = ref_target(o);
            if (!n) return NULL;
            aml_obj *r = mk(AML_REFERENCE, false);
            if (!r) return NULL;
            r->u.ref.kind = REF_NODE; r->u.ref.node = n;
            o = r;
            continue;
        }
        if (o->u.ref.kind == REF_NODE) {
            aml_obj *v = o->u.ref.node ? o->u.ref.node->obj : NULL;
            if (!v) return NULL;
            if (v->type == AML_FIELD || v->type == AML_BUFFIELD) return read_node(c, o->u.ref.node);
            if (v->type == AML_DEVICE || v->type == AML_PROCESSOR || v->type == AML_THERMAL || v->type == AML_POWER) return o;
            o = v;
        } else if (o->u.ref.kind == REF_ELEM) {
            aml_obj *p = o->u.ref.obj;
            o = (p && o->u.ref.idx < p->u.pkg.n) ? p->u.pkg.e[o->u.ref.idx] : NULL;
        } else {
            aml_obj *b = o->u.ref.obj;
            return mk_int((b && o->u.ref.idx < b->u.b.len) ? b->u.b.p[o->u.ref.idx] : 0);
        }
    }
    return o;
}

/* Storing into a named object: a field or buffer field is written; an integer, string or buffer keeps its type (the value is converted);
 * anything else is replaced. A permanent name gets a permanent copy. */
static void store_node(aml_ctx *c, aml_node *n, aml_obj *v) {
    if (!n) return;
    aml_obj *o = n->obj;
    bool perm = !n->temp;
    v = deref(c, v);
    if (o && o->type == AML_FIELD) { field_write(c, o, v); return; }
    if (o && o->type == AML_BUFFIELD) { buffield_write(c, o, v); return; }
    if (o && o->type == AML_INTEGER && v && v->type != AML_PACKAGE) { o->u.i = to_int(c, v); return; }
    if (o && o->type == AML_BUFFER && v && v->type != AML_PACKAGE) {
        aml_obj *b = to_buf(c, v);
        uint32_t k = b->u.b.len < o->u.b.len ? b->u.b.len : o->u.b.len;
        memset(o->u.b.p, 0, o->u.b.len);
        memcpy(o->u.b.p, b->u.b.p, k);
        return;
    }
    if (o && o->type == AML_STRING && v && v->type != AML_PACKAGE) { n->obj = dup(to_str(c, v, true), perm); return; }
    n->obj = dup(v, perm);
}

static void store_ref(aml_ctx *c, aml_obj *r, aml_obj *v) {
    if (r->u.ref.kind == REF_NODE || r->u.ref.kind == REF_NAME) { store_node(c, ref_target(r), v); return; }
    if (r->u.ref.kind == REF_ELEM) {
        aml_obj *p = r->u.ref.obj;
        if (p && r->u.ref.idx < p->u.pkg.n) p->u.pkg.e[r->u.ref.idx] = dup(deref(c, v), false);
        return;
    }
    aml_obj *b = r->u.ref.obj;
    if (b && r->u.ref.idx < b->u.b.len) b->u.b.p[r->u.ref.idx] = (uint8_t)to_int(c, v);
}

static void rd_target(aml_ctx *c, aml_target *t) {
    memset(t, 0, sizeof *t);
    uint8_t b = peek8(c);
    if (b == 0x00) { c->p++; t->kind = TG_NONE; return; }
    if (b >= 0x60 && b <= 0x67) { c->p++; t->kind = TG_LOCAL; t->idx = (uint8_t)(b - 0x60); return; }
    if (b >= 0x68 && b <= 0x6E) { c->p++; t->kind = TG_ARG; t->idx = (uint8_t)(b - 0x68); return; }
    if (b == 0x5B && c->p + 1 < c->end && c->p[1] == 0x31) { c->p += 2; t->kind = TG_DEBUG; return; }
    if (is_name_start(b)) {
        aml_name nm;
        if (!rd_name(c, &nm)) return;
        aml_node *n = ns_lookup(c->scope, &nm);
        if (!n) { fail(c, "store to a name that does not exist"); return; }
        if (n->obj && n->obj->type == AML_METHOD) {                     /* a method returning a reference */
            aml_obj *args[7] = { 0 };
            int argc = n->obj->u.m.argc;
            for (int i = 0; i < argc && i < 7; i++) args[i] = eval(c);
            aml_obj *r = invoke(c, n, args, argc);
            if (r && r->type == AML_REFERENCE) { t->kind = TG_REF; t->ref = r; }
            return;
        }
        t->kind = TG_NODE; t->node = n;
        return;
    }
    aml_obj *r = eval(c);                                               /* RefOf, DerefOf, Index */
    if (r && r->type == AML_REFERENCE) { t->kind = TG_REF; t->ref = r; }
    else if (c->flow != FLOW_ERROR) fail(c, "target is not a name or reference");
}

static aml_obj *target_read(aml_ctx *c, const aml_target *t) {
    switch (t->kind) {
        case TG_LOCAL: return c->locals[t->idx];
        case TG_ARG:   return c->args[t->idx];
        case TG_NODE:  return read_node(c, t->node);
        case TG_REF:   return deref(c, t->ref);
        default:       return NULL;
    }
}

static void store(aml_ctx *c, const aml_target *t, aml_obj *v) {
    switch (t->kind) {
        case TG_LOCAL: c->locals[t->idx] = (v && v->type == AML_REFERENCE) ? v : dup(deref(c, v), false); break;
        case TG_ARG:
            if (c->args[t->idx] && c->args[t->idx]->type == AML_REFERENCE) store_ref(c, c->args[t->idx], v);
            else c->args[t->idx] = dup(deref(c, v), false);
            break;
        case TG_NODE:  store_node(c, t->node, v); break;
        case TG_REF:   store_ref(c, t->ref, v); break;
        case TG_DEBUG: {
            aml_obj *d = deref(c, v);
            char line[160];
            if (d && d->type == AML_STRING) snprintf(line, sizeof line, "[ACPI] Debug: %s\n", d->u.s.p);
            else snprintf(line, sizeof line, "[ACPI] Debug: 0x%llx\n", (unsigned long long)to_int(c, d));
            aml_log(line);
            break;
        }
        default: break;
    }
}

static int compare(aml_ctx *c, aml_obj *a, aml_obj *b) {
    a = deref(c, a);
    if (a && (a->type == AML_STRING || a->type == AML_BUFFER)) {          /* compared as the first operand's type, byte by byte */
        bool str = a->type == AML_STRING;
        aml_obj *y = str ? to_str(c, b, true) : to_buf(c, b);
        const uint8_t *p = str ? (const uint8_t *)a->u.s.p : a->u.b.p, *q = str ? (const uint8_t *)y->u.s.p : y->u.b.p;
        uint32_t la = str ? a->u.s.len : a->u.b.len, lb = str ? y->u.s.len : y->u.b.len;
        for (uint32_t i = 0; i < la && i < lb; i++) if (p[i] != q[i]) return p[i] < q[i] ? -1 : 1;
        return la == lb ? 0 : (la < lb ? -1 : 1);
    }
    uint64_t x = to_int(c, a), y = to_int(c, b);
    return x == y ? 0 : (x < y ? -1 : 1);
}

static aml_obj *parse_package(aml_ctx *c, bool var) {
    const uint8_t *end = rd_pkgend(c);
    uint32_t n = var ? (uint32_t)to_int(c, eval(c)) : rd8(c);
    if (n > 4096) n = 4096;
    aml_obj *pkg = mk_pkg(n, false);
    if (!pkg) { fail(c, "out of memory"); return NULL; }
    uint32_t i = 0;
    while (c->p < end && c->flow == FLOW_NORMAL) {
        aml_obj *e;
        if (is_name_start(peek8(c))) {                                  /* a name in a package is a reference to that object */
            aml_name nm;
            rd_name(c, &nm);
            aml_node *k = ns_lookup(c->scope, &nm);
            e = mk(AML_REFERENCE, false);
            if (e && k) { e->u.ref.kind = REF_NODE; e->u.ref.node = k; }
            else if (e) {                                               /* defined further on (often later in the table): keep the name */
                e->u.ref.kind = REF_NAME;
                e->u.ref.node = c->scope;
                e->u.ref.name = (aml_name *)perm_alloc(sizeof(aml_name));
                if (e->u.ref.name) *e->u.ref.name = nm;
            }
        } else e = eval(c);
        if (i < n) pkg->u.pkg.e[i] = e;
        i++;
    }
    c->p = end;
    return pkg;
}

static uint64_t bcd_from(uint64_t v) { uint64_t r = 0, m = 1; while (v) { r += (v & 0xFu) * m; m *= 10u; v >>= 4; } return r; }
static uint64_t bcd_to(uint64_t v) { uint64_t r = 0; int s = 0; do { r |= (v % 10u) << s; v /= 10u; s += 4; } while (v && s < 64); return r; }

static bool match_one(aml_ctx *c, uint8_t op, aml_obj *e, aml_obj *val) {
    if (op == 0) return true;                                           /* MTR: always */
    int r = compare(c, e, val);
    switch (op) {
        case 1: return r == 0;   case 2: return r <= 0;  case 3: return r < 0;
        case 4: return r >= 0;   case 5: return r > 0;   default: return false;
    }
}

static aml_obj *binop(aml_ctx *c, uint8_t op) {
    uint64_t a = to_int(c, eval(c)), b = to_int(c, eval(c)), r = 0;
    switch (op) {
        case 0x72: r = a + b; break;
        case 0x74: r = a - b; break;
        case 0x77: r = a * b; break;
        case 0x79: r = b >= 64 ? 0 : a << b; break;
        case 0x7A: r = b >= 64 ? 0 : a >> b; break;
        case 0x7B: r = a & b; break;
        case 0x7C: r = ~(a & b); break;
        case 0x7D: r = a | b; break;
        case 0x7E: r = ~(a | b); break;
        case 0x7F: r = a ^ b; break;
        case 0x85: if (!b) { fail(c, "Mod by zero"); return NULL; } r = a % b; break;
        default: break;
    }
    aml_target t;
    rd_target(c, &t);
    aml_obj *v = mk_int(r);
    store(c, &t, v);
    return v;
}

static aml_obj *concat(aml_ctx *c, aml_obj *a, aml_obj *b) {
    a = deref(c, a);
    if (a && a->type == AML_STRING) {
        aml_obj *y = to_str(c, b, true), *r = mk_str(NULL, a->u.s.len + y->u.s.len, false);
        if (!r) return NULL;
        memcpy(r->u.s.p, a->u.s.p, a->u.s.len);
        memcpy(r->u.s.p + a->u.s.len, y->u.s.p, y->u.s.len);
        return r;
    }
    aml_obj *x = to_buf(c, a), *y = to_buf(c, b), *r = mk_buf(NULL, x->u.b.len + y->u.b.len, false);
    if (!r) return NULL;
    memcpy(r->u.b.p, x->u.b.p, x->u.b.len);
    memcpy(r->u.b.p + x->u.b.len, y->u.b.p, y->u.b.len);
    return r;
}

static aml_obj *ref_to(aml_node *n) {
    aml_obj *r = mk(AML_REFERENCE, false);
    if (r) { r->u.ref.kind = REF_NODE; r->u.ref.node = n; }
    return r;
}

/* A TermArg: data, a name (read or method call), a local or argument, or an expression. */
static aml_obj *eval(aml_ctx *c) {
    if (c->flow != FLOW_NORMAL) return NULL;
    uint8_t op = rd8(c);
    if (c->flow == FLOW_ERROR) return NULL;
    switch (op) {
        case 0x00: return mk_int(0);
        case 0x01: return mk_int(1);
        case 0xFF: return mk_int(g_ones);
        case 0x0A: return mk_int(rd8(c));
        case 0x0B: return mk_int(rd16(c));
        case 0x0C: return mk_int(rd32(c));
        case 0x0E: return mk_int(rd64(c));
        case 0x0D: {
            const uint8_t *s = c->p;
            while (c->p < c->end && *c->p) c->p++;
            uint32_t len = (uint32_t)(c->p - s);
            rd8(c);
            return mk_str((const char *)s, len, false);
        }
        case 0x11: {
            const uint8_t *end = rd_pkgend(c);
            uint32_t size = (uint32_t)to_int(c, eval(c));
            uint32_t init = c->p < end ? (uint32_t)(end - c->p) : 0;
            if (size > 0x100000u) { fail(c, "buffer too large"); return NULL; }
            aml_obj *b = mk_buf(NULL, size > init ? size : init, false);
            if (b && init) memcpy(b->u.b.p, c->p, init);
            if (b && size && size < init) b->u.b.len = size;
            c->p = end;
            return b;
        }
        case 0x12: return parse_package(c, false);
        case 0x13: return parse_package(c, true);
        case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67: {
            aml_obj *v = c->locals[op - 0x60];
            return v ? v : mk(AML_UNINIT, false);
        }
        case 0x68: case 0x69: case 0x6A: case 0x6B: case 0x6C: case 0x6D: case 0x6E: {
            aml_obj *v = c->args[op - 0x68];
            return v ? v : mk(AML_UNINIT, false);
        }
        case 0x70: { aml_obj *v = eval(c); aml_target t; rd_target(c, &t); store(c, &t, v); return v; }
        case 0x71: {                                                    /* RefOf */
            aml_target t;
            rd_target(c, &t);
            if (t.kind == TG_NODE) return ref_to(t.node);
            if (t.kind == TG_REF) return t.ref;
            return target_read(c, &t);
        }
        case 0x72: case 0x74: case 0x77: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: case 0x85:
            return binop(c, op);
        case 0x73: {
            aml_obj *a = eval(c), *b = eval(c), *r = concat(c, a, b);
            aml_target t; rd_target(c, &t); store(c, &t, r); return r;
        }
        case 0x84: {                                                    /* ConcatRes: two resource templates, one end tag */
            aml_obj *a = to_buf(c, eval(c)), *b = to_buf(c, eval(c));
            uint32_t la = a->u.b.len >= 2 ? a->u.b.len - 2 : a->u.b.len, lb = b->u.b.len >= 2 ? b->u.b.len - 2 : b->u.b.len;
            aml_obj *r = mk_buf(NULL, la + lb + 2, false);
            if (r) { memcpy(r->u.b.p, a->u.b.p, la); memcpy(r->u.b.p + la, b->u.b.p, lb); r->u.b.p[la + lb] = 0x79; r->u.b.p[la + lb + 1] = 0; }
            aml_target t; rd_target(c, &t); store(c, &t, r); return r;
        }
        case 0x75: case 0x76: {                                         /* Increment, Decrement */
            aml_target t; rd_target(c, &t);
            aml_obj *v = mk_int(to_int(c, target_read(c, &t)) + (op == 0x75 ? 1u : g_ones));
            store(c, &t, v);
            return v;
        }
        case 0x78: {                                                    /* Divide */
            uint64_t a = to_int(c, eval(c)), b = to_int(c, eval(c));
            if (!b) { fail(c, "Divide by zero"); return NULL; }
            aml_target rem, quo;
            rd_target(c, &rem); rd_target(c, &quo);
            store(c, &rem, mk_int(a % b));
            aml_obj *q = mk_int(a / b);
            store(c, &quo, q);
            return q;
        }
        case 0x80: { aml_obj *v = mk_int(~to_int(c, eval(c))); aml_target t; rd_target(c, &t); store(c, &t, v); return v; }
        case 0x81: case 0x82: {                                         /* FindSetLeftBit, FindSetRightBit */
            uint64_t v = to_int(c, eval(c)), r = 0;
            if (v) {
                if (op == 0x81) { r = 64; while (!(v >> 63)) { v <<= 1; r--; } if (!g_int64) r -= 32; }
                else { r = 1; while (!(v & 1u)) { v >>= 1; r++; } }
            }
            aml_obj *o = mk_int(r); aml_target t; rd_target(c, &t); store(c, &t, o); return o;
        }
        case 0x83: {                                                    /* DerefOf */
            aml_obj *r = eval(c);
            if (r && r->type == AML_STRING) {
                aml_ctx tmp = *c;
                tmp.p = (const uint8_t *)r->u.s.p; tmp.end = tmp.p + r->u.s.len;
                aml_name nm;
                aml_node *n = NULL;
                if (rd_name(&tmp, &nm)) n = ns_lookup(c->scope, &nm);
                if (!n) { fail(c, "DerefOf a name that does not exist"); return NULL; }
                return read_node(c, n);
            }
            return deref(c, r);
        }
        case 0x86: {                                                    /* Notify: tell the OS about the object */
            aml_target t;
            rd_target(c, &t);
            uint64_t v = to_int(c, eval(c));
            aml_node *n = t.kind == TG_NODE ? t.node : (t.kind == TG_REF ? ref_target(t.ref) : NULL);
            if (n && g_notify && c->flow == FLOW_NORMAL) g_notify(n, v);
            return mk_int(0);
        }
        case 0x87: {                                                    /* SizeOf */
            aml_target t; rd_target(c, &t);
            aml_obj *v = deref(c, target_read(c, &t));
            uint64_t n = !v ? 0 : v->type == AML_STRING ? v->u.s.len : v->type == AML_BUFFER ? v->u.b.len : v->type == AML_PACKAGE ? v->u.pkg.n : 0;
            return mk_int(n);
        }
        case 0x88: {                                                    /* Index */
            aml_obj *src = deref(c, eval(c));
            uint32_t i = (uint32_t)to_int(c, eval(c));
            aml_obj *r = mk(AML_REFERENCE, false);
            if (!r || !src) { fail(c, "Index of nothing"); return NULL; }
            if (src->type == AML_PACKAGE) { if (i >= src->u.pkg.n) { fail(c, "Index past the end of a package"); return NULL; } r->u.ref.kind = REF_ELEM; }
            else if (src->type == AML_BUFFER) { if (i >= src->u.b.len) { fail(c, "Index past the end of a buffer"); return NULL; } r->u.ref.kind = REF_BYTE; }
            else if (src->type == AML_STRING) { src = to_buf(c, src); r->u.ref.kind = REF_BYTE; }
            else { fail(c, "Index of something that is not a package, buffer or string"); return NULL; }
            r->u.ref.obj = src; r->u.ref.idx = i;
            aml_target t; rd_target(c, &t); store(c, &t, r);
            return r;
        }
        case 0x89: {                                                    /* Match */
            aml_obj *pkg = deref(c, eval(c));
            uint8_t o1 = rd8(c); aml_obj *v1 = eval(c);
            uint8_t o2 = rd8(c); aml_obj *v2 = eval(c);
            uint64_t start = to_int(c, eval(c));
            if (!pkg || pkg->type != AML_PACKAGE) return mk_int(g_ones);
            for (uint64_t i = start; i < pkg->u.pkg.n; i++) {
                aml_obj *e = deref(c, pkg->u.pkg.e[i]);
                if (e && e->type == AML_INTEGER && match_one(c, o1, e, v1) && match_one(c, o2, e, v2)) return mk_int(i);
            }
            return mk_int(g_ones);
        }
        case 0x8E: {                                                    /* ObjectType */
            aml_target t; rd_target(c, &t);
            if (t.kind == TG_NODE && t.node->obj) return mk_int(t.node->obj->type);
            aml_obj *v = deref(c, target_read(c, &t));
            return mk_int(v ? v->type : 0);
        }
        case 0x90: { uint64_t a = to_int(c, eval(c)), b = to_int(c, eval(c)); return mk_int((a && b) ? g_ones : 0); }
        case 0x91: { uint64_t a = to_int(c, eval(c)), b = to_int(c, eval(c)); return mk_int((a || b) ? g_ones : 0); }
        case 0x92: return mk_int(to_int(c, eval(c)) ? 0 : g_ones);     /* LNot (LNotEqual etc. are LNot of LEqual etc.) */
        case 0x93: case 0x94: case 0x95: {
            aml_obj *a = eval(c), *b = eval(c);
            int r = compare(c, a, b);
            return mk_int((op == 0x93 ? r == 0 : op == 0x94 ? r > 0 : r < 0) ? g_ones : 0);
        }
        case 0x96: { aml_obj *v = dup(to_buf(c, eval(c)), false); aml_target t; rd_target(c, &t); store(c, &t, v); return v; }
        case 0x97: case 0x98: {                                         /* ToDecimalString, ToHexString */
            aml_obj *src = deref(c, eval(c)), *v;
            if (src && src->type == AML_BUFFER) {
                char tmp[512]; int n = 0;
                for (uint32_t i = 0; i < src->u.b.len && n + 6 < (int)sizeof tmp; i++)
                    n += snprintf(tmp + n, sizeof tmp - (size_t)n, op == 0x98 ? (i ? ",0x%02X" : "0x%02X") : (i ? ",%u" : "%u"), src->u.b.p[i]);
                v = mk_str(tmp, (uint32_t)n, false);
            } else v = to_str(c, src, op == 0x98);
            aml_target t; rd_target(c, &t); store(c, &t, v); return v;
        }
        case 0x99: { aml_obj *v = mk_int(to_int(c, eval(c))); aml_target t; rd_target(c, &t); store(c, &t, v); return v; }
        case 0x9C: {                                                    /* ToString */
            aml_obj *b = to_buf(c, eval(c));
            uint64_t lim = to_int(c, eval(c));
            uint32_t n = 0;
            while (n < b->u.b.len && b->u.b.p[n] && n < lim) n++;
            aml_obj *v = mk_str((const char *)b->u.b.p, n, false);
            aml_target t; rd_target(c, &t); store(c, &t, v); return v;
        }
        case 0x9D: {                                                    /* CopyObject: replaces, no conversion */
            aml_obj *v = deref(c, eval(c));
            aml_target t; rd_target(c, &t);
            if (t.kind == TG_NODE) t.node->obj = dup(v, !t.node->temp); else store(c, &t, v);
            return v;
        }
        case 0x9E: {                                                    /* Mid */
            aml_obj *src = deref(c, eval(c));
            uint64_t idx = to_int(c, eval(c)), len = to_int(c, eval(c));
            aml_obj *v;
            if (src && src->type == AML_STRING) {
                uint32_t a = idx < src->u.s.len ? (uint32_t)idx : src->u.s.len, n = (uint32_t)(len < src->u.s.len - a ? len : src->u.s.len - a);
                v = mk_str(src->u.s.p + a, n, false);
            } else {
                aml_obj *b = to_buf(c, src);
                uint32_t a = idx < b->u.b.len ? (uint32_t)idx : b->u.b.len, n = (uint32_t)(len < b->u.b.len - a ? len : b->u.b.len - a);
                v = mk_buf(b->u.b.p + a, n, false);
            }
            aml_target t; rd_target(c, &t); store(c, &t, v); return v;
        }
        case 0x5B: {
            uint8_t x = rd8(c);
            switch (x) {
                case 0x30: return mk_int(0x20251212u);                  /* Revision */
                case 0x31: return &g_debug_obj;
                case 0x12: {                                            /* CondRefOf: the name need not exist */
                    aml_node *n = NULL;
                    uint8_t b = peek8(c);
                    if (is_name_start(b)) { aml_name nm; if (rd_name(c, &nm)) n = ns_lookup(c->scope, &nm); }
                    else { aml_target t0; rd_target(c, &t0); n = t0.node; }
                    aml_target t; rd_target(c, &t);
                    if (!n || !n->obj) return mk_int(0);
                    store(c, &t, ref_to(n));
                    return mk_int(g_ones);
                }
                case 0x23: { aml_target t; rd_target(c, &t); (void)rd16(c); return mk_int(0); }     /* Acquire: one thread, always free */
                case 0x25: { aml_target t; rd_target(c, &t); (void)eval(c); return mk_int(0); }      /* Wait */
                case 0x28: { aml_obj *v = mk_int(bcd_from(to_int(c, eval(c)))); aml_target t; rd_target(c, &t); store(c, &t, v); return v; }
                case 0x29: { aml_obj *v = mk_int(bcd_to(to_int(c, eval(c)))); aml_target t; rd_target(c, &t); store(c, &t, v); return v; }
                case 0x33: return mk_int((uint64_t)hal_get_irq0_ticks() * 10000u);   /* Timer: 100 ns units */
                default: break;
            }
            fail(c, "unsupported extended operator");
            return NULL;
        }
        default:
            break;
    }
    if (is_name_start(op)) {                                            /* a name: read it, or call it */
        c->p--;
        aml_name nm;
        if (!rd_name(c, &nm)) return NULL;
        aml_node *n = ns_lookup(c->scope, &nm);
        if (!n) {
            char s[64]; int k = snprintf(s, sizeof s, "unknown name ");
            for (uint8_t j = 0; j < nm.n && k + 6 < (int)sizeof s; j++) { if (j) s[k++] = '.'; memcpy(s + k, nm.seg[j], 4); k += 4; }
            s[k] = 0;
            fail(c, s);
            return NULL;
        }
        if (n->obj && n->obj->type == AML_METHOD) {
            aml_obj *args[7] = { 0 };
            int argc = n->obj->u.m.argc;
            for (int i = 0; i < argc && i < 7; i++) args[i] = eval(c);
            if (c->flow != FLOW_NORMAL) return NULL;
            return invoke(c, n, args, argc);
        }
        return read_node(c, n);
    }
    fail(c, "unsupported operator");
    return NULL;
}

/* ---- definitions and statements -------------------------------------------------------------------------------------------------- */

static void parse_fields(aml_ctx *c, const uint8_t *end, uint8_t flags, const aml_obj *tmpl) {
    uint32_t bit = 0;
    uint8_t acc = flags;
    while (c->p < end && c->flow == FLOW_NORMAL) {
        uint8_t b = peek8(c);
        if (b == 0x00) { c->p++; bit += rd_pkglen_value(c); }
        else if (b == 0x01) { c->p++; acc = (uint8_t)((flags & 0xF0u) | (rd8(c) & 0x0Fu)); (void)rd8(c); }
        else if (b == 0x03) { c->p++; acc = (uint8_t)((flags & 0xF0u) | (rd8(c) & 0x0Fu)); (void)rd8(c); (void)rd8(c); }
        else if (b == 0x02) {                                           /* ConnectField (GPIO/serial-bus connections): deferred */
            c->p++;
            if (peek8(c) == 0x11) (void)eval(c); else { aml_name nm; rd_name(c, &nm); }
        } else {
            char seg[4];
            rd_seg(c, seg);
            uint32_t bits = rd_pkglen_value(c);
            aml_obj *f = mk(AML_FIELD, c->loading);
            if (!f) { fail(c, "out of memory"); return; }
            f->u.f = tmpl->u.f;
            f->u.f.flags = acc;
            f->u.f.bitoff = bit;
            f->u.f.bits = bits;
            ns_add(c, c->scope, seg, f);
            bit += bits;
        }
    }
    c->p = end;
}

/* Run a body (Scope, Device, ...) in `scope`. While loading, a failure inside skips the rest of that body only. */
static void run_body(aml_ctx *c, aml_node *scope, const uint8_t *end) {
    aml_node *saved = c->scope;
    c->scope = scope ? scope : saved;
    exec_list(c, end);
    c->scope = saved;
    if (c->loading && c->flow == FLOW_ERROR) c->flow = FLOW_NORMAL;
    if (c->flow == FLOW_NORMAL) c->p = end;
}

static aml_node *define_obj(aml_ctx *c, uint8_t type) {
    aml_name nm;
    if (!rd_name(c, &nm)) return NULL;
    aml_obj *o = mk(type, c->loading);
    if (!o) { fail(c, "out of memory"); return NULL; }
    return ns_define(c, &nm, o);
}

static void create_field(aml_ctx *c, uint32_t bits_fixed, bool bit_index) {
    aml_obj *src = deref(c, eval(c));
    uint64_t idx = to_int(c, eval(c));
    uint64_t bits = bits_fixed ? bits_fixed : to_int(c, eval(c));
    aml_name nm;
    if (!rd_name(c, &nm)) return;
    if (!src || src->type != AML_BUFFER) { fail(c, "Create*Field on something that is not a buffer"); return; }
    aml_obj *f = mk(AML_BUFFIELD, c->loading);
    if (!f) { fail(c, "out of memory"); return; }
    f->u.bf.buf = src;
    f->u.bf.bitoff = (uint32_t)(bit_index ? idx : idx * 8u);
    f->u.bf.bits = (uint32_t)bits;
    ns_define(c, &nm, f);
}

static void delay_us(uint64_t us) { for (uint64_t i = 0; i < us; i++) hal_outb(0x80, 0); }

static void exec_term(aml_ctx *c) {
    uint8_t op = peek8(c);
    switch (op) {
        case 0x08: {                                                    /* Name */
            c->p++;
            aml_name nm;
            if (!rd_name(c, &nm)) return;
            aml_obj *v = eval(c);
            if (c->flow != FLOW_NORMAL) return;
            ns_define(c, &nm, dup(deref(c, v), c->loading));
            return;
        }
        case 0x10: {                                                    /* Scope */
            c->p++;
            const uint8_t *end = rd_pkgend(c);
            aml_name nm;
            if (!rd_name(c, &nm)) return;
            aml_node *s = ns_lookup(c->scope, &nm);
            if (!s) s = ns_define(c, &nm, NULL);                         /* lenient: some tables open a scope before declaring it */
            run_body(c, s, end);
            return;
        }
        case 0x14: {                                                    /* Method: only where its body is, for now */
            c->p++;
            const uint8_t *end = rd_pkgend(c);
            aml_name nm;
            if (!rd_name(c, &nm)) return;
            uint8_t flags = rd8(c);
            aml_obj *m = mk(AML_METHOD, c->loading);
            if (!m) { fail(c, "out of memory"); return; }
            m->u.m.code = c->p;
            m->u.m.len = (uint32_t)(end - c->p);
            m->u.m.argc = flags & 7u;
            ns_define(c, &nm, m);
            c->p = end;
            return;
        }
        case 0x15: {                                                    /* External */
            c->p++;
            aml_name nm;
            if (!rd_name(c, &nm)) return;
            uint8_t type = rd8(c), argc = rd8(c);
            if (!ns_lookup(c->scope, &nm) && type == AML_METHOD) {
                aml_obj *m = mk(AML_METHOD, c->loading);
                if (m) { m->u.m.argc = argc & 7u; m->u.m.len = 0; ns_define(c, &nm, m); }   /* a body-less placeholder until defined */
            }
            return;
        }
        case 0x06: {                                                    /* Alias */
            c->p++;
            aml_name src, alias;
            if (!rd_name(c, &src) || !rd_name(c, &alias)) return;
            aml_node *s = ns_lookup(c->scope, &src);
            if (s) ns_define(c, &alias, s->obj);
            return;
        }
        case 0xA0: {                                                    /* If, Else */
            c->p++;
            const uint8_t *end = rd_pkgend(c);
            bool cond = to_int(c, eval(c)) != 0;
            if (c->flow != FLOW_NORMAL) return;
            if (cond) { exec_list(c, end); if (c->flow != FLOW_NORMAL) return; }
            c->p = end;
            if (peek8(c) == 0xA1 && c->p < c->end) {
                c->p++;
                const uint8_t *eend = rd_pkgend(c);
                if (!cond) { exec_list(c, eend); if (c->flow != FLOW_NORMAL) return; }
                c->p = eend;
            }
            return;
        }
        case 0xA1: { c->p++; c->p = rd_pkgend(c); return; }             /* an Else with no If before it */
        case 0xA2: {                                                    /* While */
            c->p++;
            const uint8_t *end = rd_pkgend(c), *start = c->p;
            for (uint32_t n = 0;; n++) {
                if (n >= AML_MAX_LOOP) { fail(c, "While loop did not end"); return; }
                c->p = start;
                if (!to_int(c, eval(c)) || c->flow != FLOW_NORMAL) break;
                exec_list(c, end);
                if (c->flow == FLOW_BREAK) { c->flow = FLOW_NORMAL; break; }
                if (c->flow == FLOW_CONTINUE) c->flow = FLOW_NORMAL;
                if (c->flow != FLOW_NORMAL) return;
            }
            if (c->flow == FLOW_NORMAL) c->p = end;
            return;
        }
        case 0xA3: case 0xCC: c->p++; return;                           /* Noop, BreakPoint */
        case 0xA4: { c->p++; aml_obj *v = eval(c); if (c->flow == FLOW_NORMAL) { c->ret = v; c->flow = FLOW_RETURN; } return; }
        case 0xA5: c->p++; c->flow = FLOW_BREAK; return;
        case 0x9F: c->p++; c->flow = FLOW_CONTINUE; return;
        case 0x8A: c->p++; create_field(c, 32, false); return;          /* CreateDWordField */
        case 0x8B: c->p++; create_field(c, 16, false); return;
        case 0x8C: c->p++; create_field(c, 8, false); return;
        case 0x8D: c->p++; create_field(c, 1, true); return;            /* CreateBitField */
        case 0x8F: c->p++; create_field(c, 64, false); return;
        case 0x5B: break;
        default: (void)eval(c); return;                                 /* an expression whose result nobody wants */
    }
    if (c->p + 1 >= c->end) { fail(c, "truncated operator"); return; }
    uint8_t x = c->p[1];
    switch (x) {
        case 0x82: case 0x85: case 0x83: case 0x84: {                   /* Device, ThermalZone, Processor, PowerResource */
            c->p += 2;
            const uint8_t *end = rd_pkgend(c);
            aml_node *n = define_obj(c, x == 0x82 ? AML_DEVICE : x == 0x85 ? AML_THERMAL : x == 0x83 ? AML_PROCESSOR : AML_POWER);
            if (x == 0x83) { (void)rd8(c); (void)rd32(c); (void)rd8(c); }
            if (x == 0x84) { (void)rd8(c); (void)rd16(c); }
            if (c->flow != FLOW_NORMAL) { if (c->loading) { c->flow = FLOW_NORMAL; c->p = end; } return; }
            run_body(c, n, end);
            return;
        }
        case 0x80: {                                                    /* OperationRegion */
            c->p += 2;
            aml_name nm;
            if (!rd_name(c, &nm)) return;
            uint8_t space = rd8(c);
            uint64_t off = to_int(c, eval(c)), len = to_int(c, eval(c));
            if (c->flow != FLOW_NORMAL) return;
            aml_obj *r = mk(AML_REGION, c->loading);
            if (!r) { fail(c, "out of memory"); return; }
            r->u.r.space = space; r->u.r.base = off; r->u.r.len = len;
            ns_define(c, &nm, r);
            return;
        }
        case 0x88: {                                                    /* DataRegion (a table in memory): deferred, reads as zero */
            c->p += 2;
            aml_name nm;
            if (!rd_name(c, &nm)) return;
            (void)eval(c); (void)eval(c); (void)eval(c);
            aml_obj *r = mk(AML_REGION, c->loading);
            if (r) { r->u.r.space = 0xFF; ns_define(c, &nm, r); }
            return;
        }
        case 0x81: case 0x86: case 0x87: {                              /* Field, IndexField, BankField */
            c->p += 2;
            const uint8_t *end = rd_pkgend(c);
            aml_obj tmpl;
            memset(&tmpl, 0, sizeof tmpl);
            aml_name a, b;
            if (!rd_name(c, &a)) return;
            if (x == 0x81) { tmpl.u.f.kind = FLD_PLAIN; tmpl.u.f.region = ns_lookup(c->scope, &a); }
            else if (x == 0x86) {
                if (!rd_name(c, &b)) return;
                tmpl.u.f.kind = FLD_INDEX; tmpl.u.f.index = ns_lookup(c->scope, &a); tmpl.u.f.data = ns_lookup(c->scope, &b);
            } else {
                if (!rd_name(c, &b)) return;
                tmpl.u.f.kind = FLD_BANK; tmpl.u.f.region = ns_lookup(c->scope, &a); tmpl.u.f.bank = ns_lookup(c->scope, &b);
                tmpl.u.f.bankval = to_int(c, eval(c));
            }
            uint8_t flags = rd8(c);
            if (c->flow != FLOW_NORMAL) return;
            parse_fields(c, end, flags, &tmpl);
            return;
        }
        case 0x01: c->p += 2; define_obj(c, AML_MUTEX); (void)rd8(c); return;
        case 0x02: c->p += 2; define_obj(c, AML_EVENT); return;
        case 0x13: c->p += 2; create_field(c, 0, true); return;        /* CreateField */
        case 0x21: c->p += 2; { uint64_t us = to_int(c, eval(c)); delay_us(us > 100 ? 100 : us); } return;               /* Stall */
        case 0x22: c->p += 2; { uint64_t ms = to_int(c, eval(c)); delay_us((ms > 1000 ? 1000 : ms) * 1000u); } return; /* Sleep */
        case 0x24: case 0x26: case 0x27: { c->p += 2; aml_target t; rd_target(c, &t); return; }   /* Signal, Reset, Release */
        case 0x32: {                                                    /* Fatal */
            c->p += 2;
            uint8_t type = rd8(c); uint32_t code = rd32(c); uint64_t arg = to_int(c, eval(c));
            char line[96];
            snprintf(line, sizeof line, "[ACPI] AML Fatal: type %u code 0x%x arg 0x%llx\n", type, code, (unsigned long long)arg);
            aml_log(line);
            return;
        }
        case 0x20: case 0x2A: case 0x1F: fail(c, "Load/Unload/LoadTable are deferred"); return;
        default: (void)eval(c); return;
    }
}

static void exec_list(aml_ctx *c, const uint8_t *end) {
    while (c->p < end && c->flow == FLOW_NORMAL) exec_term(c);
}

static aml_obj *invoke(aml_ctx *caller, aml_node *m, aml_obj *const args[], int argc) {
    aml_obj *mo = m->obj;
    if (mo->u.m.native) return mo->u.m.native(args, argc);
    if (!mo->u.m.code) { if (caller) fail(caller, "call to a method declared External but never defined"); return NULL; }
    if (g_depth >= AML_MAX_DEPTH) { if (caller) fail(caller, "methods nested too deeply"); return NULL; }
    aml_ctx c;
    memset(&c, 0, sizeof c);
    c.p = mo->u.m.code;
    c.end = mo->u.m.code + mo->u.m.len;
    c.scope = m;
    for (int i = 0; i < argc && i < 7; i++) c.args[i] = args ? args[i] : NULL;
    g_depth++;
    exec_list(&c, c.end);
    g_depth--;
    for (aml_node *t = c.temps; t; t = t->tnext) ns_unlink(t);          /* names the method made are gone when it returns */
    if (c.flow == FLOW_ERROR) { if (caller) caller->flow = FLOW_ERROR; return NULL; }
    return c.ret ? c.ret : mk_int(0);
}

/* ---- predefined objects ---------------------------------------------------------------------------------------------------------- */

/* _OSI: the interfaces Windows reports (firmware is written and tested against Windows), and none of the OS-specific ones. */
static aml_obj *osi(aml_obj *const args[], int argc) {
    static const char *const yes[] = {
        "Windows 2000", "Windows 2001", "Windows 2001 SP1", "Windows 2001.1", "Windows 2001 SP2", "Windows 2001.1 SP1", "Windows 2006",
        "Windows 2006.1", "Windows 2006 SP1", "Windows 2006 SP2", "Windows 2009", "Windows 2012", "Windows 2013", "Windows 2015",
        "Windows 2016", "Windows 2017", "Windows 2017.2", "Windows 2018", "Windows 2018.2", "Windows 2019", "Windows 2020",
        "Windows 2021", "Windows 2022", "Module Device", "Processor Device", "3.0 Thermal Model", "3.0 _SCP Extensions",
        "Processor Aggregator Device", "Extended Address Space Descriptor"
    };
    if (argc < 1 || !args[0] || args[0]->type != AML_STRING) return mk_int(0);
    for (size_t i = 0; i < sizeof yes / sizeof yes[0]; i++) if (!strcmp(args[0]->u.s.p, yes[i])) return mk_int(g_ones);
    return mk_int(0);
}

static void predefine(void) {
    static const char *const scopes[] = { "_GPE", "_PR_", "_SB_", "_SI_", "_TZ_" };
    g_root = (aml_node *)perm_alloc(sizeof *g_root);
    if (!g_root) return;
    memcpy(g_root->seg, "\\___", 4);
    for (size_t i = 0; i < sizeof scopes / sizeof scopes[0]; i++) ns_add(NULL, g_root, scopes[i], mk(AML_DEVICE, true));
    aml_obj *m = mk(AML_METHOD, true);
    if (m) { m->u.m.argc = 1; m->u.m.native = osi; ns_add(NULL, g_root, "_OSI", m); }
    aml_obj *os = mk_str("Microsoft Windows NT", 20, true);
    if (os) ns_add(NULL, g_root, "_OS_", os);
    aml_obj *rev = mk(AML_INTEGER, true);
    if (rev) { rev->u.i = 2; ns_add(NULL, g_root, "_REV", rev); }
    ns_add(NULL, g_root, "_GL_", mk(AML_MUTEX, true));
}

/* ---- public ---------------------------------------------------------------------------------------------------------------------- */

bool aml_load(const uint8_t *const tables[], uint32_t count, bool int64) {
    g_int64 = int64;
    g_ones = int64 ? ~0ull : 0xFFFFFFFFull;
    predefine();
    if (!g_root) return false;
    for (uint32_t t = 0; t < count; t++) {
        const uint8_t *tb = tables[t];
        uint32_t len = (uint32_t)tb[4] | ((uint32_t)tb[5] << 8) | ((uint32_t)tb[6] << 16) | ((uint32_t)tb[7] << 24);
        if (len <= 36) continue;
        aml_ctx c;
        memset(&c, 0, sizeof c);
        c.p = tb + 36;
        c.end = tb + len;
        c.scope = g_root;
        c.loading = true;
        while (c.p < c.end) {
            exec_term(&c);
            if (c.flow == FLOW_ERROR) {                                 /* a broken top-level term: nothing after it can be found */
                char line[96];
                snprintf(line, sizeof line, "[ACPI] AML: %.4s loading stopped at offset 0x%x of 0x%x\n", (const char *)tb,
                         (unsigned)(c.p - tb), (unsigned)len);
                aml_log(line);
                break;
            }
            c.flow = FLOW_NORMAL;
        }
        arena_reset();
    }
    return true;
}

aml_node *aml_root(void) { return g_root; }
aml_node *aml_first_child(aml_node *n) { return n ? n->child : NULL; }
aml_node *aml_next(aml_node *n) { return n ? n->next : NULL; }
int aml_node_type(aml_node *n) { return (n && n->obj) ? n->obj->type : AML_UNINIT; }
void aml_node_path(aml_node *n, char *buf, size_t len) { node_path(n, buf, len); }

aml_node *aml_lookup(aml_node *scope, const char *path) {
    if (!path || !g_root) return NULL;
    aml_node *s = (*path == '\\') ? g_root : scope;
    if (*path == '\\') path++;
    while (s && *path) {
        char seg[4] = { '_', '_', '_', '_' };
        for (int i = 0; i < 4 && *path && *path != '.'; i++) seg[i] = *path++;
        s = ns_child(s, seg);
        if (*path == '.') path++;
    }
    return s;
}

void aml_set_notify(aml_notify_fn fn) { g_notify = fn; }

void aml_begin(void) { arena_reset(); g_failed_logged = false; }

aml_obj *aml_make_int(uint64_t v) { return mk_int(v); }

aml_obj *aml_eval(aml_node *n, aml_obj *const args[], int argc) {
    if (!n || !n->obj) return NULL;
    aml_ctx c;
    memset(&c, 0, sizeof c);
    c.scope = n->parent ? n->parent : g_root;
    aml_obj *r = (n->obj->type == AML_METHOD) ? invoke(&c, n, args, argc) : read_node(&c, n);
    if (c.flow == FLOW_ERROR) return NULL;
    return deref(&c, r);
}

aml_obj *aml_eval_child(aml_node *n, const char *seg) { return aml_eval(aml_lookup(n, seg), NULL, 0); }

static uint64_t eval_child_int(aml_node *dev, const char *seg, uint64_t dflt) {
    aml_node *k = aml_lookup(dev, seg);
    if (!k) return dflt;
    aml_ctx c;
    memset(&c, 0, sizeof c);
    c.scope = dev;
    aml_obj *r = (k->obj && k->obj->type == AML_METHOD) ? invoke(&c, k, NULL, 0) : read_node(&c, k);
    return (c.flow == FLOW_ERROR || !r) ? dflt : to_int(&c, r);
}

int aml_type(const aml_obj *o) { return o ? o->type : AML_UNINIT; }

uint64_t aml_int(const aml_obj *o) {
    aml_ctx c;
    memset(&c, 0, sizeof c);
    return to_int(&c, (aml_obj *)(uintptr_t)o);
}

uint32_t aml_len(const aml_obj *o) {
    if (!o) return 0;
    if (o->type == AML_STRING) return o->u.s.len;
    if (o->type == AML_BUFFER) return o->u.b.len;
    if (o->type == AML_PACKAGE) return o->u.pkg.n;
    return 0;
}

const uint8_t *aml_bytes(const aml_obj *o) {
    if (!o) return NULL;
    if (o->type == AML_STRING) return (const uint8_t *)o->u.s.p;
    if (o->type == AML_BUFFER) return o->u.b.p;
    return NULL;
}

aml_obj *aml_elem(const aml_obj *pkg, uint32_t i) {
    if (!pkg || pkg->type != AML_PACKAGE || i >= pkg->u.pkg.n) return NULL;
    return pkg->u.pkg.e[i];
}

aml_node *aml_ref_node(const aml_obj *o) {
    if (o && o->type == AML_REFERENCE) return ref_target(o);
    return NULL;
}
